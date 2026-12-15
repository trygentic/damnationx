//! Crash and error reports to Sentry (trygentic/damnationx), from release builds only: the release scripts compile
//! in DAMNATIONX_SENTRY_DSN and DAMNATIONX_SENTRY_RELEASE (tools/release-tools). Other builds have no DSN and never
//! send. The launcher and the game host share this file; on macOS and Windows the host adds minidumps of native
//! crashes.
//!
//! A report holds the panic or crash with its stack, the release, the OS, CPU architecture and device model, and from
//! the game the GPU, its driver and graphics API (host/damnationx_host/src/gpu.rs). It holds no user, IP address,
//! host name, session or performance trace, and the home folder reads as `~` in all of
//! the event's text (a minidump's own bytes are not rewritten). As with usage statistics (Source/usage_terms.hpp), only a start from the Unrest launcher after its
//! terms were accepted reports, and DAMNATIONX_CRASH_REPORTS=0 turns reports off.

/// Starts reporting, or returns None when this build or this start does not report. `add` adds one program's own
/// options. Keep the guard until `main` returns: dropping it sends what is queued.
pub fn init(add: impl FnOnce(sentry::ClientOptions) -> sentry::ClientOptions) -> Option<sentry::ClientInitGuard> {
    let dsn = option_env!("DAMNATIONX_SENTRY_DSN")?.parse().ok()?;
    if std::env::var_os("DAMNATIONX_CRASH_REPORTS").is_some_and(|value| value == "0") || !unrest_terms_accepted() {
        return None;
    }
    Some(sentry::init(add(options(dsn))))
}

/// What Unrest passes to a game it starts after the player accepted its terms, checked as usage_terms.hpp does.
fn unrest_terms_accepted() -> bool {
    let var = |name| std::env::var(name).unwrap_or_default();
    let (terms, id) = (var("UNREST_TERMS_ACCEPTED"), var("UNREST_USAGE_INSTALL_ID"));
    (1..=9).contains(&terms.len())
        && !terms.starts_with('0')
        && terms.bytes().all(|b| b.is_ascii_digit())
        && id.len() == 32
        && id.bytes().all(|b| matches!(b, b'0'..=b'9' | b'a'..=b'f'))
}

fn options(dsn: sentry::types::Dsn) -> sentry::ClientOptions {
    let release = option_env!("DAMNATIONX_SENTRY_RELEASE").filter(|release| !release.is_empty());
    let home = std::env::home_dir()
        .and_then(|home| home.to_str().filter(|home| home.len() > 1).map(|home| Home::new(home, cfg!(windows))));
    // Bug reports only (DamnationX data policy): no personal data, sessions or performance traces. No log or tracing
    // integration is enabled, so breadcrumbs carry nothing the game logs.
    let mut options = sentry::ClientOptions::new()
        .release(release.unwrap_or(concat!("damnationx@", env!("CARGO_PKG_VERSION"))))
        .send_default_pii(false)
        .traces_sample_rate(0.0)
        .before_send(move |event| scrub(event, home.as_ref()));
    options.dsn = Some(dsn);
    options.auto_session_tracking = false;
    options
}

/// The home folder as text can hold it: as it is, with `\` escaped (a path printed with `{:?}`) and with `/` for
/// `\`. Windows paths match whatever their ASCII case.
struct Home {
    forms: Vec<String>,
    ignore_case: bool,
}

impl Home {
    fn new(home: &str, ignore_case: bool) -> Self {
        let mut forms = vec![home.replace('\\', r"\\"), home.to_owned(), home.replace('\\', "/")];
        forms.dedup();
        Self { forms, ignore_case }
    }
}

