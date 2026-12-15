//! Native launcher. Asset work runs outside egui; the web frontend stays independent.
use crate::assets::{self, AssetCandidates, AssetPaths, AssetReadiness, AssetStatus, CachePaths};
use crate::companion_pilot::{self, CompanionPilot};
use crate::d2r_cache;
use crate::jobs::{
    D2rImportRequest, D2rSoundImportRequest, JobEvent, JobHandle, JobOutcome, JobRequest,
};
use crate::{egui, Launcher, RESOLUTIONS, TOGGLES};
use serde::{Deserialize, Serialize};
use std::collections::VecDeque;
use std::ffi::{OsStr, OsString};
use std::path::{Path, PathBuf};
use std::sync::mpsc;
use std::time::{Duration, Instant};

const GOLD: egui::Color32 = egui::Color32::from_rgb(207, 173, 104);
const IVORY: egui::Color32 = egui::Color32::from_rgb(227, 218, 196);
const MUTED: egui::Color32 = egui::Color32::from_rgb(155, 153, 144);
const GREEN: egui::Color32 = egui::Color32::from_rgb(132, 185, 152);
const ERROR: egui::Color32 = egui::Color32::from_rgb(236, 145, 129);
/// Printed by --help, and read from this binary by the Unrest launcher's packager
/// (unrest-launcher/scripts/release/package-damnationx.ts): settings, saves, imports
/// and HD packs live in per-user folders, and a launcher in a release folder uses the
/// game and importer beside it, never ones remembered from another release folder.
const UNREST_CONTRACT: &str = "unrest-contract generation-relative-resources-v1";
/// Also printed by --help: this launcher takes `--join GAME_ID`, which Unrest's lobby uses.
const UNREST_JOIN_CONTRACT: &str = "unrest-contract join-v1";
/// Also printed by --help: this launcher takes `--unrest-launch=FILE` (src/unrest_launch.rs).
/// Older launchers exit on that unknown option, so Unrest passes it only when it finds this.
const UNREST_LAUNCH_CONTRACT: &str = "unrest-contract launch-token-v1";
/// Also printed by --help: this launcher takes `--play` (`direct_play`), so Unrest's Play
/// goes straight into the game. Older launchers exit on that unknown option.
const UNREST_PLAY_CONTRACT: &str = "unrest-contract direct-play-v1";
/// How long `--play` waits for the asset check before it opens the window instead.
const DIRECT_PLAY_SETUP_WAIT: Duration = Duration::from_secs(10);

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq, Serialize, Deserialize)]
enum Runtime {
    #[default]
    #[serde(alias = "Bevy")]
    Toxoid,
    Classic,
}

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "snake_case")]
enum SoundPack {
    #[default]
    Original,
    /// The imported Diablo II pack (`d2sounds`). It is not a D2R asset, so the D2R master switch leaves it on.
    D2,
    D2rClassic,
    D2rRemastered,
}

impl SoundPack {
    fn label(self) -> &'static str {
        match self {
            Self::Original => "Diablo (original)",
            Self::D2 => "Diablo II",
            Self::D2rClassic => "D2R Classic",
            Self::D2rRemastered => "D2R Remastered",
        }
    }

    /// The engine's `Audio.Sound Pack` value (`SoundPack` in options.h).
    fn native_value(self) -> u8 {
        match self {
            Self::Original => 0,
            Self::D2 => 1,
            Self::D2rClassic => 2,
            Self::D2rRemastered => 3,
        }
    }
}

/// Who decides how the companions carry out their orders. Awaken opens the game's local
/// companion bridge; the built-in AI still plays them whenever Awaken is not connected.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq, Serialize, Deserialize)]
#[serde(rename_all = "snake_case")]
enum CompanionAi {
    BuiltIn,
    #[default]
    Awaken,
}

impl CompanionAi {
    fn label(self) -> &'static str {
        match self {
            Self::BuiltIn => "Built-in",
            Self::Awaken => "Awaken",
        }
    }
}

/// Bump to make every player's next launch clear the D2R import and convert it again,
/// for converter changes an old import cannot pick up (generation 1: GPU-compressed
/// textures and runtime lower-detail models).
const FORCED_REIMPORT: u32 = 1;

#[derive(Clone, Debug, Serialize, Deserialize)]
#[serde(default)]
struct Settings {
    version: u32,
    game: PathBuf,
    runtime: Runtime,
    data_dir: Option<PathBuf>,
    hd_dir: Option<PathBuf>,
    d2r_dir: Option<PathBuf>,
    d2r_install: Option<PathBuf>,
    importer: Option<PathBuf>,
    use_hd: bool,
    /// Master switch for everything imported from D2R (art, interface, D2R sounds).
    /// Off restores original visuals and D2R audio without touching the import. A Diablo II sound pack is not affected.
    use_d2r: bool,
    use_models: bool,
    use_environment: bool,
    resolution: [u32; 2],
    auto_resolution: bool,
    render_mode: String,
    rt: bool,
    rt_quality: String,
    sound_pack: SoundPack,
    /// A folder that already holds imported sound packs (Diablo II or D2R), read in place for the game (`--sound-dir`).
    /// `None` reads the packs from the sound library instead.
    sound_dir: Option<PathBuf>,
    legacy_options: String,
    /// Survivors' Rogue and Sorcerer in single player (Ctrl+click gives them orders). Voice brings them too. The
    /// campaign does not use it: its companions are hired at Ogden's tavern.
    companions: bool,
    companion_voice: bool,
    companion_ai: CompanionAi,
    voice_microphone: Option<String>,
    /// The last [`FORCED_REIMPORT`] generation this player's import was refreshed for.
    reimport_generation: u32,
}

impl Default for Settings {
    fn default() -> Self {
        Self {
            version: 3,
            game: PathBuf::new(),
            runtime: Runtime::Toxoid,
            data_dir: None,
            hd_dir: None,
            d2r_dir: None,
            d2r_install: None,
            importer: None,
            use_hd: true,
            use_d2r: true,
            use_models: true,
            use_environment: true,
            resolution: [1280, 720],
            auto_resolution: false,
            // HD 2D: the 3D renderer builds its ground from the original tiles, so the HD tiles show only here.
            render_mode: "hd".into(),
            rt: false,
            rt_quality: "low".into(),
            sound_pack: SoundPack::Original,
            sound_dir: None,
            companions: false,
            companion_voice: false,
            companion_ai: CompanionAi::Awaken,
            voice_microphone: None,
            legacy_options: Launcher::defaults().text(),
            reimport_generation: 0,
        }
    }
}

impl Settings {
    fn paths(&self) -> AssetPaths {
        AssetPaths {
            game: (!self.game.as_os_str().is_empty()).then(|| self.game.clone()),
            data_dir: self.data_dir.clone(),
            hd_dir: self.hd_dir.clone(),
            d2r_dir: self.d2r_dir.clone(),
            // The chosen folder is what the readiness checks read; imports still go to the sound library.
            sound_mods: self.sound_dir.clone(),
        }
    }

    /// `DX_COMPANION_AI` for the game: Awaken in the 3D game. It plays the companions the campaign hires in game too,
    /// so it does not wait for the Survivors toggle.
    fn companion_ai_env(&self) -> Option<&'static str> {
        (self.runtime == Runtime::Toxoid && self.companion_ai == CompanionAi::Awaken).then_some("awaken")
    }

    /// The Awaken pilot to start with the game: when Awaken plays the companions and the
    /// Unrest launcher named an installed one.
    fn pilot<'a>(&self, installed: Option<&'a Path>) -> Option<&'a Path> {
        self.companion_ai_env().and(installed)
    }

    fn sanitized(mut self) -> Self {
        // v3 made HD 2D the default. A "3d" saved before then is almost always the old default, so it moves once.
        if self.version < 3 && self.render_mode == "3d" {
            self.render_mode = "hd".into();
        }
        self.version = 3;
        self.resolution[0] = self.resolution[0].clamp(640, 7680);
        self.resolution[1] = self.resolution[1].clamp(480, 4320);
        if !["3d", "classic", "hd"].contains(&self.render_mode.as_str()) {
            self.render_mode = "hd".into();
        }
        if !["low", "medium", "high", "ultra"].contains(&self.rt_quality.as_str()) {
            self.rt_quality = "low".into();
        }
        // An empty folder is no folder, not a relative path for the readiness checks to read.
        if self
            .sound_dir
            .as_deref()
            .is_some_and(|dir| dir.as_os_str().is_empty())
        {
            self.sound_dir = None;
        }
        self
    }
}

#[derive(Debug, Default)]
struct Cli {
    game: Option<PathBuf>,
    settings: Option<PathBuf>,
    page: usize,
    help: bool,
    trainer: Option<PathBuf>,
    import_d2r_sounds: Option<PathBuf>,
    join: Option<String>,
    /// `--unrest-launch=FILE`: the token the Unrest launcher started this launcher with.
    unrest_launch: Option<PathBuf>,
    /// `--play`: start the game without the window when setup is complete (`direct_play`).
    play: bool,
}

/// What a Play adds after the game's own arguments: the lobby game to join (the
/// same link a browser or Discord would open), or else the last single-player
/// save to resume. Never both: a join starts a multiplayer game.
fn session_args(join: Option<&str>, resume_last: bool) -> Vec<String> {
    match join {
        Some(id) => vec![format!("damnationx://join/{id}")],
        None if resume_last => vec!["--host-resume-last".into()],
        None => Vec::new(),
    }
}

/// A public lobby game id: 64 lowercase hex digits, as the lobby and the game use.
fn lobby_game_id(id: &str) -> bool {
    id.len() == 64
        && id
            .bytes()
            .all(|b| b.is_ascii_digit() || (b'a'..=b'f').contains(&b))
}

fn cli(args: impl IntoIterator<Item = OsString>) -> Result<Cli, String> {
    let mut result = Cli::default();
    let mut args = args.into_iter();
    while let Some(arg) = args.next() {
        if let Some(path) = crate::unrest_launch::path_in(&arg) {
            result.unrest_launch = Some(path);
            continue;
        }
        match arg.to_str() {
            Some("--help" | "-h") => result.help = true,
            Some("--game") => {
                result.game = Some(args.next().ok_or("--game needs an executable path")?.into())
            }
            Some("--settings") => {
                result.settings = Some(args.next().ok_or("--settings needs a file path")?.into())
            }
            Some("--page") => {
                result.page = match args.next().as_deref().and_then(OsStr::to_str) {
                    Some("library") => 0,
                    Some("options") => 1,
                    Some("sounds") => 2,
                    _ => return Err("--page needs library, options or sounds".into()),
                };
            }
            Some("--join") => match args.next().as_deref().and_then(OsStr::to_str) {
                Some(id) if lobby_game_id(id) => result.join = Some(id.to_owned()),
                _ => return Err("--join needs a 64-character lobby game id".into()),
            },
            Some("--play") => result.play = true,
            Some("--import-d2r-sounds") => {
                result.import_d2r_sounds = Some(
                    args.next()
                        .ok_or("--import-d2r-sounds needs an owned D2R installation folder")?
                        .into(),
                );
            }
            _ if arg.to_string_lossy().starts_with('-') => {
                return Err(format!("Unknown option: {}", arg.to_string_lossy()))
            }
            _ if result.game.is_none() => result.game = Some(arg.into()),
            _ if cfg!(feature = "trainer") && result.trainer.is_none() => {
                result.trainer = Some(arg.into())
            }
            _ => return Err("Only one game executable can be selected".into()),
        }
    }
    Ok(result)
}

fn runtime_for(path: &Path) -> Runtime {
    if path.file_stem().is_some_and(|s| {
        s.to_string_lossy()
            .to_ascii_lowercase()
            .starts_with("devilutionx")
    }) {
        Runtime::Classic
    } else {
        Runtime::Toxoid
    }
}

fn game_executable(path: &Path) -> PathBuf {
    if cfg!(target_os = "macos")
        && path
            .extension()
            .is_some_and(|s| s.eq_ignore_ascii_case("app"))
    {
        for name in ["damnationx_host", "devilutionx", "DamnationX"] {
            let file = path.join("Contents/MacOS").join(name);
            if file.is_file() {
                return file;
            }
        }
    }
    path.to_path_buf()
}

fn nearby_game() -> Option<PathBuf> {
    let parent = std::env::current_exe().ok()?.parent()?.to_path_buf();
    for root in [
        parent.clone(),
        parent.join("bin"),
        parent.join("../Resources"),
        PathBuf::from(crate::assets::SOURCE_ROOT).join("target/release"),
    ] {
        for name in if cfg!(windows) {
            ["damnationx_host.exe", "devilutionx.exe"]
        } else {
            ["damnationx_host", "devilutionx"]
        } {
            let path = root.join(name);
            if path.is_file() {
                return Some(path);
            }
        }
        for name in ["DamnationX.app", "devilutionx.app"] {
            let app = root.join(name);
            let game = game_executable(&app);
            if game.is_file() {
                return Some(game);
            }
        }
    }
    None
}

/// The game to start instead of the saved one: the launcher's own game when nothing is
/// saved, the saved game is gone, or it belongs to a different release package (a
/// PACKAGE.json beside it), as after extracting an update into a new folder. A game the
/// player chose outside a release package is kept.
fn replacement_game(saved: &Path, nearby: Option<PathBuf>) -> Option<PathBuf> {
    let nearby = nearby?;
    if saved.as_os_str().is_empty() || !game_executable(saved).is_file() {
        return Some(nearby);
    }
    let package = |game: &Path| {
        let dir = game_executable(game)
            .canonicalize()
            .ok()?
            .parent()?
            .to_path_buf();
        dir.join("PACKAGE.json").is_file().then_some(dir)
    };
    match (package(saved), package(&nearby)) {
        (Some(old), Some(own)) if old != own => Some(nearby),
        _ => None,
    }
}

/// Whether a saved importer belongs to another release package than this launcher's
/// folder (PACKAGE.json in it or up to two folders above, as for an older release's
/// `resources/d2r-import`). Such a selection is dropped so the importer beside this
/// launcher is found instead. One the player chose outside a release package is kept.
fn importer_from_other_release(saved: &Path, own: Option<&Path>) -> bool {
    let package = |path: &Path| {
        let path = path.canonicalize().ok()?;
        path.ancestors()
            .take(3)
            .find(|dir| dir.join("PACKAGE.json").is_file())
            .map(Path::to_path_buf)
    };
    matches!((package(saved), own.and_then(package)), (Some(saved), Some(own)) if saved != own)
}

fn load_settings(path: &Path, old_path: Option<&Path>) -> (Settings, Option<String>) {
    match std::fs::read_to_string(path) {
        Ok(text) => match serde_json::from_str::<Settings>(&text) {
            Ok(settings) => (settings.sanitized(), None),
            Err(e) => (
                Settings::default(),
                Some(format!("Could not read saved launcher settings: {e}")),
            ),
        },
        Err(e) if e.kind() == std::io::ErrorKind::NotFound => {
            if let Some(text) = old_path.and_then(|p| std::fs::read_to_string(p).ok()) {
                let old = Launcher::from_text(&text);
                let settings = Settings {
                    data_dir: (!old.data_dir.is_empty()).then(|| old.data_dir.into()),
                    hd_dir: (!old.hd_dir.is_empty()).then(|| old.hd_dir.into()),
                    resolution: [old.width, old.height],
                    auto_resolution: old.auto,
                    legacy_options: text,
                    ..Default::default()
                };
                return (settings.sanitized(), None);
            }
            (Settings::default(), None)
        }
        Err(e) => (
            Settings::default(),
            Some(format!("Could not open launcher settings: {e}")),
        ),
    }
}

fn write_settings(path: &Path, text: &str) -> Result<(), String> {
    let parent = path
        .parent()
        .filter(|p| !p.as_os_str().is_empty())
        .unwrap_or(Path::new("."));
    std::fs::create_dir_all(parent).map_err(|e| e.to_string())?;
    let temp = parent.join(format!(".launcher-{}-settings.tmp", std::process::id()));
    std::fs::write(&temp, text).map_err(|e| e.to_string())?;
    std::fs::rename(&temp, path).map_err(|e| {
        let _ = std::fs::remove_file(&temp);
        e.to_string()
    })
}

