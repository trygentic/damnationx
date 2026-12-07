//! The Awaken companion pilot. When Companion AI is Awaken and the Unrest launcher names
//! an installed pilot in `DX_AWAKEN_PILOT` (the `awaken-dx-hireling` that comes with
//! Awaken), the launcher runs `PILOT --game` beside the game. The pilot starts its
//! adapter, `awaken-dx-hero --attach`, from its own folder; the two run as one group and
//! stop together when the game exits or the launcher quits. Without a pilot path the game
//! still opens its companion bridge, and a pilot started by hand can attach.
use crate::jobs::ChildGroup;
use std::ffi::OsStr;
use std::fs::{File, OpenOptions};
use std::path::{Path, PathBuf};
use std::process::{Child, Command, Stdio};
use std::time::{Duration, Instant};

/// Set by the Unrest launcher to the installed Awaken's pilot.
pub(crate) const PILOT_ENV: &str = "DX_AWAKEN_PILOT";
/// The game's companion bridge port; the game and the pilot both default to 8794.
pub(crate) const BRIDGE_PORT_ENV: &str = "DX_AWAKEN_BRIDGE_PORT";
/// The adapter gives up when the game's bridge has not opened within a minute, and the
/// pilot ends when the game drops it. While the game runs, it is started again this long
/// after it exits.
const RESTART_AFTER: Duration = Duration::from_secs(3);

/// The pilot `DX_AWAKEN_PILOT` names: an absolute path to a file. Unset, empty, relative
/// or missing: none.
pub(crate) fn pilot_from(value: Option<&OsStr>) -> Option<PathBuf> {
    let path = Path::new(value?);
    (path.is_absolute() && path.is_file()).then(|| path.to_path_buf())
}

/// A valid `DX_AWAKEN_BRIDGE_PORT` (1 to 65535), which the game listens on and the pilot
/// must be told. Otherwise none: both use their default.
pub(crate) fn bridge_port(value: Option<&OsStr>) -> Option<u16> {
    value?
        .to_str()?
        .parse::<u16>()
        .ok()
        .filter(|port| *port > 0)
}

pub(crate) struct CompanionPilot {
    program: PathBuf,
    port: Option<u16>,
    log: PathBuf,
    running: Option<(Child, ChildGroup)>,
    restart_at: Option<Instant>,
    restart_after: Duration,
}

impl CompanionPilot {
    /// Starts `program --game [PORT]`, its output (and its adapter's) in a new `log`.
    pub(crate) fn start(program: &Path, port: Option<u16>, log: PathBuf) -> Result<Self, String> {
        let mut pilot = Self {
            program: program.to_path_buf(),
            port,
            log,
            running: None,
            restart_at: None,
            restart_after: RESTART_AFTER,
        };
        pilot.spawn(true)?;
        Ok(pilot)
    }

    fn spawn(&mut self, new_log: bool) -> Result<(), String> {
        let mut command = Command::new(&self.program);
        command.arg("--game");
        if let Some(port) = self.port {
            command.arg(port.to_string());
        }
        command.stdin(Stdio::null());
        if let Some(parent) = self.program.parent() {
            command.current_dir(parent);
        }
        let log = if new_log {
            File::create(&self.log)
        } else {
            OpenOptions::new().create(true).append(true).open(&self.log)
        };
        match log.and_then(|out| Ok((out.try_clone()?, out))) {
            Ok((out, err)) => command.stdout(out).stderr(err),
            Err(_) => command.stdout(Stdio::null()).stderr(Stdio::null()),
        };
        // Its own group, so the adapter it starts stops with it.
        #[cfg(unix)]
        {
            use std::os::unix::process::CommandExt;
            command.process_group(0);
        }
        #[cfg(windows)]
        {
            use std::os::windows::process::CommandExt;
            command.creation_flags(0x08000000); // CREATE_NO_WINDOW; the adapter shares its hidden console
        }
        let mut child = command
            .spawn()
            .map_err(|error| format!("{}: {error}", self.program.display()))?;
        match ChildGroup::new(&child) {
            Ok(group) => {
                self.running = Some((child, group));
                Ok(())
            }
            Err(error) => {
                let _ = child.kill();
                let _ = child.wait();
                Err(error)
            }
        }
    }

    /// Call while the game runs. A pilot that exited is cleared away, adapter included,
    /// and started again shortly. An error means it could not be started again.
    pub(crate) fn poll(&mut self) -> Result<(), String> {
        if let Some((child, group)) = &mut self.running {
            if !matches!(child.try_wait(), Ok(None)) {
                group.kill();
                self.running = None;
                self.restart_at = Some(Instant::now() + self.restart_after);
            }
        }
        if self.restart_at.is_some_and(|at| Instant::now() >= at) {
            self.restart_at = None;
            self.spawn(false)?;
        }
        Ok(())
    }

    fn stop(&mut self) {
        self.restart_at = None;
        if let Some((mut child, group)) = self.running.take() {
            group.kill();
            let _ = child.kill();
            let _ = child.wait();
        }
    }
}