/// `event` without the host name the contexts integration adds, and with the home folder replaced by `~` in all of
/// its text: messages, exceptions, breadcrumbs, stack frames, debug images. An event that cannot be rewritten is not
/// sent.
fn scrub(mut event: sentry::protocol::Event<'static>, home: Option<&Home>) -> Option<sentry::protocol::Event<'static>> {
    event.server_name = None;
    // No user block: no IP address, and so no location Sentry could look up from one.
    event.user = None;
    let Some(home) = home else { return Some(event) };
    let mut value = serde_json::to_value(&event).ok()?;
    replace_home(&mut value, home);
    serde_json::from_value(value).ok()
}

fn replace_home(value: &mut serde_json::Value, home: &Home) {
    match value {
        serde_json::Value::String(text) => {
            for form in &home.forms {
                // ASCII lowercasing keeps every byte offset, so matches in the folded copy splice the original.
                let fold = |text: &str| if home.ignore_case { text.to_ascii_lowercase() } else { text.to_owned() };
                let (folded, form) = (fold(text.as_str()), fold(form));
                let mut scrubbed = String::new();
                let mut rest = 0;
                for (at, _) in folded.match_indices(&form) {
                    scrubbed += &text[rest..at];
                    scrubbed.push('~');
                    rest = at + form.len();
                }
                if rest > 0 {
                    *text = scrubbed + &text[rest..];
                }
            }
        }
        serde_json::Value::Array(items) => items.iter_mut().for_each(|item| replace_home(item, home)),
        serde_json::Value::Object(fields) => fields.values_mut().for_each(|field| replace_home(field, home)),
        _ => {}
    }
}

#[cfg(test)]
mod tests {
    /// The event, after a breadcrumb, as the client sends it with `home` as the home folder.
    fn sent(event: serde_json::Value, breadcrumb: &str, home: super::Home) -> serde_json::Value {
        let mut options = super::options("https://key@sentry.invalid/1".parse().unwrap());
        options.before_send = Some(std::sync::Arc::new(move |event| super::scrub(event, Some(&home))));
        options.server_name = Some("players-computer".into());
        let events = sentry::test::with_captured_events_options(
            || {
                let user = sentry::User { ip_address: Some(sentry::protocol::IpAddress::Auto), ..Default::default() };
                sentry::configure_scope(|scope| scope.set_user(Some(user)));
                sentry::add_breadcrumb(sentry::Breadcrumb { message: Some(breadcrumb.into()), ..Default::default() });
                sentry::capture_event(serde_json::from_value(event).unwrap());
            },
            options,
        );
        let [event] = &events[..] else { panic!("one event, got {}", events.len()) };
        serde_json::to_value(event).unwrap()
    }

    /// An event naming `exe` in a stack frame and a debug image, as a native panic does.
    fn panic_event(message: &str, value: &str, exe: &str) -> serde_json::Value {
        serde_json::json!({
            "message": message,
            "exception": {"values": [{
                "type": "panic",
                "value": value,
                "stacktrace": {"frames": [{"package": exe, "abs_path": exe, "instruction_addr": "0x1000"}]},
            }]},
            "debug_meta": {"images": [{
                "type": "symbolic", "name": exe, "image_addr": "0x1000", "image_size": 4096,
                "id": "3249d99d-0c40-4931-8610-f4e4fb0b6936",
            }]},
        })
    }

    #[test]
    fn scrubs_the_home_folder_and_host_name() {
        let event = sent(
            panic_event(
                "failed to read /Users/player/Library/DamnationX/diablo.ini",
                "no file at /Users/player/Diablo",
                "/Users/player/Applications/DamnationX.app/Contents/MacOS/damnationx_host",
            ),
            "opened /Users/player/Diablo/diabdat.mpq",
            super::Home::new("/Users/player", false),
        );
        assert_eq!(event["message"], "failed to read ~/Library/DamnationX/diablo.ini");
        assert_eq!(event["exception"]["values"][0]["value"], "no file at ~/Diablo");
        assert_eq!(event["breadcrumbs"]["values"][0]["message"], "opened ~/Diablo/diabdat.mpq");
        let exe = "~/Applications/DamnationX.app/Contents/MacOS/damnationx_host";
        assert_eq!(event["exception"]["values"][0]["stacktrace"]["frames"][0]["abs_path"], exe);
        assert_eq!(event["exception"]["values"][0]["stacktrace"]["frames"][0]["package"], exe);
        assert_eq!(event["debug_meta"]["images"][0]["name"], exe);
        assert_eq!(event.get("server_name"), None);
        assert_eq!(event.get("user"), None);
        assert!(!event.to_string().contains("player"), "{event}");
    }

    #[test]
    fn scrubs_windows_home_folder_forms() {
        let event = sent(
            panic_event(
                r#"failed to read "C:\\Users\\Player\\AppData\\diablo.ini""#,
                r"no file at c:\users\player\Diablo",
                r"C:\Users\Player\AppData\Local\Unrest\damnationx_host.exe",
            ),
            "opened C:/USERS/Player/Diablo/diabdat.mpq",
            super::Home::new(r"C:\Users\Player", true),
        );
        assert_eq!(event["message"], r#"failed to read "~\\AppData\\diablo.ini""#);
        assert_eq!(event["exception"]["values"][0]["value"], r"no file at ~\Diablo");
        assert_eq!(event["breadcrumbs"]["values"][0]["message"], "opened ~/Diablo/diabdat.mpq");
        let exe = r"~\AppData\Local\Unrest\damnationx_host.exe";
        assert_eq!(event["exception"]["values"][0]["stacktrace"]["frames"][0]["abs_path"], exe);
        assert_eq!(event["exception"]["values"][0]["stacktrace"]["frames"][0]["package"], exe);
        assert_eq!(event["debug_meta"]["images"][0]["name"], exe);
        assert!(!event.to_string().to_ascii_lowercase().contains("player"), "{event}");
    }

    /// `DAMNATIONX_SENTRY_DSN=... cargo test smoke -- --ignored --nocapture` sends one event to Sentry.
    #[test]
    #[ignore = "sends a real event; build with DAMNATIONX_SENTRY_DSN set"]
    fn smoke_test_sends_an_event() {
        // A start from Unrest, so the event passes the same checks as a player's.
        std::env::set_var("UNREST_TERMS_ACCEPTED", "1");
        std::env::set_var("UNREST_USAGE_INSTALL_ID", "0".repeat(32));
        let guard = super::init(|options| options.debug(true)).expect("built with DAMNATIONX_SENTRY_DSN");
        let id = sentry::capture_message("damnationx sentry smoke test", sentry::Level::Info);
        assert!(guard.flush(Some(std::time::Duration::from_secs(10))), "not sent within 10 s");
        println!("sent event {id}");
    }
}