/// The unattended import changes only the authorized sound selection (and the
/// D2R switch, so the selection is heard). Preserve
/// every other JSON value, including legacy aliases and newer unknown fields.
fn write_sound_selection(path: &Path, fallback: &Settings) -> Result<(), String> {
    let mut value: serde_json::Value = match std::fs::read_to_string(path) {
        Ok(text) => serde_json::from_str(&text)
            .map_err(|e| format!("Cannot update existing settings: {e}"))?,
        Err(e) if e.kind() == std::io::ErrorKind::NotFound => {
            serde_json::to_value(fallback).map_err(|e| e.to_string())?
        }
        Err(e) => return Err(e.to_string()),
    };
    let object = value
        .as_object_mut()
        .ok_or("Launcher settings must be a JSON object")?;
    object.insert(
        "sound_pack".into(),
        serde_json::to_value(SoundPack::D2rRemastered).map_err(|e| e.to_string())?,
    );
    // Absent means on; only a stored "off" needs rewriting.
    if let Some(switch) = object.get_mut("use_d2r") {
        *switch = serde_json::Value::Bool(true);
    }
    write_settings(
        path,
        &serde_json::to_string_pretty(&value).map_err(|e| e.to_string())?,
    )
}

/// Why the headless import cannot run: while a sound folder is chosen, imports are off (they go to the sound library,
/// which the chosen folder replaces for playback). Only the headless command checks this; the Sounds page is already
/// off, and the automatic update after a forced re-import keeps working with a chosen folder.
fn chosen_folder_import_refusal(settings: &Settings) -> Option<String> {
    settings.sound_dir.as_ref().map(|folder| {
        format!(
            "A sound folder is chosen ({}). Imports go to the sound library: choose Use sound library in Sounds first.",
            folder.display()
        )
    })
}

fn sound_import_request(
    settings: &Settings,
    paths: &CachePaths,
    source: PathBuf,
) -> Result<D2rSoundImportRequest, String> {
    let program = game_executable(&settings.game);
    if !program.is_file() {
        return Err("Choose the game executable in Launch options before importing sounds".into());
    }
    Ok(D2rSoundImportRequest {
        program,
        game_dir: source,
        destination: paths.sound_mods.clone(),
        classic_runtime: settings.runtime == Runtime::Classic,
        data_dir: settings.data_dir.clone(),
        stamp: Some(paths.d2r_cache.join(d2r_cache::SOUND_STAMP)),
    })
}

fn import_sounds_without_window(request: D2rSoundImportRequest) -> Result<(), String> {
    let job = JobHandle::spawn(JobRequest::ImportD2rSounds(request));
    loop {
        for event in job.poll() {
            match event {
                JobEvent::Log(line) => println!("{line}"),
                JobEvent::Progress { phase, done, total } => {
                    if let Some(total) = total {
                        println!("{phase}: {done}/{total}");
                    } else {
                        println!("{phase}");
                    }
                }
                JobEvent::Finished(Ok(JobOutcome::ImportedD2rSounds(path, _))) => {
                    println!("Validated sound packs: {}", path.display());
                    return Ok(());
                }
                JobEvent::Finished(Err(error)) => return Err(error),
                JobEvent::Finished(Ok(_)) => {
                    return Err("Sound worker returned an unexpected result".into())
                }
            }
        }
        std::thread::sleep(Duration::from_millis(20));
    }
}

struct MicrophoneScan {
    game: PathBuf,
    result: mpsc::Receiver<Result<Vec<String>, String>>,
}

fn scan_microphones(game: &Path) -> Result<Vec<String>, String> {
    let mut command = std::process::Command::new(game);
    command.arg("--list-voice-microphones");
    #[cfg(windows)]
    {
        use std::os::windows::process::CommandExt;
        command.creation_flags(0x08000000); // CREATE_NO_WINDOW
    }
    let output = command.output().map_err(|error| error.to_string())?;
    if !output.status.success() {
        let error = String::from_utf8_lossy(&output.stderr);
        return Err(if error.trim().is_empty() {
            "The selected host could not list microphones.".into()
        } else {
            error.trim().to_owned()
        });
    }
    serde_json::from_slice(&output.stdout).map_err(|_| "Select a Toxoid host with microphone support.".into())
}

#[derive(Debug)]
struct LaunchPlan {
    game: PathBuf,
    args: Vec<OsString>,
}

fn launch_plan(
    settings: &Settings,
    legacy: &Launcher,
    ready: &AssetReadiness,
) -> Result<LaunchPlan, String> {
    if !ready.game.ready {
        return Err("Choose the game executable in Launch options".into());
    }
    let game = ready
        .game
        .path
        .clone()
        .ok_or("The game executable could not be resolved")?;
    if !ready.base.ready {
        return Err("Select your Diablo game data before playing".into());
    }
    // The D2R master switch only changes flags and mod enables, never files. It covers the D2R packs only: the
    // Diablo II pack is not a D2R asset and plays whenever it is selected.
    let sound_pack = match settings.sound_pack {
        SoundPack::D2 => SoundPack::D2,
        _ if settings.use_d2r => settings.sound_pack,
        _ => SoundPack::Original,
    };
    let selected_sound = match sound_pack {
        SoundPack::Original => None,
        SoundPack::D2 => Some(&ready.d2_sounds),
        SoundPack::D2rClassic => Some(&ready.d2r_sounds_classic),
        SoundPack::D2rRemastered => Some(&ready.d2r_sounds_remastered),
    };
    if selected_sound.is_some_and(|status| !status.ready) {
        // The launcher imports D2R packs only: a Diablo II pack comes from a folder the player already has. While a
        // folder is chosen, imports are off, so the message names the folder instead.
        let message = match sound_pack {
            SoundPack::D2 => {
                "Choose a folder with the imported Diablo II sounds in Sounds, or choose Diablo (original)"
            }
            _ if settings.sound_dir.is_some() => {
                "Choose a folder with the imported D2R sound pack in Sounds, or choose Diablo (original)"
            }
            _ => "Import the selected sound pack in Sounds, or choose Diablo (original)",
        };
        return Err(message.into());
    }
    if settings.use_hd && settings.hd_dir.is_some() && !ready.hd.ready {
        return Err(
            "The selected HD pack needs attention; import it again or switch HD art off".into(),
        );
    }
    if settings.runtime == Runtime::Toxoid && settings.use_d2r && settings.d2r_dir.is_some() {
        if settings.use_models && !ready.d2r_mapping.ready {
            return Err(
                "D2R characters are incomplete; import them or switch characters off".into(),
            );
        }
        if settings.use_environment && !ready.d2r_environment.ready {
            return Err(
                "D2R world assets are incomplete; import them or switch world assets off".into(),
            );
        }
    }
    let mut args: Vec<OsString> = Vec::new();
    let mut push = |flag: &str, value: &OsStr| {
        args.push(flag.into());
        args.push(value.to_owned());
    };
    if settings.runtime == Runtime::Toxoid {
        push("--render-mode", OsStr::new(&settings.render_mode));
        push(
            "--hd",
            OsStr::new(if settings.use_hd && ready.hd.ready {
                "on"
            } else {
                "off"
            }),
        );
        push(
            "--window",
            OsStr::new(&format!(
                "{}x{}",
                settings.resolution[0], settings.resolution[1]
            )),
        );
        push("--ui-size", OsStr::new("1280x720"));
        push(
            "--rt",
            OsStr::new(if settings.rt {
                settings.rt_quality.as_str()
            } else {
                "off"
            }),
        );
        push(
            "--d2r-models",
            OsStr::new(
                if settings.use_d2r && settings.use_models && ready.d2r_mapping.ready {
                    "on"
                } else {
                    "off"
                },
            ),
        );
        push(
            "--d2r-env",
            OsStr::new(
                if settings.use_d2r && settings.use_environment && ready.d2r_environment.ready {
                    "on"
                } else {
                    "off"
                },
            ),
        );
        // Only a folder that holds a valid import: a D2R install folder entered as
        // the models folder would make the game look for imports that aren't there.
        let d2r = [&ready.d2r_mapping, &ready.d2r_environment]
            .into_iter()
            .find(|status| status.ready)
            .and_then(|status| status.path.as_ref());
        if !settings.use_d2r {
            // The host finds the managed import by default; --d2r off makes it ignore all of it.
            push("--d2r", OsStr::new("off"));
            push("--ui-theme", OsStr::new("classic"));
        } else if let Some(dir) = d2r {
            push("--d2r-dir", dir.as_os_str());
        }
        if settings.use_hd {
            if let Some(dir) = ready.hd.path.as_ref().filter(|_| ready.hd.ready) {
                push("--hd-dir", dir.as_os_str());
            }
        }
        args.push("--".into());
    }
    args.extend([
        OsString::from("--diablo"),
        OsString::from("--remember-launch-options"),
    ]);
    if let Some(dir) = &ready.base.path {
        args.extend([OsString::from("--data-dir"), dir.as_os_str().to_owned()]);
    }
    // The chosen sound folder is read in place: nothing is copied into the sound library. It is passed when it holds
    // a pack this launch can play: the Diablo II pack, or a D2R pack while D2R assets are on.
    if let Some(dir) = settings.sound_dir.as_ref().filter(|_| {
        ready.d2_sounds.ready
            || (settings.use_d2r
                && (ready.d2r_sounds_classic.ready || ready.d2r_sounds_remastered.ready))
    }) {
        args.extend([OsString::from("--sound-dir"), dir.as_os_str().to_owned()]);
    }
    if settings.runtime == Runtime::Classic && settings.use_hd {
        if let Some(dir) = ready.hd.path.as_ref().filter(|_| ready.hd.ready) {
            args.extend([
                OsString::from("--hd"),
                OsString::from("--hd-dir"),
                dir.as_os_str().to_owned(),
            ]);
        }
    }
    if settings.runtime == Runtime::Classic {
        args.extend([
            OsString::from("--set"),
            format!(
                "Graphics.HD Graphics={}",
                u8::from(settings.use_hd && ready.hd.ready)
            )
            .into(),
        ]);
    }
    // The Toxoid window has its own resolution; native panels/picking share the
    // fixed 1280x720 UI coordinate space, independent of display size.
    for arg in legacy.args() {
        if arg.starts_with("Graphics.Width=") || arg.starts_with("Graphics.Height=") {
            continue;
        }
        args.extend([OsString::from("--set"), arg.into()]);
    }
    // Native sound selection and actual enabled mods stay in sync, including
    // explicitly returning to original audio after using any imported pack.
    for value in [
        format!("Audio.Sound Pack={}", sound_pack.native_value()),
        format!("Mods.d2sounds={}", u8::from(sound_pack == SoundPack::D2)),
        format!(
            "Mods.d2r-sounds-classic={}",
            u8::from(sound_pack == SoundPack::D2rClassic)
        ),
        format!(
            "Mods.d2r-sounds-advanced={}",
            u8::from(sound_pack == SoundPack::D2rRemastered)
        ),
    ] {
        args.extend([OsString::from("--set"), value.into()]);
    }
    let [width, height] = if settings.runtime == Runtime::Toxoid {
        [1280, 720]
    } else {
        settings.resolution
    };
    for value in [
        format!("Graphics.Width={width}"),
        format!("Graphics.Height={height}"),
    ] {
        args.extend([OsString::from("--set"), value.into()]);
    }
    Ok(LaunchPlan { game, args })
}

struct DesktopLauncher {
    settings: Settings,
    legacy: Launcher,
    paths: CachePaths,
    settings_path: PathBuf,
    saved: String,
    ready: Option<AssetReadiness>,
    requested_paths: AssetPaths,
    job: Option<JobHandle>,
    queued_jobs: VecDeque<JobRequest>,
    phase: String,
    progress: Option<(u64, Option<u64>)>,
    logs: VecDeque<String>,
    notice: Option<(bool, String)>,
    refresh_pending: bool,
    discover: mpsc::Receiver<AssetCandidates>,
    /// The asset discovery has answered (or its thread is gone).
    discovered: bool,
    page: usize,
    cancelling: bool,
    close_after_job: bool,
    confirm_clear: bool,
    game_process: Option<std::process::Child>,
    game_log: Option<PathBuf>,
    /// From `DX_AWAKEN_PILOT`: the pilot installed with Awaken, set by the Unrest launcher.
    awaken_pilot: Option<PathBuf>,
    /// The pilot running beside the game; dropping it stops it.
    pilot: Option<CompanionPilot>,
    /// The token handed to the running game; removed when it exits if the game left it.
    game_token: Option<PathBuf>,
    microphone_scan: Option<MicrophoneScan>,
    microphones: Option<(PathBuf, Result<Vec<String>, String>)>,
    /// Choices to put back once a forced re-import finishes: clearing and importing
    /// reset them.
    forced_restore: Option<(bool, bool, bool, SoundPack)>,
    /// From `--join`: the next Play joins this public lobby game.
    join: Option<String>,
    #[cfg(feature = "trainer")]
    trainer: Option<PathBuf>,
}

impl DesktopLauncher {
    fn new(
        settings: Settings,
        paths: CachePaths,
        settings_path: PathBuf,
        notice: Option<String>,
        _trainer: Option<PathBuf>,
    ) -> Self {
        let (tx, discover) = mpsc::channel();
        std::thread::spawn(move || {
            let _ = tx.send(assets::detect());
        });
        let legacy = Launcher::from_text(&settings.legacy_options);
        let requested_paths = settings.paths();
        let mut result = Self {
            settings,
            legacy,
            paths,
            settings_path,
            saved: String::new(),
            ready: None,
            requested_paths,
            job: None,
            queued_jobs: VecDeque::new(),
            phase: String::new(),
            progress: None,
            logs: VecDeque::new(),
            notice: notice.map(|n| (true, n)),
            refresh_pending: false,
            discover,
            discovered: false,
            page: 0,
            cancelling: false,
            close_after_job: false,
            confirm_clear: false,
            game_process: None,
            game_log: None,
            awaken_pilot: companion_pilot::pilot_from(
                std::env::var_os(companion_pilot::PILOT_ENV).as_deref(),
            ),
            pilot: None,
            game_token: None,
            microphone_scan: None,
            microphones: None,
            forced_restore: None,
            join: None,
            #[cfg(feature = "trainer")]
            trainer: _trainer,
        };
        result.refresh();
        result.queue_forced_reimport();
        result
    }