impl Drop for CompanionPilot {
    fn drop(&mut self) {
        self.stop();
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn only_an_absolute_path_to_a_file_names_the_pilot() {
        let dir = tempfile::tempdir().unwrap();
        let pilot = dir.path().join("awaken-dx-hireling");
        std::fs::write(&pilot, b"").unwrap();
        assert_eq!(pilot_from(None), None);
        assert_eq!(pilot_from(Some(OsStr::new(""))), None);
        assert_eq!(pilot_from(Some(OsStr::new("awaken-dx-hireling"))), None);
        assert_eq!(pilot_from(Some(dir.path().as_os_str())), None);
        assert_eq!(
            pilot_from(Some(dir.path().join("missing").as_os_str())),
            None
        );
        assert_eq!(pilot_from(Some(pilot.as_os_str())), Some(pilot));
    }

    #[test]
    fn the_pilot_is_told_only_a_valid_bridge_port() {
        assert_eq!(bridge_port(None), None);
        assert_eq!(bridge_port(Some(OsStr::new("9100"))), Some(9100));
        for bad in ["", "0", "65536", "-1", "port"] {
            assert_eq!(bridge_port(Some(OsStr::new(bad))), None, "{bad}");
        }
    }

    #[cfg(unix)]
    fn script(dir: &Path, name: &str, body: &str) -> PathBuf {
        use std::os::unix::fs::PermissionsExt;
        let path = dir.join(name);
        std::fs::write(&path, format!("#!/bin/sh\n{body}\n")).unwrap();
        std::fs::set_permissions(&path, std::fs::Permissions::from_mode(0o755)).unwrap();
        path
    }

    #[cfg(unix)]
    fn wait_for(what: &str, mut done: impl FnMut() -> bool) {
        // Generous: the Linux x64 release build runs these tests under emulation.
        let deadline = Instant::now() + Duration::from_secs(60);
        while !done() {
            assert!(Instant::now() < deadline, "timed out waiting for {what}");
            std::thread::sleep(Duration::from_millis(20));
        }
    }

    #[cfg(unix)]
    fn alive(pid: i32) -> bool {
        nix::sys::signal::kill(nix::unistd::Pid::from_raw(pid), None).is_ok()
    }

    #[cfg(unix)]
    fn pids(file: &Path) -> Vec<i32> {
        std::fs::read_to_string(file)
            .unwrap_or_default()
            .lines()
            .filter_map(|line| line.trim().parse().ok())
            .collect()
    }

    // Stand-in pilots start a long `sleep` as their adapter and record its PID.
    #[cfg(unix)]
    #[test]
    fn stopping_the_pilot_stops_the_adapter_it_started() {
        let dir = tempfile::tempdir().unwrap();
        let adapters = dir.path().join("adapters");
        let args = dir.path().join("args");
        let program = script(
            dir.path(),
            "awaken-dx-hireling",
            &format!(
                "printf '%s ' \"$@\" > '{}'\npwd >> '{}'\necho started\nsleep 300 &\necho $! >> '{}'\nwait",
                args.display(),
                args.display(),
                adapters.display()
            ),
        );
        let log = dir.path().join("awaken-pilot.log");
        let pilot = CompanionPilot::start(&program, Some(9100), log.clone()).unwrap();
        wait_for("the adapter", || pids(&adapters).len() == 1);
        let adapter = pids(&adapters)[0];
        assert!(alive(adapter));
        let seen = std::fs::read_to_string(&args).unwrap();
        let dir_name = dir.path().canonicalize().unwrap();
        assert_eq!(seen, format!("--game 9100 {}\n", dir_name.display()));
        assert_eq!(std::fs::read_to_string(&log).unwrap(), "started\n");
        drop(pilot);
        wait_for("the adapter to stop", || !alive(adapter));
    }

    #[cfg(unix)]
    #[test]
    fn a_pilot_that_exits_is_cleared_away_and_started_again() {
        let dir = tempfile::tempdir().unwrap();
        let adapters = dir.path().join("adapters");
        // Exits at once, leaving its adapter behind.
        let program = script(
            dir.path(),
            "awaken-dx-hireling",
            &format!("echo run\nsleep 300 &\necho $! >> '{}'", adapters.display()),
        );
        let log = dir.path().join("awaken-pilot.log");
        let mut pilot = CompanionPilot::start(&program, None, log.clone()).unwrap();
        pilot.restart_after = Duration::from_millis(50);
        wait_for("the first run", || pids(&adapters).len() == 1);
        let first = pids(&adapters)[0];
        wait_for("a second run", || {
            pilot.poll().unwrap();
            pids(&adapters).len() == 2
        });
        assert!(!alive(first), "the first run's adapter is stopped");
        assert_eq!(std::fs::read_to_string(&log).unwrap(), "run\nrun\n");
        // Gone for good: it cannot be started again. Under user-mode emulation (the
        // Linux x64 release build on an ARM64 machine) starting a missing program is
        // not reported as an error, so there the check is skipped.
        std::fs::remove_file(&program).unwrap();
        if Command::new(&program).spawn().is_err() {
            wait_for("the failed restart", || pilot.poll().is_err());
        }
        drop(pilot);
        for adapter in pids(&adapters) {
            wait_for("every adapter to stop", || !alive(adapter));
        }
    }
}