    /// First launch of a build with a newer [`FORCED_REIMPORT`]: clear the old D2R
    /// import (including the converter's extraction cache) and convert it again
    /// from the player's install, sounds included when they were imported.
    fn queue_forced_reimport(&mut self) {
        if self.settings.reimport_generation >= FORCED_REIMPORT {
            return;
        }
        let cache = self.paths.d2r_cache.clone();
        let sounds_imported = assets::D2R_SOUND_PACKS
            .iter()
            .any(|name| self.paths.sound_mods.join(name).exists());
        let art_imported = cache.join(d2r_cache::ART_STAMP).is_file() || cache.join("glb").is_dir();
        if !art_imported && !sounds_imported {
            // Nothing imported yet: the first import is already current.
            self.settings.reimport_generation = FORCED_REIMPORT;
            return;
        }
        let saved_install = std::fs::read_to_string(cache.join("game_dir.txt"))
            .ok()
            .map(|text| PathBuf::from(text.trim()));
        let Some(game) = self
            .settings
            .d2r_install
            .clone()
            .into_iter()
            .chain(saved_install)
            .find(|path| assets::is_d2r_install(path))
        else {
            // Without the install the import could not be rebuilt; keep it and try next launch.
            self.log("D2R import update skipped: the D2R installation was not found".into());
            return;
        };
        let art = art_imported
            .then(|| {
                assets::select_importer(
                    self.settings.importer.as_deref(),
                    &assets::detect().importers,
                )
                .map(|importer| {
                    JobRequest::ImportD2r(D2rImportRequest {
                        game_dir: game.clone(),
                        cache_dir: cache.clone(),
                        importer_dir: importer,
                        log_file: Some(self.paths.config_dir.join("d2r-convert.log")),
                    })
                })
            })
            .flatten();
        if art_imported && art.is_none() {
            self.log("D2R import update skipped: the importer files were not found".into());
            return;
        }
        let sounds = sounds_imported
            .then(|| sound_import_request(&self.settings, &self.paths, game.clone()).ok())
            .flatten()
            .map(JobRequest::ImportD2rSounds);
        let protected = [
            Some(game.clone()),
            self.settings.data_dir.clone(),
            Some(self.paths.hd_dir.clone()),
        ]
        .into_iter()
        .flatten()
        .collect();
        self.settings.d2r_install = Some(game);
        self.settings.reimport_generation = FORCED_REIMPORT;
        self.forced_restore = Some((
            self.settings.use_d2r,
            self.settings.use_models,
            self.settings.use_environment,
            self.settings.sound_pack,
        ));
        self.log(
            "This version converts D2R art differently; clearing and re-importing it once".into(),
        );
        self.notice = Some((
            false,
            "Updating your D2R import for this version (smaller textures). This runs once.".into(),
        ));
        self.queued_jobs.push_back(JobRequest::ClearD2r {
            cache_dir: cache.clone(),
            sound_mods: self.paths.sound_mods.clone(),
            protected,
        });
        self.queued_jobs.extend(art);
        self.queued_jobs.extend(sounds);
    }

    fn start(&mut self, request: JobRequest) {
        if self.job.is_some() {
            return;
        }
        self.cancelling = false;
        self.progress = None;
        self.phase = "Preparing…".into();
        self.job = Some(JobHandle::spawn(request));
    }

    fn refresh(&mut self) {
        if self.close_after_job {
            return;
        }
        self.ready = None;
        self.requested_paths = self.settings.paths();
        if self.job.is_some() {
            self.refresh_pending = true;
        } else {
            self.start(JobRequest::Inspect(self.settings.paths()));
        }
    }

    fn log(&mut self, text: String) {
        for line in text.lines() {
            if self.logs.len() == 300 {
                self.logs.pop_front();
            }
            self.logs.push_back(line.to_owned());
        }
    }

    fn poll(&mut self) {
        if let Some(child) = &mut self.game_process {
            let state = child.try_wait();
            if !matches!(state, Ok(None)) {
                if let Some(token) = self.game_token.take() {
                    let _ = std::fs::remove_file(token);
                }
            }
            match state {
                Ok(Some(status)) => {
                    self.game_process = None;
                    self.pilot = None;
                    if !status.success() {
                        let log = self
                            .game_log
                            .as_ref()
                            .map(|p| format!(" Game log: {}", p.display()))
                            .unwrap_or_default();
                        self.notice = Some((true, format!("The game exited with {status}.{log}")));
                    } else {
                        self.notice = Some((false, "Game closed.".into()));
                    }
                }
                Ok(None) => {
                    if let Some(Err(error)) = self.pilot.as_mut().map(CompanionPilot::poll) {
                        self.pilot = None;
                        self.notice = Some((
                            true,
                            format!("Awaken stopped ({error}). The built-in AI plays your companions."),
                        ));
                    }
                }
                Err(error) => {
                    self.game_process = None;
                    self.pilot = None;
                    self.notice =
                        Some((true, format!("Could not check the game process: {error}")));
                }
            }
        }
        let found = match self.discover.try_recv() {
            Ok(found) => Some(found),
            Err(mpsc::TryRecvError::Empty) => None,
            Err(mpsc::TryRecvError::Disconnected) => {
                self.discovered = true;
                None
            }
        };
        if let Some(found) = found.filter(|_| !self.close_after_job) {
            self.discovered = true;
            if self.settings.data_dir.is_none() {
                self.settings.data_dir = found.data_dirs.into_iter().next();
            }
            if self.settings.hd_dir.is_none() {
                self.settings.hd_dir = found.hd_dirs.into_iter().next();
            }
            if self.settings.d2r_dir.is_none() {
                self.settings.d2r_dir = found.d2r_dirs.into_iter().next();
            }
            if self.settings.d2r_install.is_none() {
                self.settings.d2r_install = found.d2r_installs.into_iter().next();
            }
            self.settings.importer =
                assets::select_importer(self.settings.importer.as_deref(), &found.importers);
            self.refresh();
        }
        let events = self.job.as_ref().map(JobHandle::poll).unwrap_or_default();
        let mut finished = false;
        for event in events {
            match event {
                JobEvent::Progress { phase, done, total } => {
                    self.phase = phase;
                    self.progress = Some((done, total));
                }
                JobEvent::Log(text) => self.log(text),
                JobEvent::Finished(result) => {
                    finished = true;
                    match result {
                        Ok(JobOutcome::Inspected(ready)) => {
                            // Normalize selected wrapper folders to the actual art roots.
                            // Discovery may have selected newer paths while this check ran.
                            if !self.refresh_pending {
                                if ready.hd.ready {
                                    self.settings.hd_dir = ready.hd.path.clone();
                                }
                                if let Some(path) = ready
                                    .d2r_mapping
                                    .path
                                    .as_ref()
                                    .or(ready.d2r_environment.path.as_ref())
                                {
                                    self.settings.d2r_dir = Some(path.clone());
                                }
                                self.ready = Some(ready);
                            }
                        }
                        Ok(JobOutcome::InstalledHd(path)) => {
                            self.settings.hd_dir = Some(path);
                            self.settings.use_hd = true;
                            self.notice = Some((
                                false,
                                if self.queued_jobs.is_empty() {
                                    "HD art imported into your library."
                                } else {
                                    "Base pack copied; importing the addition…"
                                }
                                .into(),
                            ));
                            self.refresh_pending = true;
                        }
                        Ok(JobOutcome::ImportedD2r(path, reused)) => {
                            self.settings.d2r_dir = Some(path);
                            self.settings.use_d2r = true;
                            self.settings.use_models = true;
                            self.settings.use_environment = true;
                            self.notice = Some((
                                false,
                                if reused {
                                    "D2R art is already imported and unchanged; nothing was converted."
                                } else {
                                    "D2R characters, world, interface and portal imported."
                                }
                                .into(),
                            ));
                            self.refresh_pending = true;
                        }
                        Ok(JobOutcome::ImportedD2rSounds(path, reused)) => {
                            self.log(format!("Sound library: {}", path.display()));
                            self.settings.use_d2r = true;
                            self.settings.sound_pack = SoundPack::D2rRemastered;
                            self.notice = Some((
                                false,
                                if reused {
                                    "D2R sounds are already imported and unchanged. Remastered selected."
                                } else {
                                    "D2R classic and remastered sounds imported. Remastered selected."
                                }
                                .into(),
                            ));
                            self.refresh_pending = true;
                        }
                        Ok(JobOutcome::ClearedD2r(removed)) => {
                            if self
                                .settings
                                .d2r_dir
                                .as_ref()
                                .is_some_and(|dir| dir.starts_with(&self.paths.d2r_cache))
                            {
                                self.settings.d2r_dir = None;
                            }
                            self.settings.sound_pack = SoundPack::Original;
                            self.notice = Some((
                                false,
                                if removed.is_empty() {
                                    "Nothing to clear; no D2R import was found.".into()
                                } else {
                                    format!(
                                        "Cleared the D2R import ({} folder{}). Your D2R installation, saves and other mods were not touched.",
                                        removed.len(),
                                        if removed.len() == 1 { "" } else { "s" }
                                    )
                                },
                            ));
                            self.refresh_pending = true;
                        }
                        Err(error) => {
                            self.queued_jobs.clear();
                            self.log(error.clone());
                            self.notice = Some((true, error));
                        }
                    }
                }
            }
        }
        if finished {
            self.job = None;
            self.progress = None;
            self.cancelling = false;
            if self.queued_jobs.is_empty() {
                if let Some((use_d2r, use_models, use_environment, sound_pack)) =
                    self.forced_restore.take()
                {
                    self.settings.use_d2r = use_d2r;
                    self.settings.use_models = use_models;
                    self.settings.use_environment = use_environment;
                    self.settings.sound_pack = sound_pack;
                }
            }
            if !self.close_after_job {
                if let Some(next) = self.queued_jobs.pop_front() {
                    self.start(next);
                } else if self.refresh_pending {
                    self.refresh_pending = false;
                    self.refresh();
                }
            }
        }
    }

    fn cancel_job(&mut self) {
        self.queued_jobs.clear();
        if let Some(job) = &self.job {
            job.cancel();
            self.cancelling = true;
        }
    }

    fn choose_base(&mut self) {
        if let Some(file) = rfd::FileDialog::new()
            .set_title("Select DIABDAT.MPQ or SPAWN.MPQ")
            .add_filter("Diablo data", &["mpq", "MPQ"])
            .pick_file()
        {
            self.settings.data_dir = file.parent().map(Path::to_path_buf);
            self.refresh();
        }
    }

    fn choose_hd(&mut self) {
        if let Some(folder) = rfd::FileDialog::new()
            .set_title("Select an HD pack folder")
            .pick_folder()
        {
            self.settings.hd_dir = Some(folder);
            self.refresh();
        }
    }

    fn choose_sound(&mut self) {
        if let Some(folder) = rfd::FileDialog::new()
            .set_title("Select the folder that holds your imported Diablo II or D2R sound packs")
            .pick_folder()
        {
            self.settings.sound_dir = Some(folder);
            self.refresh();
        }
    }

    fn import_hd(&mut self, folder: bool) {
        let source = if folder {
            rfd::FileDialog::new()
                .set_title("Import an HD pack folder")
                .pick_folder()
        } else {
            rfd::FileDialog::new()
                .set_title("Import HD pack or 3D add-on ZIP")
                .add_filter("HD pack ZIP", &["zip"])
                .pick_file()
        };
        if let Some(source) = source {
            self.notice = None;
            let addition = JobRequest::InstallHd {
                source,
                destination: self.paths.hd_dir.clone(),
                overlay: true,
            };
            let external = self
                .ready
                .as_ref()
                .filter(|r| r.hd.ready)
                .and_then(|r| r.hd.path.as_ref())
                .filter(|p| *p != &self.paths.hd_dir)
                .cloned();
            if let Some(base) = external {
                self.queued_jobs.push_back(addition);
                self.start(JobRequest::CopyHdReference {
                    source: base,
                    destination: self.paths.hd_dir.clone(),
                });
            } else {
                self.start(addition);
            }
        }
    }

    fn import_d2r(&mut self) {
        let game = self
            .settings
            .d2r_install
            .clone()
            .filter(|p| assets::is_d2r_install(p))
            .or_else(|| {
                rfd::FileDialog::new()
                    .set_title("Select your installed Diablo II Resurrected (Battle.net or Steam)")
                    .pick_folder()
                    .map(|path| assets::d2r_install_root(&path))
            });
        let Some(game) = game else {
            return;
        };
        self.settings.d2r_install = Some(game.clone());
        let discovered = assets::detect();
        let Some(importer) =
            assets::select_importer(self.settings.importer.as_deref(), &discovered.importers)
        else {
            self.page = 1;
            self.notice = Some((
                true,
                "D2R importer files were not found. Fully extract the game-and-launcher ZIP, keeping resources/d2r-import beside the launcher, or select the extracted package/resources folder under Launch options > Importer tools. The D2R installation folder belongs in Import installed D2R, not Importer tools.".into(),
            ));
            return;
        };
        self.settings.importer = Some(importer.clone());
        self.notice = None;
        self.start(JobRequest::ImportD2r(D2rImportRequest {
            game_dir: game,
            cache_dir: self.paths.d2r_cache.clone(),
            importer_dir: importer,
            log_file: Some(self.paths.config_dir.join("d2r-convert.log")),
        }));
    }

    fn import_d2r_sounds(&mut self) {
        let source = self
            .settings
            .d2r_install
            .clone()
            .filter(|p| assets::is_d2r_install(p))
            .or_else(|| {
                rfd::FileDialog::new()
                    .set_title("Select your installed Diablo II Resurrected")
                    .pick_folder()
                    .map(|path| assets::d2r_install_root(&path))
            });
        let Some(source) = source else {
            return;
        };
        match sound_import_request(&self.settings, &self.paths, source.clone()) {
            Ok(request) => {
                self.settings.d2r_install = Some(source);
                self.notice = None;
                self.start(JobRequest::ImportD2rSounds(request));
            }
            Err(error) => self.notice = Some((true, error)),
        }
    }

    fn clear_d2r(&mut self) {
        // Never inside the owned install, the game data or the HD library.
        let protected = [
            self.settings.d2r_install.clone(),
            self.settings.data_dir.clone(),
            Some(self.paths.hd_dir.clone()),
        ]
        .into_iter()
        .flatten()
        .collect();
        self.notice = None;
        self.start(JobRequest::ClearD2r {
            cache_dir: self.paths.d2r_cache.clone(),
            sound_mods: self.paths.sound_mods.clone(),
            protected,
        });
    }

    fn persist(&mut self) {
        self.settings.legacy_options = self.legacy.text();
        let Ok(text) = serde_json::to_string_pretty(&self.settings) else {
            return;
        };
        if text != self.saved {
            match write_settings(&self.settings_path, &text) {
                Ok(()) => self.saved = text,
                Err(e) => {
                    self.notice = Some((true, format!("Could not save launcher choices: {e}")))
                }
            }
        }
    }

    fn play(&mut self, resume_last: bool) {
        if self.settings.paths() != self.requested_paths {
            self.refresh();
            return;
        }
        let Some(ready) = &self.ready else {
            return;
        };
        let plan = match launch_plan(&self.settings, &self.legacy, ready) {
            Ok(p) => p,
            Err(e) => {
                self.notice = Some((true, e));
                return;
            }
        };
        self.persist();
        // With Unrest required, the game starts only with a fresh token from here.
        let token = if crate::unrest_launch::required() {
            match crate::unrest_launch::write_token(&std::env::temp_dir()) {
                Ok(path) => Some(path),
                Err(e) => {
                    self.notice = Some((true, format!("Could not prepare the game start: {e}")));
                    return;
                }
            }
        } else {
            None
        };
        let mut command = std::process::Command::new(&plan.game);
        // The host is a console program and its output goes to game.log (below); without this,
        // Windows opens an empty console window behind the game for as long as it runs.
        #[cfg(windows)]
        {
            use std::os::windows::process::CommandExt;
            command.creation_flags(0x08000000); // CREATE_NO_WINDOW
        }
        if let Some(token) = &token {
            command.arg(crate::unrest_launch::arg_for(token));
        }
        command.args(&plan.args);
        command.args(session_args(
            self.join.as_deref(),
            resume_last && self.settings.runtime == Runtime::Toxoid,
        ));
        command.env_remove("DX_VOICE_MICROPHONE");
        command.env_remove("DX_AWAKEN_SOLO_PARTY");
        let toxoid = self.settings.runtime == Runtime::Toxoid;
        if toxoid && (self.settings.companions || self.settings.companion_voice) {
            command.env("DX_AWAKEN_SOLO_PARTY", "1");
        }
        command.env_remove("DX_COMPANION_AI");
        if let Some(ai) = self.settings.companion_ai_env() {
            command.env("DX_COMPANION_AI", ai);
        }
        if toxoid && self.settings.companion_voice {
            if let Some(name) = &self.settings.voice_microphone {
                command.env("DX_VOICE_MICROPHONE", name);
            }
        }
        if self.settings.runtime == Runtime::Toxoid {
            if let Some(parent) = plan.game.parent() {
                for candidate in [
                    parent.join("assets"),
                    parent.join("../Resources/assets"),
                    parent.join("../Resources"),
                ] {
                    if candidate.join("txtdata/spells/spelldat.tsv").is_file() {
                        command.arg("--host-assets-dir").arg(candidate);
                        break;
                    }
                }
            }
        }
        if let Some(parent) = plan.game.parent() {
            command.current_dir(parent);
        }
        // Keep diagnostics available even when a Windows console disappears or
        // the game exits immediately after a successful spawn.
        self.game_log = None;
        let log_path = self.paths.config_dir.join("game.log");
        if std::fs::create_dir_all(&self.paths.config_dir).is_ok() {
            if let Ok(log) = std::fs::File::create(&log_path) {
                if let Ok(stderr) = log.try_clone() {
                    command.stdout(log).stderr(stderr);
                    self.game_log = Some(log_path);
                }
            }
        }
        match command.spawn() {
            Ok(child) => {
                // Used once the game has started: a failed start keeps it for the next Play.
                self.join = None;
                self.game_process = Some(child);
                self.game_token = token;
                self.notice = Some((false, "Game running.".into()));
                self.pilot = None;
                if let Some(program) = self.settings.pilot(self.awaken_pilot.as_deref()) {
                    let port = companion_pilot::bridge_port(
                        std::env::var_os(companion_pilot::BRIDGE_PORT_ENV).as_deref(),
                    );
                    let log = self.paths.config_dir.join("awaken-pilot.log");
                    match CompanionPilot::start(program, port, log) {
                        Ok(pilot) => self.pilot = Some(pilot),
                        Err(error) => {
                            self.notice = Some((
                                true,
                                format!("Game running, but Awaken could not start ({error}). The built-in AI plays your companions."),
                            ))
                        }
                    }
                }
            }
            Err(e) => {
                if let Some(token) = token {
                    let _ = std::fs::remove_file(token);
                }
                let hint = if cfg!(windows) && e.raw_os_error() == Some(740) {
                    " Windows requires administrator permission for this executable. Remove its 'Run this program as an administrator' compatibility setting, or start the launcher with the same permission."
                } else {
                    ""
                };
                self.notice = Some((
                    true,
                    format!("Could not start {}: {e}.{hint}", plan.game.display()),
                ))
            }
        }
    }

    /// Nothing left to wait for before a Play: discovery answered, no asset job runs or
    /// waits, and the last check covers the current paths.
    fn settled(&self) -> bool {
        self.discovered
            && self.job.is_none()
            && self.queued_jobs.is_empty()
            && !self.refresh_pending
            && self.ready.is_some()
            && self.settings.paths() == self.requested_paths
    }

    /// `--play`: once setup is complete, starts the game as Play does and waits for it
    /// with no window, running the Awaken companion beside it as usual. False, with the
    /// reason in `notice`, when the window is needed: setup needs attention or takes longer
    /// than `DIRECT_PLAY_SETUP_WAIT`, the game could not start, or it exited with an error.
    fn direct_play(&mut self) -> bool {
        let deadline = Instant::now() + DIRECT_PLAY_SETUP_WAIT;
        while !self.settled() {
            if Instant::now() >= deadline {
                return false;
            }
            std::thread::sleep(Duration::from_millis(50));
            self.poll();
        }
        let plan = self.ready.as_ref().map(|ready| launch_plan(&self.settings, &self.legacy, ready));
        if !matches!(plan, Some(Ok(_))) {
            return false;
        }
        self.play(false);
        while self.game_process.is_some() {
            std::thread::sleep(Duration::from_millis(250));
            self.poll();
        }
        // poll leaves "Game closed." or why the game stopped; play leaves why it did not start.
        !matches!(self.notice, Some((true, _)))
    }

    fn library(&mut self, ui: &mut egui::Ui) {
        let ready = self.ready.clone().unwrap_or_default();
        let idle = self.job.is_none();
        card(ui, "01", "Diablo game data", &ready.base, |ui| {
            ui.label("Select your Diablo archive. HD and D2R art are optional additions.");
            path_label(ui, self.settings.data_dir.as_deref());
            if ui
                .add_enabled(idle, egui::Button::new("Choose game data…"))
                .clicked()
            {
                self.choose_base();
            }
        });
        ui.add_space(10.0);
        card(ui, "02", "HD art pack", &ready.hd, |ui| {
            ui.label("HD art is optional and supplied separately by the DamnationX team. You can play with classic art or import D2R without this pack.");
            ui.label("Use an existing pack, or import a ZIP/folder into your library. Further imports add to the managed pack.");
            path_label(ui, self.settings.hd_dir.as_deref());
            ui.horizontal_wrapped(|ui| {
                if ui
                    .add_enabled(idle, egui::Button::new("Use folder…"))
                    .clicked()
                {
                    self.choose_hd();
                }
                if ui
                    .add_enabled(idle, egui::Button::new("Import ZIP…"))
                    .clicked()
                {
                    self.import_hd(false);
                }
                if ui
                    .add_enabled(idle, egui::Button::new("Import folder…"))
                    .clicked()
                {
                    self.import_hd(true);
                }
                ui.add_enabled(
                    idle && self.settings.hd_dir.is_some(),
                    egui::Checkbox::new(&mut self.settings.use_hd, "Use HD art"),
                );
            });
        });
        ui.add_space(10.0);
        let d2r = AssetStatus {
            ready: ready.d2r_ready(),
            path: self.settings.d2r_dir.clone(),
            detail: if self.settings.d2r_dir.is_some() {
                "Characters, world, interface and animated portal".into()
            } else {
                "Import from your own D2R installation, or select a converted cache".into()
            },
        };
        card(ui, "03", "Diablo II: Resurrected", &d2r, |ui| {
            ui.label("Bring D2R characters, scenery and interface into Tristram.");
            ui.small("The included converter imports assets locally from your D2R installation.");
            path_label(ui, self.settings.d2r_dir.as_deref());
            ui.horizontal_wrapped(|ui| {
                if ui
                    .add_enabled(idle, egui::Button::new("Import installed D2R…"))
                    .clicked()
                {
                    self.import_d2r();
                }
                if ui
                    .add_enabled(idle, egui::Button::new("Use converted assets…"))
                    .clicked()
                {
                    if let Some(path) = rfd::FileDialog::new()
                        .set_title("Select converted D2R cache or its glb folder")
                        .pick_folder()
                    {
                        self.settings.d2r_dir = Some(path);
                        self.refresh();
                    }
                }
                if ui.button("D2R sounds…").clicked() {
                    self.page = 2;
                }
            });
            let imported = ready.d2r_mapping.ready
                || ready.d2r_environment.ready
                || ready.d2r_ui.ready
                || ready.d2r_sounds_classic.ready
                || ready.d2r_sounds_remastered.ready;
            ui.add_space(4.0);
            ui.add_enabled(
                idle && imported,
                egui::Checkbox::new(
                    &mut self.settings.use_d2r,
                    egui::RichText::new("Use Diablo II: Resurrected assets").color(IVORY),
                ),
            )
            .on_hover_text("Switch between D2R and original art, interface and D2R sounds instantly. Nothing is re-imported.")
            .on_disabled_hover_text("Import from your D2R installation first.");
            if !imported {
                ui.label(
                    egui::RichText::new("Nothing imported yet. Imports are cached: repeating one only converts what is missing or changed.")
                        .small()
                        .color(MUTED),
                );
            } else if !self.settings.use_d2r {
                ui.label(
                    egui::RichText::new(
                        "Original Diablo art and interface; D2R sounds are off. Your import stays cached.",
                    )
                    .small()
                    .color(MUTED),
                );
            }
            if self.settings.d2r_dir.is_some() {
                ui.horizontal_wrapped(|ui| {
                    ui.add_enabled(
                        idle && self.settings.use_d2r,
                        egui::Checkbox::new(&mut self.settings.use_models, "Characters"),
                    );
                    ui.add_enabled(
                        idle && self.settings.use_d2r,
                        egui::Checkbox::new(&mut self.settings.use_environment, "World"),
                    );
                    for (label, status) in [
                        ("Characters", &ready.d2r_mapping),
                        ("World", &ready.d2r_environment),
                        ("Interface", &ready.d2r_ui),
                        ("Portal", &ready.d2r_portal),
                    ] {
                        ui.label(
                            egui::RichText::new(format!(
                                "{label}: {}",
                                if status.ready { "ready" } else { "missing" }
                            ))
                            .small()
                            .color(if status.ready {
                                GREEN
                            } else {
                                MUTED
                            }),
                        )
                        .on_hover_text(&status.detail);
                    }
                });
            }
            let managed = self.paths.d2r_cache.exists()
                || assets::D2R_SOUND_PACKS
                    .iter()
                    .any(|name| self.paths.sound_mods.join(name).exists());
            ui.add_space(4.0);
            if self.confirm_clear && idle {
                ui.horizontal_wrapped(|ui| {
                    ui.label(
                        egui::RichText::new("Delete the imported D2R art and sounds? You can import again afterwards.")
                            .color(ERROR),
                    );
                    if ui.button("Delete import").clicked() {
                        self.confirm_clear = false;
                        self.clear_d2r();
                    }
                    if ui.button("Cancel").clicked() {
                        self.confirm_clear = false;
                    }
                });
            } else if ui
                .add_enabled(idle && managed, egui::Button::new("Clear D2R import…"))
                .on_hover_text(format!(
                    "Removes only what the launcher imported:\n{}\n{}\nNever your D2R installation, saves, other mods or a converted folder you selected yourself.",
                    self.paths.d2r_cache.display(),
                    assets::D2R_SOUND_PACKS
                        .map(|name| self.paths.sound_mods.join(name).display().to_string())
                        .join("\n")
                ))
                .on_disabled_hover_text("No launcher-imported D2R assets were found.")
                .clicked()
            {
                self.confirm_clear = true;
            }
        });
        ui.add_space(10.0);
        ui.horizontal(|ui| {
            if ui
                .add_enabled(idle, egui::Button::new("Refresh asset checks"))
                .clicked()
            {
                self.refresh();
            }
            ui.weak("Artwork stays in your user library.");
        });
    }

    fn sounds(&mut self, ui: &mut egui::Ui) {
        let idle = self.job.is_none();
        let ready = self.ready.clone().unwrap_or_default();
        ui.heading("Diablo II and Resurrected sounds");
        ui.label(
            "Bring the sounds of your own D2R installation into DamnationX, or use a folder of sounds you already imported.",
        );
        if !self.settings.use_d2r {
            ui.label(
                egui::RichText::new(
                    "D2R assets are switched off in Library; D2R sounds will not play.",
                )
                .color(GOLD),
            );
        }
        ui.add_space(12.0);
        let sound_folder = self
            .settings
            .sound_dir
            .clone()
            .unwrap_or_else(|| self.paths.sound_mods.clone());
        let status = AssetStatus {
            ready: ready.d2r_sounds_classic.ready && ready.d2r_sounds_remastered.ready,
            path: Some(sound_folder.clone()),
            detail: "Classic and remastered audio are imported separately from artwork.".into(),
        };
        card(ui, "01", "Import owned D2R sounds", &status, |ui| {
            ui.label("Imports both Classic and Remastered packs. Original Diablo audio remains available.");
            ui.label("Or use a folder that already holds imported packs (d2sounds, d2r-sounds-classic or d2r-sounds-advanced). It is read in place: nothing is copied.");
            if let Some(path) = &self.settings.d2r_install {
                path_label(ui, Some(path));
            }
            ui.horizontal_wrapped(|ui| {
                let label = if self.settings.sound_dir.is_some() {
                    "Chosen folder"
                } else {
                    "Sound library"
                };
                ui.label(egui::RichText::new(label).strong().color(IVORY));
                path_label(ui, Some(sound_folder.as_path()));
            });
            // Imports write to the sound library, so they are off while a folder is chosen. The game reads a chosen
            // folder in its place when D2R sounds are on and it holds a ready pack (see `--sound-dir` in the launch args).
            let importable = idle && self.settings.sound_dir.is_none();
            if self.settings.sound_dir.is_some() {
                ui.weak(
                    "Import is off while a folder is chosen. Click \"Use sound library\" to import.",
                );
            }
            ui.horizontal_wrapped(|ui| {
                if ui
                    .add_enabled(importable, egui::Button::new("Import D2R sounds…"))
                    .on_disabled_hover_text(
                        "Imports go to the sound library. Click \"Use sound library\" first.",
                    )
                    .clicked()
                {
                    self.import_d2r_sounds();
                }
                if ui
                    .add_enabled(idle, egui::Button::new("Use folder…"))
                    .clicked()
                {
                    self.choose_sound();
                }
                if self.settings.sound_dir.is_some()
                    && ui
                        .add_enabled(idle, egui::Button::new("Use sound library"))
                        .clicked()
                {
                    self.settings.sound_dir = None;
                    self.refresh();
                }
                if ui
                    .add_enabled(idle, egui::Button::new("Choose D2R installation…"))
                    .clicked()
                {
                    if let Some(path) = rfd::FileDialog::new()
                        .set_title("Select your installed Diablo II Resurrected")
                        .pick_folder()
                    {
                        self.settings.d2r_install = Some(assets::d2r_install_root(&path));
                    }
                }
                if ui
                    .add_enabled(idle, egui::Button::new("Refresh checks"))
                    .clicked()
                {
                    self.refresh();
                }
            });
            for (label, state) in [
                ("Diablo II", &ready.d2_sounds),
                ("D2R Classic", &ready.d2r_sounds_classic),
                ("D2R Remastered", &ready.d2r_sounds_remastered),
            ] {
                ui.horizontal_wrapped(|ui| {
                    ui.label(egui::RichText::new(label).strong().color(IVORY));
                    ui.label(
                        egui::RichText::new(if state.ready {
                            &state.detail
                        } else {
                            "Not imported"
                        })
                        .color(if state.ready { GREEN } else { MUTED }),
                    )
                    .on_hover_text(&state.detail);
                });
            }
        });
        ui.add_space(16.0);
        egui::Frame::new()
            .fill(egui::Color32::from_rgb(23, 24, 27))
            .inner_margin(20.0)
            .corner_radius(5)
            .show(ui, |ui| {
                ui.label(
                    egui::RichText::new("YOUR SOUNDS. YOUR DESCENT.")
                        .color(GOLD)
                        .strong(),
                );
                ui.add_space(10.0);
                ui.horizontal_wrapped(|ui| {
                    ui.label("Sound pack");
                    ui.add_enabled_ui(idle, |ui| {
                        egui::ComboBox::from_id_salt("sound_pack")
                            .selected_text(self.settings.sound_pack.label())
                            .width(260.0)
                            .show_ui(ui, |ui| {
                                for (pack, available) in [
                                    (SoundPack::Original, true),
                                    (SoundPack::D2, ready.d2_sounds.ready),
                                    (SoundPack::D2rClassic, ready.d2r_sounds_classic.ready),
                                    (SoundPack::D2rRemastered, ready.d2r_sounds_remastered.ready),
                                ] {
                                    ui.add_enabled_ui(available, |ui| {
                                        ui.selectable_value(
                                            &mut self.settings.sound_pack,
                                            pack,
                                            pack.label(),
                                        );
                                    });
                                }
                            });
                    });
                    ui.label(
                        egui::RichText::new(
                            if self.settings.sound_pack == SoundPack::D2rRemastered {
                                "REMASTERED SELECTED"
                            } else {
                                "YOUR CHOICE"
                            },
                        )
                        .small()
                        .color(GREEN),
                    );
                });
                ui.add_space(8.0);
                ui.label(
                    "Use original Diablo, Diablo II, D2R Classic, or D2R Remastered sounds when you play.",
                );
            });
        ui.add_space(14.0);
        ui.weak("Imported locally from your installed game. Sound import does not require graphics conversion.");
    }

    fn microphone_options(&mut self, ui: &mut egui::Ui) {
        ui.weak("In the campaign, hire companions at Ogden's tavern. Ctrl+click gives them orders.");
        ui.checkbox(&mut self.settings.companions, "Bring companions to Survivors");
        ui.checkbox(&mut self.settings.companion_voice, "Enable companion voice (F4)");
        ui.horizontal(|ui| {
            ui.label("Companion AI");
            egui::ComboBox::from_id_salt("companion_ai")
                .selected_text(self.settings.companion_ai.label())
                .show_ui(ui, |ui| {
                    for ai in [CompanionAi::Awaken, CompanionAi::BuiltIn] {
                        ui.selectable_value(&mut self.settings.companion_ai, ai, ai.label());
                    }
                });
        });
        if self.settings.companion_ai == CompanionAi::Awaken {
            ui.weak(if self.awaken_pilot.is_some() {
                "Awaken starts with the game and plays your companions once it connects. Until then, and if it stops, the built-in AI does."
            } else {
                "To have Awaken play your companions, install Awaken in the Unrest launcher and start DamnationX from there. Until then, the built-in AI plays them."
            });
        }
        if !self.settings.companion_voice {
            return;
        }
        let game = game_executable(&self.settings.game);
        if !game.is_file() {
            ui.label("Choose a Toxoid game executable to list microphones.");
            return;
        }
        if let Some(scan) = &self.microphone_scan {
            match scan.result.try_recv() {
                Ok(result) => {
                    self.microphones = Some((scan.game.clone(), result));
                    self.microphone_scan = None;
                }
                Err(mpsc::TryRecvError::Disconnected) => {
                    self.microphones = Some((scan.game.clone(), Err("Microphone scan stopped.".into())));
                    self.microphone_scan = None;
                }
                Err(mpsc::TryRecvError::Empty) => {}
            }
        }
        let cached = self.microphones.as_ref().filter(|(scanned, _)| *scanned == game);
        let refresh = ui.button("Refresh microphones").clicked();
        if self.microphone_scan.is_none() && (refresh || cached.is_none()) {
            let (tx, result) = mpsc::channel();
            let selected_game = game.clone();
            let ctx = ui.ctx().clone();
            std::thread::spawn(move || {
                let _ = tx.send(scan_microphones(&selected_game));
                ctx.request_repaint();
            });
            self.microphone_scan = Some(MicrophoneScan { game, result });
        }
        let names = match cached.map(|(_, result)| result) {
            Some(Ok(names)) => names.as_slice(),
            Some(Err(error)) => {
                ui.weak(error);
                &[]
            }
            None => &[],
        };
        if self.microphone_scan.is_some() {
            ui.weak("Checking recording devices…");
        }
        let selected = &mut self.settings.voice_microphone;
        ui.horizontal(|ui| {
            ui.label("Microphone");
            egui::ComboBox::from_id_salt("voice_microphone")
                .selected_text(selected.as_deref().unwrap_or("System default"))
                .show_ui(ui, |ui| {
                    ui.selectable_value(selected, None, "System default");
                    for name in names {
                        ui.selectable_value(selected, Some(name.clone()), name);
                    }
                });
        });
        if selected.as_ref().is_some_and(|name| !names.contains(name))
            && self.microphone_scan.is_none()
        {
            ui.weak("The saved microphone is unavailable. Reconnect it or choose another.");
        }
    }

    fn options(&mut self, ui: &mut egui::Ui) {
        let idle = self.job.is_none();
        ui.add_enabled_ui(idle, |ui| {
            ui.heading("Game & display");
            ui.horizontal(|ui| {
                ui.label("Game runtime");
                egui::ComboBox::from_id_salt("runtime")
                    .selected_text(if self.settings.runtime == Runtime::Toxoid {
                        "3D game (Toxoid)"
                    } else {
                        "Classic SDL game"
                    })
                    .show_ui(ui, |ui| {
                        ui.selectable_value(
                            &mut self.settings.runtime,
                            Runtime::Toxoid,
                            "3D game (Toxoid)",
                        );
                        ui.selectable_value(
                            &mut self.settings.runtime,
                            Runtime::Classic,
                            "Classic SDL game",
                        );
                    });
            });
            ui.horizontal(|ui| {
                ui.label("Game executable");
                path_edit(ui, &mut self.settings.game);
                if ui.button("Browse…").clicked() {
                    if let Some(game) = rfd::FileDialog::new()
                        .set_title("Select damnationx_host or the classic game executable")
                        .pick_file()
                    {
                        let game = game_executable(&game);
                        self.settings.runtime = runtime_for(&game);
                        self.settings.game = game;
                    }
                }
            });
            if self.settings.runtime == Runtime::Toxoid {
                self.microphone_options(ui);
            }
            ui.horizontal(|ui| {
                ui.label("Resolution");
                egui::ComboBox::from_id_salt("native_resolution")
                    .selected_text(format!(
                        "{} × {}",
                        self.settings.resolution[0], self.settings.resolution[1]
                    ))
                    .show_ui(ui, |ui| {
                        for &(w, h) in RESOLUTIONS {
                            if ui
                                .selectable_label(
                                    self.settings.resolution == [w, h],
                                    format!("{w} × {h}"),
                                )
                                .clicked()
                            {
                                self.settings.resolution = [w, h];
                                self.settings.auto_resolution = false;
                            }
                        }
                    });
                ui.checkbox(&mut self.settings.auto_resolution, "Match display");
            });
            if self.settings.runtime == Runtime::Toxoid {
                ui.horizontal(|ui| {
                    ui.label("Renderer");
                    renderer_combo(ui, "render_mode", &mut self.settings.render_mode);
                    ui.checkbox(&mut self.settings.rt, "Ray tracing")
                        .on_hover_text("Optional on supported GPUs. Disabled by default.");
                    ui.add_enabled_ui(self.settings.rt, |ui| {
                        egui::ComboBox::from_id_salt("rt_quality")
                            .selected_text(&self.settings.rt_quality)
                            .show_ui(ui, |ui| {
                                for tier in ["low", "medium", "high", "ultra"] {
                                    ui.selectable_value(
                                        &mut self.settings.rt_quality,
                                        tier.into(),
                                        tier,
                                    );
                                }
                            });
                    });
                });
            }
            ui.add_space(10.0);
            ui.separator();
            ui.heading("Gameplay");
            for (i, (key, label, _)) in TOGGLES
                .iter()
                .enumerate()
                .filter(|(_, (key, ..))| key.starts_with("Game.") || key.starts_with("Mods."))
            {
                let _ = key;
                ui.checkbox(&mut self.legacy.on[i], *label);
            }
            if self.settings.runtime == Runtime::Classic {
                ui.separator();
                ui.heading("Classic display");
                for (i, (_, label, _)) in TOGGLES
                    .iter()
                    .enumerate()
                    .filter(|(_, (key, ..))| key.starts_with("Graphics."))
                {
                    ui.checkbox(&mut self.legacy.on[i], *label);
                }
            }
            ui.add_space(10.0);
            ui.separator();
            egui::CollapsingHeader::new("Import tools & library locations").show(ui, |ui| {
                ui.label("D2R conversion uses the included native importer and archive helper.");
                optional_path_picker(ui, "Importer tools", &mut self.settings.importer);
                optional_path_picker(ui, "Installed D2R", &mut self.settings.d2r_install);
                ui.weak(format!("HD library: {}", self.paths.hd_dir.display()));
                ui.weak(format!("D2R library: {}", self.paths.d2r_cache.display()));
                ui.weak(format!("Settings: {}", self.settings_path.display()));
            });
            #[cfg(feature = "trainer")]
            if let Some(trainer) = &self.trainer {
                if ui.button("Developer trainer").clicked() {
                    if let Err(e) = std::process::Command::new(trainer).spawn() {
                        self.notice = Some((true, e.to_string()));
                    }
                }
            }
        });
    }
}

const RENDERERS: [(&str, &str, &str); 3] = [
    ("hd", "HD 2D", "The HD art pack's tiles, sprites and interface. Without a pack, the original art."),
    ("classic", "Classic", "The original graphics."),
    ("3d", "3D (preview)", "3D buildings and heroes; the ground uses the original tiles. HD tiles show in HD 2D."),
];

/// The renderer choice, shown in Launch options and beside Play (one setting).
fn renderer_combo(ui: &mut egui::Ui, id: &str, render_mode: &mut String) {
    let current = RENDERERS.iter().find(|r| r.0 == render_mode.as_str()).unwrap_or(&RENDERERS[0]);
    egui::ComboBox::from_id_salt(id)
        .selected_text(current.1)
        .show_ui(ui, |ui| {
            for (value, label, help) in RENDERERS {
                ui.selectable_value(render_mode, value.into(), label).on_hover_text(help);
            }
        })
        .response
        .on_hover_text(current.2);
}

fn path_label(ui: &mut egui::Ui, path: Option<&Path>) {
    ui.label(
        egui::RichText::new(
            path.map(|p| p.display().to_string())
                .unwrap_or_else(|| "No folder selected".into()),
        )
        .small()
        .color(MUTED),
    )
    .on_hover_text(path.map(|p| p.display().to_string()).unwrap_or_default());
}

fn path_edit(ui: &mut egui::Ui, path: &mut PathBuf) {
    let mut value = path.to_string_lossy().into_owned();
    if ui
        .add(egui::TextEdit::singleline(&mut value).desired_width(300.0))
        .changed()
    {
        *path = value.into();
    }
}

fn optional_path_picker(ui: &mut egui::Ui, label: &str, path: &mut Option<PathBuf>) {
    ui.horizontal(|ui| {
        ui.label(label);
        path_label(ui, path.as_deref());
        if ui.button("Browse…").clicked() {
            if let Some(folder) = rfd::FileDialog::new().set_title(label).pick_folder() {
                *path = Some(folder);
            }
        }
    });
}

fn card(
    ui: &mut egui::Ui,
    index: &str,
    title: &str,
    status: &AssetStatus,
    contents: impl FnOnce(&mut egui::Ui),
) {
    egui::Frame::new()
        .fill(egui::Color32::from_rgb(23, 24, 27))
        .stroke(egui::Stroke::new(1.0, egui::Color32::from_rgb(72, 64, 46)))
        .inner_margin(18.0)
        .corner_radius(5)
        .show(ui, |ui| {
            ui.set_width(ui.available_width());
            ui.horizontal(|ui| {
                ui.label(egui::RichText::new(index).color(GOLD).strong());
                ui.label(egui::RichText::new(title).size(20.0).color(IVORY));
                ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                    ui.label(
                        egui::RichText::new(if status.ready { "READY" } else { "NOT SET UP" })
                            .small()
                            .color(if status.ready { GREEN } else { MUTED }),
                    )
                    .on_hover_text(&status.detail);
                });
            });
            ui.add_space(8.0);
            contents(ui);
            if !status.ready && status.path.is_some() {
                ui.label(egui::RichText::new(&status.detail).small().color(GOLD));
            }
        });
}

fn style(ctx: &egui::Context) {
    ctx.set_theme(egui::Theme::Dark);
    let mut style = (*ctx.style_of(egui::Theme::Dark)).clone();
    style.visuals = egui::Visuals::dark();
    style.visuals.override_text_color = Some(IVORY);
    style.visuals.panel_fill = egui::Color32::from_rgb(12, 14, 18);
    style.visuals.window_fill = egui::Color32::from_rgb(23, 24, 27);
    style.visuals.faint_bg_color = egui::Color32::from_rgb(30, 30, 29);
    style.visuals.selection.bg_fill = egui::Color32::from_rgb(83, 67, 38);
    style.visuals.widgets.inactive.bg_fill = egui::Color32::from_rgb(35, 34, 32);
    style.visuals.widgets.inactive.bg_stroke =
        egui::Stroke::new(1.0, egui::Color32::from_rgb(91, 77, 49));
    style.visuals.widgets.hovered.bg_fill = egui::Color32::from_rgb(61, 50, 33);
    style.visuals.widgets.hovered.bg_stroke = egui::Stroke::new(1.0, GOLD);
    style.visuals.widgets.active.bg_fill = egui::Color32::from_rgb(79, 61, 33);
    style.spacing.item_spacing = egui::vec2(10.0, 8.0);
    style.spacing.button_padding = egui::vec2(13.0, 8.0);
    style
        .text_styles
        .insert(egui::TextStyle::Body, egui::FontId::proportional(15.0));
    style
        .text_styles
        .insert(egui::TextStyle::Button, egui::FontId::proportional(15.0));
    ctx.set_style_of(egui::Theme::Dark, style);
}

impl eframe::App for DesktopLauncher {
    fn ui(&mut self, ui: &mut egui::Ui, _frame: &mut eframe::Frame) {
        if ui.ctx().input(|i| i.viewport().close_requested()) && self.job.is_some() {
            ui.ctx()
                .send_viewport_cmd(egui::ViewportCommand::CancelClose);
            self.close_after_job = true;
            self.cancel_job();
        }
        self.poll();
        if self.close_after_job && self.job.is_none() {
            ui.ctx().send_viewport_cmd(egui::ViewportCommand::Close);
        }
        if let Some(job) = &self.job {
            ui.ctx().request_repaint_after(if job.is_finished() {
                Duration::ZERO
            } else {
                Duration::from_millis(80)
            });
        } else {
            ui.ctx().request_repaint_after(Duration::from_millis(500));
        }
        if self.settings.auto_resolution {
            if let Some(size) = ui.ctx().input(|i| {
                i.viewport()
                    .monitor_size
                    .map(|s| s * i.viewport().native_pixels_per_point.unwrap_or(1.0))
            }) {
                self.settings.resolution = [
                    (size.x as u32).clamp(640, 7680),
                    (size.y as u32).clamp(480, 4320),
                ];
            }
        }
        egui::CentralPanel::default().show(ui,|ui| {
            ui.add_space(8.0);
            ui.horizontal(|ui| {
                ui.vertical(|ui| {
                    ui.label(egui::RichText::new("DAMNATIONX").size(33.0).strong().color(GOLD));
                    ui.label(egui::RichText::new("PREPARE YOUR DESCENT").small().color(MUTED));
                });
                ui.with_layout(egui::Layout::right_to_left(egui::Align::Center),|ui| {
                    ui.selectable_value(&mut self.page,2,"Sounds"); ui.selectable_value(&mut self.page,1,"Launch options"); ui.selectable_value(&mut self.page,0,"Asset library");
                });
            });
            ui.add_space(12.0);ui.separator();ui.add_space(8.0);
            egui::Panel::bottom("playbar").frame(egui::Frame::new().inner_margin(12.0)).show(ui,|ui| {
                if let Some((error,text))=&self.notice {ui.label(egui::RichText::new(text).color(if *error {ERROR} else {GREEN}));ui.add_space(6.0);}
                if self.job.is_some() {
                    ui.horizontal(|ui| {
                        ui.spinner();ui.label(if self.cancelling {"Stopping and preserving existing assets…"} else {&self.phase});
                        if ui.add_enabled(!self.cancelling,egui::Button::new("Cancel")).clicked() {self.cancel_job();}
                    });
                    if let Some((done,Some(total)))=self.progress.filter(|(_,t)|t.is_some_and(|v|v>0)) {
                        ui.add(egui::ProgressBar::new((done as f64/total as f64).clamp(0.0,1.0) as f32).text(format!("{done} / {total}")));
                    }
                }
                let plan=self.ready.as_ref().map(|r|launch_plan(&self.settings,&self.legacy,r));
                let can_play=self.job.is_none() && self.game_process.is_none() && plan.as_ref().is_some_and(|r|r.is_ok());
                ui.horizontal(|ui| {
                    let response=ui.add_enabled(can_play,egui::Button::new(egui::RichText::new("PLAY").size(22.0).strong().color(GOLD)).min_size(egui::vec2(200.0,48.0)));
                    if response.clicked() {self.play(false);}
                    if self.settings.runtime == Runtime::Toxoid {
                        // A pending lobby join starts a multiplayer game, never a single-player save.
                        let resume = ui.add_enabled(can_play && self.join.is_none(), egui::Button::new("Resume Save").min_size(egui::vec2(124.0, 48.0)))
                            .on_hover_text("Load the last single-player save")
                            .on_disabled_hover_text(if self.join.is_some() {"Press Play to join the lobby game"} else {"Load the last single-player save"});
                        if resume.clicked() { self.play(true); }
                        ui.vertical(|ui| {
                            ui.label(egui::RichText::new("Graphics").small().color(MUTED));
                            renderer_combo(ui, "playbar_render_mode", &mut self.settings.render_mode);
                        });
                    }
                    // 3D draws the pack's buildings and heroes but the original ground, which reads as a broken pack.
                    let hd_ground_elsewhere = self.settings.runtime == Runtime::Toxoid && self.settings.render_mode == "3d"
                        && self.settings.use_hd && self.ready.as_ref().is_some_and(|r| r.hd.ready);
                    ui.vertical(|ui| {
                        ui.label(if can_play && hd_ground_elsewhere {"3D preview: HD ground tiles show in HD 2D"} else if can_play {"Ready to enter Tristram"} else if self.game_process.is_some() {"Game is running"} else if self.job.is_some() {"Finish or cancel setup before playing"} else {"Setup needs attention"});
                        if let Some(Err(error))=plan {ui.label(egui::RichText::new(error).small().color(MUTED));}
                    });
                });
            });
            egui::ScrollArea::vertical().auto_shrink([false,false]).show(ui,|ui| {
                match self.page { 0 => self.library(ui), 2 => self.sounds(ui), _ => self.options(ui) }
                if !self.logs.is_empty() {
                    ui.add_space(12.0);
                    egui::CollapsingHeader::new("Import activity").default_open(self.job.is_some()).show(ui,|ui| {
                        egui::ScrollArea::vertical().id_salt("import_logs").max_height(160.0).stick_to_bottom(true).show(ui,|ui| {
                            for line in &self.logs {ui.monospace(line);}
                        });
                    });
                }
                ui.add_space(10.0);ui.label(egui::RichText::new("Use files from your own Diablo and Diablo II: Resurrected installations.").small().color(MUTED));
            });
        });
        if self.settings.paths() != self.requested_paths {
            self.refresh();
        }
        self.persist();
    }

    fn on_exit(&mut self, _gl: Option<&eframe::glow::Context>) {
        if let Some(job) = &self.job {
            job.cancel();
        }
        // The game keeps running; Awaken's pilot does not outlive the launcher.
        self.pilot = None;
        self.persist();
    }
}

/// Opens a web page in the default browser (best effort).
fn open_in_browser(url: &str) {
    let program = if cfg!(target_os = "macos") {
        "open"
    } else if cfg!(windows) {
        "explorer"
    } else {
        "xdg-open"
    };
    let _ = std::process::Command::new(program).arg(url).spawn();
}

/// The window a build that requires Unrest shows when it was not started by Unrest.
struct StartFromUnrest;

impl eframe::App for StartFromUnrest {
    fn ui(&mut self, ui: &mut egui::Ui, _frame: &mut eframe::Frame) {
        egui::CentralPanel::default().show(ui, |ui| {
            ui.add_space(8.0);
            ui.label(
                egui::RichText::new("DAMNATIONX")
                    .size(26.0)
                    .strong()
                    .color(GOLD),
            );
            ui.add_space(14.0);
            ui.label(crate::unrest_launch::MESSAGE);
            ui.add_space(18.0);
            ui.horizontal(|ui| {
                let download =
                    egui::Button::new(egui::RichText::new("Download Unrest").strong().color(GOLD))
                        .min_size(egui::vec2(170.0, 40.0));
                if ui.add(download).clicked() {
                    open_in_browser(crate::unrest_launch::DOWNLOAD_URL);
                    ui.ctx().send_viewport_cmd(egui::ViewportCommand::Close);
                }
                if ui
                    .add(egui::Button::new("Quit").min_size(egui::vec2(90.0, 40.0)))
                    .clicked()
                {
                    ui.ctx().send_viewport_cmd(egui::ViewportCommand::Close);
                }
            });
        });
    }
}

fn start_from_unrest() -> eframe::Result {
    let options = eframe::NativeOptions {
        viewport: egui::ViewportBuilder::default()
            .with_inner_size([520.0, 210.0])
            .with_resizable(false),
        ..Default::default()
    };
    eframe::run_native(
        "DamnationX",
        options,
        Box::new(|cc| {
            style(&cc.egui_ctx);
            Ok(Box::new(StartFromUnrest))
        }),
    )
}

pub fn run() -> eframe::Result {
    let args = match cli(std::env::args_os().skip(1)) {
        Ok(args) => args,
        Err(e) => {
            eprintln!("{e}\nUse --help for launcher options.");
            std::process::exit(2);
        }
    };
    if args.help {
        println!("DamnationX Launcher\n\nlauncher [path/to/game] [--game PATH] [--settings FILE] [--page library|options|sounds] [--join GAME_ID] [--play] [--unrest-launch=FILE]\nlauncher --game PATH --import-d2r-sounds OWNED_D2R_FOLDER [--settings FILE]\n\nImports owned HD packs, D2R art and D2R sound packs before starting the game.\nThe sound import command opens no window and selects Remastered only after validation.\nWindows, macOS and Linux desktop; the browser frontend uses its File Manager.\n--join opens the launcher ready to join that public lobby game when you press Play.\n--play starts the game at once when setup is complete, with no launcher window; the window opens when setup needs attention or the game does not start or exits with an error.\n--unrest-launch is the start token from the Unrest launcher{}.\n\n{UNREST_CONTRACT}\n{UNREST_JOIN_CONTRACT}\n{UNREST_LAUNCH_CONTRACT}\n{UNREST_PLAY_CONTRACT}", if crate::unrest_launch::required() { ", which this build requires" } else { "" });
        return Ok(());
    }
    // Unrest's token is taken whenever it is given, so a valid one never lingers.
    let from_unrest = args
        .unrest_launch
        .as_deref()
        .is_some_and(|path| crate::unrest_launch::accept(path).is_ok());
    // The unattended sound import opens no window and starts no game.
    if crate::unrest_launch::required() && !from_unrest && args.import_d2r_sounds.is_none() {
        eprintln!(
            "{} {}",
            crate::unrest_launch::MESSAGE,
            crate::unrest_launch::DOWNLOAD_URL
        );
        return start_from_unrest();
    }
    let paths = match CachePaths::for_user() {
        Ok(paths) => paths,
        Err(e) => {
            eprintln!("{e}");
            std::process::exit(2);
        }
    };
    let voice_pilot = cfg!(target_os = "macos")
        && std::env::current_exe().ok().is_some_and(|exe| {
            exe.with_file_name("../Resources/VoicePilot").is_file()
        });
    let settings_path = args.settings.unwrap_or_else(|| {
        paths.config_dir.join(if voice_pilot {
            "settings-voice-pilot.json"
        } else {
            "settings.json"
        })
    });
    let old = std::env::current_exe()
        .ok()
        .map(|p| p.with_file_name("launcher-settings.txt"));
    let (mut settings, notice) = load_settings(&settings_path, old.as_deref());
    if voice_pilot && !settings_path.exists() {
        settings.companion_voice = true;
    }
    let selected_game = args.game.or_else(|| {
        let nearby = nearby_game();
        if voice_pilot {
            nearby
        } else {
            replacement_game(&settings.game, nearby)
        }
    });
    if let Some(game) = selected_game {
        let game = game_executable(&game);
        settings.runtime = runtime_for(&game);
        settings.game = game;
    }
    let own = std::env::current_exe()
        .ok()
        .and_then(|exe| exe.parent().map(Path::to_path_buf));
    if settings
        .importer
        .as_deref()
        .is_some_and(|saved| importer_from_other_release(saved, own.as_deref()))
    {
        settings.importer = None;
    }
    if let Some(source) = args.import_d2r_sounds {
        // The import writes the sound library and then selects Remastered, which a chosen folder would hide. Refuse
        // up front, as the Sounds page does, instead of leaving a selection the game cannot play.
        let result = match chosen_folder_import_refusal(&settings) {
            Some(error) => Err(error),
            None => sound_import_request(&settings, &paths, source)
                .and_then(import_sounds_without_window)
                .and_then(|()| write_sound_selection(&settings_path, &settings)),
        };
        match result {
            Ok(()) => {
                println!("D2R Remastered selected. Other settings and saves preserved.");
                return Ok(());
            }
            Err(error) => {
                eprintln!("{error}");
                std::process::exit(1);
            }
        }
    }
    let mut launcher = DesktopLauncher::new(settings, paths, settings_path, notice, args.trainer);
    launcher.page = args.page;
    if let Some(id) = args.join {
        launcher.notice = Some((false, "Press Play to join the lobby game.".into()));
        launcher.join = Some(id);
    }
    // The window opens only when direct play needs it, showing why.
    if args.play && launcher.direct_play() {
        return Ok(());
    }
    let options = eframe::NativeOptions {
        viewport: egui::ViewportBuilder::default()
            .with_inner_size([980.0, 870.0])
            .with_min_inner_size([760.0, 600.0]),
        ..Default::default()
    };
    eframe::run_native(
        "DamnationX Launcher",
        options,
        Box::new(move |cc| {
            style(&cc.egui_ctx);
            Ok(Box::new(launcher))
        }),
    )
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn microphone_choice_round_trips_and_old_settings_use_the_default() {
        let old: Settings = serde_json::from_str(r#"{"runtime":"Toxoid"}"#).unwrap();
        assert!(!old.companion_voice);
        assert!(!old.companions);
        assert_eq!(old.voice_microphone, None);

        let settings = Settings {
            companion_voice: true,
            voice_microphone: Some("Microphone (USB 音声)".into()),
            ..old
        };
        let round_trip: Settings =
            serde_json::from_str(&serde_json::to_string(&settings).unwrap()).unwrap();
        assert!(round_trip.companion_voice);
        assert_eq!(round_trip.voice_microphone, settings.voice_microphone);
    }

    #[test]
    fn companion_ai_defaults_to_awaken_and_awaken_needs_only_the_3d_game() {
        // Settings saved before the choice existed get the default too.
        let old: Settings = serde_json::from_str(r#"{"runtime":"Toxoid","companions":true}"#).unwrap();
        assert_eq!(old.companion_ai, CompanionAi::Awaken);
        assert_eq!(Settings::default().companion_ai, CompanionAi::Awaken);
        let built_in: Settings =
            serde_json::from_str(r#"{"runtime":"Toxoid","companion_ai":"built_in"}"#).unwrap();
        assert_eq!(built_in.companion_ai, CompanionAi::BuiltIn);
        assert_eq!(built_in.companion_ai_env(), None);

        let awaken = old;
        let round_trip: Settings =
            serde_json::from_str(&serde_json::to_string(&awaken).unwrap()).unwrap();
        assert_eq!(round_trip.companion_ai, CompanionAi::Awaken);
        assert_eq!(awaken.companion_ai_env(), Some("awaken"));
        let voice_only = Settings { companions: false, companion_voice: true, ..awaken.clone() };
        assert_eq!(voice_only.companion_ai_env(), Some("awaken"));
        // Without the Survivors toggle the campaign's hired companions still need the bridge.
        assert_eq!(Settings { companions: false, ..awaken.clone() }.companion_ai_env(), Some("awaken"));
        // The classic game: nothing opens the bridge.
        assert_eq!(Settings { runtime: Runtime::Classic, ..awaken }.companion_ai_env(), None);
    }

    #[test]
    fn the_awaken_pilot_starts_only_when_awaken_plays_the_companions() {
        let installed = Path::new("/Awaken/awaken-dx-hireling");
        let awaken = Settings {
            runtime: Runtime::Toxoid,
            companion_ai: CompanionAi::Awaken,
            ..Settings::default()
        };
        // The campaign hires its companions in game, so the Survivors toggle is not needed.
        assert!(!awaken.companions);
        assert_eq!(awaken.pilot(Some(installed)), Some(installed));
        assert_eq!(Settings { companions: true, ..awaken.clone() }.pilot(Some(installed)), Some(installed));
        // No installed pilot: nothing starts, and one started by hand can still attach.
        assert_eq!(awaken.pilot(None), None);
        for other in [
            Settings { companion_ai: CompanionAi::BuiltIn, ..awaken.clone() },
            Settings { runtime: Runtime::Classic, ..awaken.clone() },
        ] {
            assert_eq!(other.pilot(Some(installed)), None);
        }
    }

    fn ready(settings: &Settings, path: &Path) -> AssetReadiness {
        let status = AssetStatus {
            ready: true,
            path: Some(path.to_path_buf()),
            detail: "fixture".into(),
        };
        AssetReadiness {
            game: AssetStatus {
                ready: true,
                path: Some(settings.game.canonicalize().unwrap()),
                detail: "fixture executable".into(),
            },
            base: status.clone(),
            hd: status.clone(),
            d2r_mapping: status.clone(),
            d2r_environment: status.clone(),
            d2r_ui: status.clone(),
            d2r_portal: status.clone(),
            d2_sounds: status.clone(),
            d2r_sounds_classic: status.clone(),
            d2r_sounds_remastered: status,
        }
    }

    #[test]
    fn host_args_keep_native_flags_after_separator_and_default_rt_off() {
        let temp = tempfile::tempdir().unwrap();
        let game = temp.path().join("game executable");
        std::fs::write(&game, b"fixture").unwrap();
        let settings = Settings {
            game: game.clone(),
            data_dir: Some(temp.path().into()),
            hd_dir: Some(temp.path().into()),
            d2r_dir: Some(temp.path().into()),
            resolution: [2560, 1440],
            ..Default::default()
        };
        let plan = launch_plan(
            &settings,
            &Launcher::defaults(),
            &ready(&settings, temp.path()),
        )
        .unwrap();
        let args: Vec<_> = plan.args.iter().map(|s| s.to_str().unwrap()).collect();
        let split = args.iter().position(|s| *s == "--").unwrap();
        assert_eq!(&args[..4], ["--render-mode", "hd", "--hd", "on"]);
        assert!(args[..split]
            .windows(2)
            .any(|v| v == ["--window", "2560x1440"]));
        assert!(args[..split].windows(2).any(|v| v == ["--rt", "off"]));
        assert!(args[split + 1..].contains(&"--diablo"));
        assert!(!args[..split].contains(&"--set"));
        assert!(args[split + 1..].contains(&"Graphics.Width=1280"));
        assert!(!args[split + 1..].contains(&"Graphics.Width=2560"));
        assert_eq!(plan.game, game.canonicalize().unwrap());
    }

    /// A chosen sound folder reaches the game as `--sound-dir` after `--` only when it holds a pack this launch can
    /// play: a D2R pack while D2R sounds are on, or the Diablo II pack. Without one nothing is passed, and the sound
    /// library is checked as before.
    #[test]
    fn chosen_sound_folder_is_passed_in_place_only_when_it_holds_a_pack() {
        let temp = tempfile::tempdir().unwrap();
        let game = temp.path().join("game executable");
        std::fs::write(&game, b"fixture").unwrap();
        let folder = temp.path().join("my sounds");
        let base = Settings {
            game: game.clone(),
            data_dir: Some(temp.path().into()),
            ..Default::default()
        };
        let launch_args = |settings: &Settings, readiness: &AssetReadiness| -> Vec<String> {
            launch_plan(settings, &Launcher::defaults(), readiness)
                .unwrap()
                .args
                .iter()
                .map(|s| s.to_str().unwrap().to_owned())
                .collect()
        };

        // No chosen folder: the readiness checks read the sound library and nothing is passed.
        assert_eq!(base.paths().sound_mods, None);
        assert!(!launch_args(&base, &ready(&base, temp.path()))
            .iter()
            .any(|a| a == "--sound-dir"));

        // A chosen folder with a ready pack is checked in place and passed after the game separator.
        let chosen = Settings {
            sound_dir: Some(folder.clone()),
            ..base.clone()
        };
        assert_eq!(chosen.paths().sound_mods, Some(folder.clone()));
        let args = launch_args(&chosen, &ready(&chosen, temp.path()));
        let split = args.iter().position(|a| a == "--").unwrap();
        let at = args.iter().position(|a| a == "--sound-dir").unwrap();
        assert!(at > split);
        assert_eq!(args[at + 1], folder.to_str().unwrap());

        // D2R master switch off and only D2R packs in the folder: nothing is passed.
        let off = Settings {
            use_d2r: false,
            ..chosen.clone()
        };
        let mut d2r_only = ready(&off, temp.path());
        d2r_only.d2_sounds.ready = false;
        assert!(!launch_args(&off, &d2r_only)
            .iter()
            .any(|a| a == "--sound-dir"));
        // No ready pack in the folder: nothing is passed.
        let mut unready = ready(&chosen, temp.path());
        unready.d2_sounds.ready = false;
        unready.d2r_sounds_classic.ready = false;
        unready.d2r_sounds_remastered.ready = false;
        assert!(!launch_args(&chosen, &unready)
            .iter()
            .any(|a| a == "--sound-dir"));
    }

    /// An empty chosen folder in a settings file is no folder: it is dropped on load, so the
    /// readiness checks never read a relative path (the working directory) for it.
    #[test]
    fn empty_chosen_sound_folder_is_dropped_on_load() {
        let settings = Settings {
            sound_dir: Some(PathBuf::new()),
            ..Default::default()
        }
        .sanitized();
        assert_eq!(settings.sound_dir, None);
        assert_eq!(settings.paths().sound_mods, None);
    }

    /// The headless import is refused while a sound folder is chosen, and runs as before without one.
    #[test]
    fn headless_import_is_refused_only_while_a_sound_folder_is_chosen() {
        assert_eq!(chosen_folder_import_refusal(&Settings::default()), None);
        let chosen = Settings {
            sound_dir: Some(PathBuf::from("my sounds")),
            ..Default::default()
        };
        let error =
            chosen_folder_import_refusal(&chosen).expect("a chosen folder refuses the import");
        assert!(error.contains("Use sound library"), "{error}");
    }

    /// A missing D2R pack points at the chosen folder while one is set (imports are off then), and at the import
    /// as before when the sound library is used.
    #[test]
    fn missing_d2r_pack_names_the_chosen_folder_when_one_is_set() {
        let temp = tempfile::tempdir().unwrap();
        let game = temp.path().join("game executable");
        std::fs::write(&game, b"fixture").unwrap();
        let mut settings = Settings {
            game: game.clone(),
            data_dir: Some(temp.path().into()),
            sound_pack: SoundPack::D2rClassic,
            sound_dir: Some(temp.path().join("my sounds")),
            ..Default::default()
        };
        let mut status = ready(&settings, temp.path());
        status.d2r_sounds_classic.ready = false;
        let error = launch_plan(&settings, &Launcher::defaults(), &status).unwrap_err();
        assert!(
            error.contains("Choose a folder with the imported D2R sound pack"),
            "{error}"
        );
        settings.sound_dir = None;
        let error = launch_plan(&settings, &Launcher::defaults(), &status).unwrap_err();
        assert!(error.contains("Import the selected sound pack"), "{error}");
    }

    /// The first launch of a build with a newer FORCED_REIMPORT clears and rebuilds
    /// an existing import once, and does nothing for players without one.
    #[test]
    fn forced_reimport_runs_once_for_existing_imports() {
        let temp = tempfile::tempdir().unwrap();
        let root = temp.path();
        let paths = CachePaths {
            config_dir: root.join("config"),
            hd_dir: root.join("hd"),
            d2r_cache: root.join("d2r-models"),
            sound_mods: root.join("mods"),
        };
        let install = root.join("D2R");
        std::fs::create_dir_all(install.join("Data")).unwrap();
        std::fs::write(install.join(".build.info"), "Version!STRING:0\n3.3\n").unwrap();
        let importer = root.join("d2r-import");
        std::fs::create_dir_all(&importer).unwrap();
        std::fs::write(importer.join("mapping.toml"), "").unwrap();
        std::fs::write(importer.join("env_mapping.toml"), "").unwrap();
        let settings = Settings {
            d2r_install: Some(install.clone()),
            importer: Some(importer),
            use_environment: false,
            ..Default::default()
        };
        let launcher = |settings: &Settings| {
            DesktopLauncher::new(
                settings.clone(),
                paths.clone(),
                root.join("settings.json"),
                None,
                None,
            )
        };

        // Nothing imported yet: the first import is already current.
        let fresh = launcher(&settings);
        assert_eq!(fresh.settings.reimport_generation, FORCED_REIMPORT);
        assert!(fresh.queued_jobs.is_empty());

        // An older import is cleared, then converted again from the same install.
        std::fs::create_dir_all(paths.d2r_cache.join("glb")).unwrap();
        let old = launcher(&settings);
        assert_eq!(old.settings.reimport_generation, FORCED_REIMPORT);
        assert!(matches!(
            old.queued_jobs.front(),
            Some(JobRequest::ClearD2r { .. })
        ));
        assert!(matches!(
            old.queued_jobs.get(1),
            Some(JobRequest::ImportD2r(request)) if request.game_dir == install
        ));
        assert_eq!(
            old.forced_restore,
            Some((true, true, false, SoundPack::Original))
        );

        // Once refreshed, later launches leave it alone.
        let current = launcher(&Settings {
            reimport_generation: FORCED_REIMPORT,
            ..settings.clone()
        });
        assert!(current.queued_jobs.is_empty() && current.forced_restore.is_none());

        // A chosen sound folder does not hold the update back. The clear and the sound imports only ever use the sound
        // library, so the chosen folder is never cleared or written to by the update.
        std::fs::create_dir_all(paths.sound_mods.join("d2r-sounds-classic")).unwrap();
        let chosen = launcher(&Settings {
            sound_dir: Some(root.join("my sounds")),
            ..settings.clone()
        });
        assert_eq!(chosen.settings.reimport_generation, FORCED_REIMPORT);
        assert!(matches!(
            chosen.queued_jobs.front(),
            Some(JobRequest::ClearD2r { sound_mods, .. }) if *sound_mods == paths.sound_mods
        ));

        // Without the install the import is kept and the update waits.
        let missing = launcher(&Settings {
            d2r_install: None,
            ..settings
        });
        assert_eq!(missing.settings.reimport_generation, 0);
        assert!(missing.queued_jobs.is_empty());
    }
    #[test]
    fn d2r_switch_flips_art_interface_and_sounds_without_import() {
        let temp = tempfile::tempdir().unwrap();
        let game = temp.path().join("host");
        std::fs::write(&game, b"fixture").unwrap();
        let mut settings = Settings {
            game,
            data_dir: Some(temp.path().into()),
            d2r_dir: Some(temp.path().into()),
            sound_pack: SoundPack::D2rRemastered,
            ..Default::default()
        };
        let mut status = ready(&settings, temp.path());
        let args = |settings: &Settings, status: &AssetReadiness| -> Vec<String> {
            launch_plan(settings, &Launcher::defaults(), status)
                .unwrap()
                .args
                .iter()
                .map(|s| s.to_string_lossy().into_owned())
                .collect()
        };
        let has = |args: &[String], pair: [&str; 2]| args.windows(2).any(|w| w == pair);
        let on = args(&settings, &status);
        assert!(has(&on, ["--d2r-models", "on"]) && has(&on, ["--d2r-env", "on"]));
        assert!(on.iter().any(|a| a == "--d2r-dir"));
        assert!(on.iter().any(|a| a == "Mods.d2r-sounds-advanced=1"));
        // A models folder without a valid import (such as the D2R install folder)
        // is not passed on when characters and world assets are switched off.
        let (mapping, environment) = (status.d2r_mapping.ready, status.d2r_environment.ready);
        status.d2r_mapping.ready = false;
        status.d2r_environment.ready = false;
        settings.use_models = false;
        settings.use_environment = false;
        assert!(!args(&settings, &status).iter().any(|a| a == "--d2r-dir"));
        settings.use_models = true;
        settings.use_environment = true;
        status.d2r_mapping.ready = mapping;
        status.d2r_environment.ready = environment;
        settings.use_d2r = false;
        let off = args(&settings, &status);
        assert!(has(&off, ["--d2r-models", "off"]) && has(&off, ["--d2r-env", "off"]));
        assert!(has(&off, ["--ui-theme", "classic"]) && has(&off, ["--d2r", "off"]));
        assert!(!off.iter().any(|a| a == "--d2r-dir"));
        for value in [
            "Audio.Sound Pack=0",
            "Mods.d2r-sounds-classic=0",
            "Mods.d2r-sounds-advanced=0",
        ] {
            assert!(off.iter().any(|a| a == value), "{value}");
        }
        // Remembered sub-choices survive the switch.
        assert_eq!(settings.sound_pack, SoundPack::D2rRemastered);
        assert!(settings.use_models && settings.use_environment);
        // Switched off, missing or cleared imports never block Play.
        status.d2r_mapping.ready = false;
        status.d2r_environment.ready = false;
        status.d2r_sounds_remastered.ready = false;
        assert!(launch_plan(&settings, &Launcher::defaults(), &status).is_ok());
        settings.use_d2r = true;
        assert!(launch_plan(&settings, &Launcher::defaults(), &status).is_err());
        // Older settings files without the switch keep D2R on.
        let old: Settings = serde_json::from_str(r#"{"use_models": false}"#).unwrap();
        assert!(old.use_d2r && !old.use_models);
    }

    #[test]
    fn classic_arguments_do_not_receive_toxoid_options() {
        let temp = tempfile::tempdir().unwrap();
        let game = temp.path().join("devilutionx");
        std::fs::write(&game, b"fixture").unwrap();
        let settings = Settings {
            game,
            runtime: Runtime::Classic,
            resolution: [1920, 1080],
            ..Default::default()
        };
        let plan = launch_plan(
            &settings,
            &Launcher::defaults(),
            &ready(&settings, temp.path()),
        )
        .unwrap();
        assert!(!plan
            .args
            .iter()
            .any(|s| s == "--" || s == "--rt" || s == "--d2r-models"));
        assert!(plan.args.iter().any(|s| s == "Graphics.Width=1920"));
        assert!(plan.args.iter().any(|s| s == "Graphics.Height=1080"));
        assert!(!plan.args.iter().any(|s| s == "Graphics.Width=640"));
    }

    #[test]
    fn a_new_release_folder_starts_its_own_game() {
        let temp = tempfile::tempdir().unwrap();
        let release = |name: &str| {
            let dir = temp.path().join(name);
            std::fs::create_dir(&dir).unwrap();
            std::fs::write(dir.join("PACKAGE.json"), b"{}").unwrap();
            std::fs::write(dir.join("damnationx_host"), b"fixture").unwrap();
            dir.join("damnationx_host")
        };
        let (old, own) = (release("beta11"), release("beta12"));
        let custom = temp.path().join("custom_host");
        std::fs::write(&custom, b"fixture").unwrap();
        // Nothing saved, a missing game, or another release: use the launcher's own game.
        assert_eq!(
            replacement_game(Path::new(""), Some(own.clone())),
            Some(own.clone())
        );
        assert_eq!(
            replacement_game(&temp.path().join("gone"), Some(own.clone())),
            Some(own.clone())
        );
        assert_eq!(replacement_game(&old, Some(own.clone())), Some(own.clone()));
        // Its own game, or one the player picked outside a release, stays.
        assert_eq!(replacement_game(&own, Some(own.clone())), None);
        assert_eq!(replacement_game(&custom, Some(own.clone())), None);
        assert_eq!(replacement_game(&old, None), None);
    }

    #[test]
    fn a_new_release_folder_drops_an_older_releases_importer() {
        let temp = tempfile::tempdir().unwrap();
        let release = |name: &str| {
            let dir = temp.path().join(name);
            std::fs::create_dir_all(dir.join("resources/d2r-import")).unwrap();
            std::fs::write(dir.join("PACKAGE.json"), b"{}").unwrap();
            dir
        };
        let (old, own) = (release("beta12"), release("beta13"));
        let custom = temp.path().join("tools/d2r-import");
        std::fs::create_dir_all(&custom).unwrap();
        for saved in [
            old.join("resources/d2r-import"),
            old.join("resources"),
            old.clone(),
        ] {
            assert!(importer_from_other_release(&saved, Some(&own)), "{saved:?}");
        }
        assert!(!importer_from_other_release(
            &own.join("resources/d2r-import"),
            Some(&own)
        ));
        assert!(!importer_from_other_release(&custom, Some(&own)));
        assert!(!importer_from_other_release(
            &temp.path().join("gone"),
            Some(&own)
        ));
        // A launcher outside a release package (a source build) keeps every choice.
        assert!(!importer_from_other_release(&old, Some(temp.path())));
        assert!(!importer_from_other_release(&old, None));
    }

    #[test]
    fn relative_game_paths_resolve_before_changing_child_directory() {
        let temp = tempfile::tempdir_in(".").unwrap();
        let game = PathBuf::from(".")
            .join(temp.path().file_name().unwrap())
            .join("game");
        std::fs::write(&game, b"fixture").unwrap();
        assert!(!game.is_absolute());
        let settings = Settings {
            game: game.clone(),
            ..Default::default()
        };
        let plan = launch_plan(
            &settings,
            &Launcher::defaults(),
            &ready(&settings, temp.path()),
        )
        .unwrap();
        assert_eq!(plan.game, game.canonicalize().unwrap());
        assert!(plan.game.is_absolute());
    }

    #[test]
    fn legacy_settings_migrate_display_size_and_auto_choice() {
        let temp = tempfile::tempdir().unwrap();
        let old = temp.path().join("launcher-settings.txt");
        std::fs::write(
            &old,
            "Graphics.Width=2560\nGraphics.Height=1440\nAutoResolution=0\nHdDir=old art",
        )
        .unwrap();
        let (settings, error) = load_settings(&temp.path().join("new.json"), Some(&old));
        assert!(error.is_none());
        assert_eq!(settings.resolution, [2560, 1440]);
        assert!(!settings.auto_resolution);
        assert_eq!(settings.hd_dir, Some(PathBuf::from("old art")));
    }

    #[test]
    fn invalid_selected_assets_block_launch_but_unselected_optional_assets_do_not() {
        let temp = tempfile::tempdir().unwrap();
        let game = temp.path().join("host");
        std::fs::write(&game, b"fixture").unwrap();
        let mut settings = Settings {
            game,
            hd_dir: Some(temp.path().into()),
            ..Default::default()
        };
        let mut status = ready(&settings, temp.path());
        status.hd.ready = false;
        assert!(launch_plan(&settings, &Launcher::defaults(), &status).is_err());
        settings.use_hd = false;
        assert!(launch_plan(&settings, &Launcher::defaults(), &status).is_ok());
        status.base.ready = false;
        assert!(launch_plan(&settings, &Launcher::defaults(), &status).is_err());
    }

    #[test]
    fn settings_round_trip_paths_and_corrupt_file_is_not_silently_accepted() {
        assert_eq!(
            serde_json::from_str::<Runtime>("\"Bevy\"").unwrap(),
            Runtime::Toxoid
        );
        assert_eq!(
            serde_json::to_string(&Runtime::Toxoid).unwrap(),
            "\"Toxoid\""
        );
        let temp = tempfile::tempdir().unwrap();
        let path = temp.path().join("settings.json");
        let settings = Settings {
            data_dir: Some(PathBuf::from("a path/ユニコード\nname")),
            ..Default::default()
        };
        write_settings(&path, &serde_json::to_string(&settings).unwrap()).unwrap();
        let (back, error) = load_settings(&path, None);
        assert!(error.is_none());
        assert_eq!(back.data_dir, settings.data_dir);
        std::fs::write(&path, b"{broken").unwrap();
        let (_, error) = load_settings(&path, None);
        assert!(error.is_some());
    }

    /// The chosen sound folder is saved with the other launcher choices and comes back on the next launch. A settings
    /// file written before the option existed still loads, with no folder chosen.
    #[test]
    fn chosen_sound_folder_is_saved_with_the_launcher_choices() {
        let temp = tempfile::tempdir().unwrap();
        let path = temp.path().join("settings.json");
        let folder = temp.path().join("my sounds");
        let settings = Settings {
            sound_dir: Some(folder.clone()),
            sound_pack: SoundPack::D2,
            ..Default::default()
        };
        write_settings(&path, &serde_json::to_string_pretty(&settings).unwrap()).unwrap();
        let (back, error) = load_settings(&path, None);
        assert!(error.is_none());
        assert_eq!(back.sound_dir, Some(folder));
        assert_eq!(back.sound_pack, SoundPack::D2);
        assert_eq!(back.paths().sound_mods, back.sound_dir);

        write_settings(&path, r#"{"use_models": false}"#).unwrap();
        let (older, error) = load_settings(&path, None);
        assert!(error.is_none());
        assert_eq!(older.sound_dir, None);
    }

    #[test]
    fn the_old_3d_default_moves_to_hd_2d_once() {
        let temp = tempfile::tempdir().unwrap();
        let path = temp.path().join("settings.json");
        let load = |text: &str| {
            std::fs::write(&path, text).unwrap();
            load_settings(&path, None).0.render_mode
        };
        assert_eq!(load(r#"{"version":2,"render_mode":"3d"}"#), "hd");
        assert_eq!(load(r#"{"version":2,"render_mode":"classic"}"#), "classic");
        // Chosen after the change: kept.
        assert_eq!(load(r#"{"version":3,"render_mode":"3d"}"#), "3d");
        assert_eq!(Settings::default().render_mode, "hd");
    }

    #[test]
    fn join_takes_only_a_lobby_game_id() {
        let id = "0123456789abcdef".repeat(4);
        assert_eq!(
            cli(["--join", id.as_str()].map(OsString::from))
                .unwrap()
                .join,
            Some(id.clone())
        );
        for bad in [
            id.to_uppercase(),
            id[1..].to_owned(),
            format!("{id}0"),
            format!("damnationx://join/{id}"),
            "--game".to_owned(),
        ] {
            assert!(
                cli(["--join", bad.as_str()].map(OsString::from)).is_err(),
                "{bad}"
            );
        }
        assert!(cli([OsString::from("--join")]).is_err());
    }

    #[test]
    fn a_join_is_never_combined_with_resuming_a_save() {
        let id = "0123456789abcdef".repeat(4);
        let link = format!("damnationx://join/{id}");
        assert_eq!(session_args(Some(&id), false), vec![link.clone()]);
        assert_eq!(session_args(Some(&id), true), vec![link]);
        assert_eq!(
            session_args(None, true),
            vec!["--host-resume-last".to_owned()]
        );
        assert!(session_args(None, false).is_empty());
    }

    #[test]
    fn cli_takes_the_unrest_token_beside_other_options() {
        let id = "0123456789abcdef".repeat(4);
        // Unrest's order: the token last, after `--join ID` when joining.
        let token = "C:\\Users\\A B\\AppData\\Roaming\\Unrest\\products-v1\\damnationx\\.launch-tokens\\t.json";
        let args =
            cli(["--join", id.as_str(), &format!("--unrest-launch={token}")].map(OsString::from))
                .unwrap();
        assert_eq!(args.unrest_launch, Some(PathBuf::from(token)));
        assert_eq!(args.join, Some(id));
        assert_eq!(args.game, None);
        let args = cli([OsString::from("--unrest-launch=/tmp/t.json")]).unwrap();
        assert_eq!(args.unrest_launch, Some(PathBuf::from("/tmp/t.json")));
        // Only the `=` form: a separate value would be taken for the game.
        assert!(cli(["--unrest-launch", "/tmp/t.json"].map(OsString::from)).is_err());
        // Unrest's direct play: `--play` before the token, after `--join ID` when joining.
        let id = "0123456789abcdef".repeat(4);
        let args = cli(["--join", id.as_str(), "--play", "--unrest-launch=/tmp/t.json"].map(OsString::from))
            .unwrap();
        assert!(args.play && args.join.is_some() && args.unrest_launch.is_some());
        assert!(!cli(["--join", id.as_str()].map(OsString::from)).unwrap().play);
    }

    /// `--play` starts the game with no window once setup is settled, and asks for the
    /// window when setup needs attention or the game exits with an error.
    #[cfg(unix)]
    #[test]
    fn direct_play_starts_the_game_and_opens_the_window_only_when_needed() {
        use std::os::unix::fs::PermissionsExt;
        let temp = tempfile::tempdir().unwrap();
        let root = temp.path();
        let paths = CachePaths {
            config_dir: root.join("config"),
            hd_dir: root.join("hd"),
            d2r_cache: root.join("d2r-models"),
            sound_mods: root.join("mods"),
        };
        let game = |code: i32| {
            let path = root.join(format!("game-{code}"));
            std::fs::write(&path, format!("#!/bin/sh\nexit {code}\n")).unwrap();
            std::fs::set_permissions(&path, std::fs::Permissions::from_mode(0o755)).unwrap();
            path
        };
        let settings = |game: PathBuf| Settings { game, data_dir: Some(root.into()), ..Default::default() };
        // A launcher whose own asset check has finished, then given `status` in its place.
        let settled = |settings: &Settings, status: AssetReadiness| {
            let mut launcher =
                DesktopLauncher::new(settings.clone(), paths.clone(), root.join("settings.json"), None, None);
            let deadline = Instant::now() + Duration::from_secs(30);
            while !(launcher.discovered
                && launcher.job.is_none()
                && launcher.queued_jobs.is_empty()
                && !launcher.refresh_pending)
            {
                assert!(Instant::now() < deadline, "the asset check did not finish");
                std::thread::sleep(Duration::from_millis(20));
                launcher.poll();
            }
            launcher.ready = Some(status);
            launcher
        };

        let clean = settings(game(0));
        let mut launcher = settled(&clean, ready(&clean, root));
        assert!(launcher.direct_play());
        assert_eq!(launcher.notice, Some((false, "Game closed.".into())));

        let failing = settings(game(3));
        let mut launcher = settled(&failing, ready(&failing, root));
        assert!(!launcher.direct_play());
        assert!(matches!(&launcher.notice, Some((true, text)) if text.starts_with("The game exited with")));

        // Setup that needs attention starts no game.
        let mut launcher = settled(&clean, AssetReadiness::default());
        assert!(!launcher.direct_play());
        assert!(launcher.game_process.is_none());
    }

    #[test]
    fn cli_preserves_argument_paths_and_rejects_missing_values() {
        let args =
            cli(["--game", "C:\\My games\\host.exe", "--settings", "a b.json"].map(OsString::from))
                .unwrap();
        assert_eq!(args.game, Some(PathBuf::from("C:\\My games\\host.exe")));
        assert_eq!(args.settings, Some(PathBuf::from("a b.json")));
        assert!(cli([OsString::from("--game")]).is_err());
        assert!(cli([OsString::from("--unknown")]).is_err());
        assert_eq!(
            cli(["--page", "options"].map(OsString::from)).unwrap().page,
            1
        );
        assert_eq!(
            cli(["--page", "library"].map(OsString::from)).unwrap().page,
            0
        );
        assert!(cli([OsString::from("--page")]).is_err());
        assert!(cli(["--page", "missing"].map(OsString::from)).is_err());
        assert_eq!(
            cli(["--page", "sounds"].map(OsString::from)).unwrap().page,
            2
        );
        assert_eq!(
            cli(["--import-d2r-sounds", "/owned game with spaces"].map(OsString::from))
                .unwrap()
                .import_d2r_sounds,
            Some(PathBuf::from("/owned game with spaces"))
        );
        assert!(cli([OsString::from("--import-d2r-sounds")]).is_err());
    }

    #[test]
    fn sound_selection_is_explicit_and_unavailable_packs_do_not_launch() {
        let temp = tempfile::tempdir().unwrap();
        let game = temp.path().join("host");
        std::fs::write(&game, b"fixture executable").unwrap();
        let mut settings = Settings {
            game,
            ..Default::default()
        };
        let mut status = ready(&settings, temp.path());
        for runtime in [Runtime::Toxoid, Runtime::Classic] {
            settings.runtime = runtime;
            for pack in [
                SoundPack::Original,
                SoundPack::D2,
                SoundPack::D2rClassic,
                SoundPack::D2rRemastered,
            ] {
                settings.sound_pack = pack;
                let plan = launch_plan(&settings, &Launcher::defaults(), &status).unwrap();
                let args: Vec<_> = plan.args.iter().map(|s| s.to_str().unwrap()).collect();
                assert!(
                    args.contains(&format!("Audio.Sound Pack={}", pack.native_value()).as_str())
                );
                assert!(args.contains(
                    &format!(
                        "Mods.d2r-sounds-classic={}",
                        u8::from(pack == SoundPack::D2rClassic)
                    )
                    .as_str()
                ));
                assert!(args.contains(
                    &format!(
                        "Mods.d2r-sounds-advanced={}",
                        u8::from(pack == SoundPack::D2rRemastered)
                    )
                    .as_str()
                ));
                assert!(args.contains(
                    &format!("Mods.d2sounds={}", u8::from(pack == SoundPack::D2)).as_str()
                ));
                assert!(
                    !args.contains(&"--save-dir"),
                    "audio selection must preserve the save location"
                );
            }
        }
        status.d2r_sounds_remastered.ready = false;
        assert!(launch_plan(&settings, &Launcher::defaults(), &status)
            .unwrap_err()
            .contains("Import the selected"));
        settings.sound_pack = SoundPack::Original;
        assert!(launch_plan(&settings, &Launcher::defaults(), &status).is_ok());
    }

    /// The Diablo II pack is chosen like the D2R packs and is read from a chosen folder in place. The D2R master
    /// switch does not turn it off, while it still turns the D2R packs off: with it off they play original audio.
    #[test]
    fn diablo_two_pack_plays_from_a_chosen_folder_with_the_d2r_switch_off() {
        let temp = tempfile::tempdir().unwrap();
        let game = temp.path().join("game executable");
        std::fs::write(&game, b"fixture").unwrap();
        let folder = temp.path().join("my sounds");
        let mut settings = Settings {
            game: game.clone(),
            data_dir: Some(temp.path().into()),
            sound_dir: Some(folder.clone()),
            sound_pack: SoundPack::D2,
            use_d2r: false,
            ..Default::default()
        };
        // The folder holds only the Diablo II pack.
        let mut status = ready(&settings, temp.path());
        status.d2r_sounds_classic.ready = false;
        status.d2r_sounds_remastered.ready = false;
        let plan = launch_plan(&settings, &Launcher::defaults(), &status).unwrap();
        let args: Vec<_> = plan.args.iter().map(|s| s.to_str().unwrap()).collect();
        let split = args.iter().position(|a| *a == "--").unwrap();
        let at = args.iter().position(|a| *a == "--sound-dir").unwrap();
        assert!(at > split);
        assert_eq!(args[at + 1], folder.to_str().unwrap());
        assert!(args.contains(&"Audio.Sound Pack=1"));
        assert!(args.contains(&"Mods.d2sounds=1"));
        assert!(args.contains(&"Mods.d2r-sounds-classic=0"));
        assert!(args.contains(&"Mods.d2r-sounds-advanced=0"));

        // The pack is missing from the folder: the launch asks for a folder instead of starting without it.
        status.d2_sounds.ready = false;
        assert!(launch_plan(&settings, &Launcher::defaults(), &status)
            .unwrap_err()
            .contains("imported Diablo II sounds"));

        // A D2R pack selected with the switch off plays original audio.
        status.d2_sounds.ready = true;
        settings.sound_pack = SoundPack::D2rClassic;
        let plan = launch_plan(&settings, &Launcher::defaults(), &status).unwrap();
        let args: Vec<_> = plan.args.iter().map(|s| s.to_str().unwrap()).collect();
        assert!(args.contains(&"Audio.Sound Pack=0"));
        assert!(args.contains(&"Mods.d2sounds=0"));
        assert!(args.contains(&"Mods.d2r-sounds-classic=0"));
    }

    /// HD art and D2R models, world and interface still reach the host as the player chose them. The chosen sound
    /// folder is passed after the separator only, and never changes these host flags.
    #[test]
    fn hd_and_d2r_selections_still_reach_the_host() {
        let temp = tempfile::tempdir().unwrap();
        let game = temp.path().join("game executable");
        std::fs::write(&game, b"fixture").unwrap();
        let root = temp.path().to_str().unwrap().to_owned();
        let settings = Settings {
            game: game.clone(),
            data_dir: Some(temp.path().into()),
            hd_dir: Some(temp.path().into()),
            d2r_dir: Some(temp.path().into()),
            sound_dir: Some(temp.path().join("my sounds")),
            ..Default::default()
        };
        let host_flags = |settings: &Settings| -> Vec<String> {
            let plan = launch_plan(
                settings,
                &Launcher::defaults(),
                &ready(settings, temp.path()),
            )
            .unwrap();
            let args: Vec<String> = plan
                .args
                .iter()
                .map(|s| s.to_str().unwrap().to_owned())
                .collect();
            let split = args.iter().position(|a| a == "--").unwrap();
            args[..split].to_vec()
        };
        let has = |flags: &[String], flag: &str, value: &str| {
            flags.windows(2).any(|w| w[0] == flag && w[1] == value)
        };

        let flags = host_flags(&settings);
        assert!(has(&flags, "--hd", "on"));
        assert!(has(&flags, "--hd-dir", &root));
        assert!(has(&flags, "--d2r-models", "on"));
        assert!(has(&flags, "--d2r-env", "on"));
        assert!(has(&flags, "--d2r-dir", &root));
        assert!(!flags.iter().any(|a| a == "--sound-dir"));

        let without_models = host_flags(&Settings {
            use_models: false,
            ..settings.clone()
        });
        assert!(has(&without_models, "--d2r-models", "off"));
        assert!(has(&without_models, "--d2r-env", "on"));

        let without_hd = host_flags(&Settings {
            use_hd: false,
            ..settings.clone()
        });
        assert!(has(&without_hd, "--hd", "off"));
        assert!(!without_hd.iter().any(|a| a == "--hd-dir"));
    }

    #[test]
    fn successful_sound_import_changes_only_the_authorized_json_value() {
        let temp = tempfile::tempdir().unwrap();
        let path = temp.path().join("settings with spaces.json");
        let before = serde_json::json!({
            "runtime": "Bevy", "game": "", "resolution": [1920, 1080],
            "legacy_options": "existing\nsettings", "sound_pack": "original",
            "future_setting": { "keep": true }, "d2r_install": null,
        });
        std::fs::write(&path, serde_json::to_vec(&before).unwrap()).unwrap();
        write_sound_selection(&path, &Settings::default()).unwrap();
        let mut after: serde_json::Value =
            serde_json::from_slice(&std::fs::read(&path).unwrap()).unwrap();
        assert_eq!(after["sound_pack"], "d2r_remastered");
        after["sound_pack"] = "original".into();
        assert_eq!(after, before);
        let settings: Settings = serde_json::from_slice(&std::fs::read(&path).unwrap()).unwrap();
        assert_eq!(settings.sound_pack, SoundPack::D2rRemastered);
        let migrated: Settings = serde_json::from_str("{\"runtime\":\"Bevy\"}").unwrap();
        assert_eq!(migrated.sound_pack, SoundPack::Original);
        std::fs::write(&path, br#"{"use_d2r": false}"#).unwrap();
        write_sound_selection(&path, &Settings::default()).unwrap();
        let switched: Settings = serde_json::from_slice(&std::fs::read(&path).unwrap()).unwrap();
        assert!(switched.use_d2r);
        std::fs::write(&path, b"{malformed").unwrap();
        assert!(write_sound_selection(&path, &Settings::default()).is_err());
        assert_eq!(std::fs::read(&path).unwrap(), b"{malformed");
    }

    #[test]
    fn portal_preference_keeps_both_native_switches_in_sync() {
        let state = Launcher::from_text("Mods.permanent_cathedral_portal=0");
        assert!(state.args().contains(&"Game.Cathedral Portal=0".into()));
        assert!(state
            .args()
            .contains(&"Mods.permanent_cathedral_portal=0".into()));
        assert!(Launcher::defaults()
            .args()
            .contains(&"Graphics.Ray Traced Lighting=0".into()));
    }
}
