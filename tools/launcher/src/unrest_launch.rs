//! Starting DamnationX through the Unrest launcher, so that Unrest counts its players.
//!
//! Unrest starts this launcher with `--unrest-launch=<absolute path>`. The file holds
//! `{"v":1,"productId":"damnationx","nonce":"<32 lowercase hex>","createdAtMs":<unix ms>}` and is
//! accepted only if it exists, is at most 64 KiB of UTF-8, parses, `v` is 1, `productId` is
//! `damnationx`, `nonce` is 32 lowercase hex digits and it is 0 to 120 seconds old (5 seconds of
//! clock skew allowed). An accepted file is then deleted.
//!
//! Play hands the game a fresh token of its own in the same format, and the game checks it by the
//! same rule (Source/utils/unrest_launch.cpp), so the game cannot be started directly either. A
//! player can stay in this launcher as long as they like before pressing Play.
//!
//! The token expires because a fixed flag in a desktop shortcut would let players skip Unrest for
//! good. This keeps player counts honest; it is not copy protection.
//!
//! The `require-unrest` feature turns the requirement on, in release builds only. Without it the
//! launcher still takes the argument (and deletes a valid file) but requires nothing and passes no
//! token to the game.

use serde::Deserialize;
use std::ffi::{OsStr, OsString};
use std::io::{Read, Write};
use std::path::{Path, PathBuf};

/// The argument prefix; the path follows the `=`.
pub const ARG: &str = "--unrest-launch=";
pub const PRODUCT_ID: &str = "damnationx";
const MAX_AGE_MS: i64 = 120_000;
const CLOCK_SKEW_MS: i64 = 5_000;
/// The same cap as the game's reader (Source/utils/unrest_launch.cpp).
const MAX_TOKEN_BYTES: u64 = 64 * 1024;
/// unrest_nextjs `/download`: starts the Unrest launcher installer for the visitor's platform.
pub const DOWNLOAD_URL: &str = "https://www.unrest.ai/download";
/// "Update" too: an Unrest from before the launch token cannot start this launcher.
pub const MESSAGE: &str = "DamnationX now starts from the Unrest launcher. Install or update Unrest, then play DamnationX from there.";

/// Whether this build refuses to start without a valid token: the `require-unrest` feature, and
/// never in a debug build.
pub const fn required() -> bool {
    cfg!(all(feature = "require-unrest", not(debug_assertions)))
}

#[derive(Deserialize)]
#[serde(rename_all = "camelCase")]
struct Token {
    v: u64,
    product_id: String,
    nonce: String,
    created_at_ms: i64,
}

#[derive(Debug, PartialEq, Eq)]
pub enum Refusal {
    Unreadable,
    Malformed,
    WrongVersion,
    WrongProduct,
    Expired,
}

/// The token rule, on the file's text.
pub fn check(text: &str, now_ms: i64) -> Result<(), Refusal> {
    let token: Token = serde_json::from_str(text).map_err(|_| Refusal::Malformed)?;
    if token.v != 1 {
        return Err(Refusal::WrongVersion);
    }
    if token.product_id != PRODUCT_ID {
        return Err(Refusal::WrongProduct);
    }
    if token.nonce.len() != 32
        || !token
            .nonce
            .bytes()
            .all(|b| b.is_ascii_digit() || (b'a'..=b'f').contains(&b))
    {
        return Err(Refusal::Malformed);
    }
    let age = now_ms.saturating_sub(token.created_at_ms);
    if !(-CLOCK_SKEW_MS..=MAX_AGE_MS).contains(&age) {
        return Err(Refusal::Expired);
    }
    Ok(())
}

/// Checks the token file and deletes it once accepted (best effort).
pub fn accept(path: &Path) -> Result<(), Refusal> {
    accept_at(path, now_ms())
}

fn accept_at(path: &Path, now_ms: i64) -> Result<(), Refusal> {
    let mut bytes = Vec::new();
    std::fs::File::open(path)
        .and_then(|file| file.take(MAX_TOKEN_BYTES + 1).read_to_end(&mut bytes))
        .map_err(|_| Refusal::Unreadable)?;
    if bytes.len() as u64 > MAX_TOKEN_BYTES {
        return Err(Refusal::Malformed);
    }
    let text = String::from_utf8(bytes).map_err(|_| Refusal::Malformed)?;
    check(&text, now_ms)?;
    let _ = std::fs::remove_file(path);
    Ok(())
}

pub fn now_ms() -> i64 {
    std::time::SystemTime::now()
        .duration_since(std::time::UNIX_EPOCH)
        .map_or(0, |d| i64::try_from(d.as_millis()).unwrap_or(i64::MAX))
}

/// The path in `--unrest-launch=<path>`, or None for any other argument.
pub fn path_in(arg: &OsStr) -> Option<PathBuf> {
    let bytes = arg.as_encoded_bytes();
    let rest = bytes.strip_prefix(ARG.as_bytes())?;
    // SAFETY: `rest` follows an ASCII prefix of bytes from `as_encoded_bytes` on this platform.
    Some(unsafe { OsStr::from_encoded_bytes_unchecked(rest) }.into())
}

/// `--unrest-launch=<path>` for the game.
pub fn arg_for(path: &Path) -> OsString {
    let mut arg = OsString::from(ARG);
    arg.push(path.as_os_str());
    arg
}

/// 32 lowercase hex digits. Not secret: it only makes each token file name unique.
fn nonce() -> String {
    use std::hash::{BuildHasher, Hasher};
    let nanos = std::time::SystemTime::now()
        .duration_since(std::time::UNIX_EPOCH)
        .map_or(0, |d| d.as_nanos());
    (0..2u8)
        .map(|half| {
            let mut hasher = std::collections::hash_map::RandomState::new().build_hasher();
            hasher.write_u8(half);
            hasher.write_u128(nanos);
            hasher.write_u32(std::process::id());
            format!("{:016x}", hasher.finish())
        })
        .collect()
}

/// Writes a fresh token for the game into `dir` and returns its path.
pub fn write_token(dir: &Path) -> std::io::Result<PathBuf> {
    write_token_at(dir, now_ms())
}

fn write_token_at(dir: &Path, now_ms: i64) -> std::io::Result<PathBuf> {
    let nonce = nonce();
    let path = dir.join(format!("damnationx-unrest-launch-{nonce}.json"));
    // create_new: never follow or reuse a file someone else placed in a shared temp folder.
    let mut file = std::fs::OpenOptions::new()
        .write(true)
        .create_new(true)
        .open(&path)?;
    let written = file.write_all(
        format!(r#"{{"v":1,"productId":"{PRODUCT_ID}","nonce":"{nonce}","createdAtMs":{now_ms}}}"#)
            .as_bytes(),
    );
    if let Err(error) = written {
        let _ = std::fs::remove_file(&path);
        return Err(error);
    }
    Ok(path)
}

#[cfg(test)]
mod tests {
    use super::*;

    const NOW: i64 = 1_765_000_000_000;

    fn token(v: &str, product: &str, created: i64) -> String {
        format!(
            r#"{{"v":{v},"productId":"{product}","nonce":"0123456789abcdef0123456789abcdef","createdAtMs":{created}}}"#
        )
    }

    #[test]
    fn accepts_a_fresh_token_up_to_120_seconds_and_5_seconds_ahead() {
        for age in [0, 1, 60_000, 120_000, -1, -5_000] {
            assert_eq!(
                check(&token("1", "damnationx", NOW - age), NOW),
                Ok(()),
                "age {age}"
            );
        }
    }

    #[test]
    fn refuses_old_future_foreign_and_malformed_tokens() {
        assert_eq!(
            check(&token("1", "damnationx", NOW - 120_001), NOW),
            Err(Refusal::Expired)
        );
        assert_eq!(
            check(&token("1", "damnationx", NOW + 5_001), NOW),
            Err(Refusal::Expired)
        );
        assert_eq!(
            check(&token("1", "damnationx", i64::MIN), NOW),
            Err(Refusal::Expired)
        );
        assert_eq!(
            check(&token("2", "damnationx", NOW), NOW),
            Err(Refusal::WrongVersion)
        );
        assert_eq!(
            check(&token("1", "gamegen", NOW), NOW),
            Err(Refusal::WrongProduct)
        );
        assert_eq!(
            check(&token("\"1\"", "damnationx", NOW), NOW),
            Err(Refusal::Malformed)
        );
        assert_eq!(
            check(&token("1.5", "damnationx", NOW), NOW),
            Err(Refusal::Malformed)
        );
        for text in [
            "",
            "{}",
            "[]",
            "not json",
            r#"{"v":1,"productId":"damnationx","createdAtMs":1}"#,
        ] {
            assert_eq!(check(text, NOW), Err(Refusal::Malformed), "{text}");
        }
    }

    #[test]
    fn refuses_a_nonce_that_is_not_32_lowercase_hex_digits() {
        for nonce in [
            "",
            "ab",
            "0123456789abcdef0123456789abcde",
            "0123456789abcdef0123456789abcdef0",
            "0123456789ABCDEF0123456789abcdef",
            "0123456789abcdef0123456789abcdeg",
            "0123456789abcdef 123456789abcdef",
        ] {
            let text = format!(
                r#"{{"v":1,"productId":"damnationx","nonce":"{nonce}","createdAtMs":{NOW}}}"#
            );
            assert_eq!(check(&text, NOW), Err(Refusal::Malformed), "{nonce:?}");
        }
    }

    #[test]
    fn ignores_unknown_fields() {
        let text = format!(
            r#"{{"v":1,"productId":"damnationx","nonce":"0123456789abcdef0123456789abcdef","createdAtMs":{NOW},"extra":{{"a":[1,true,null]}}}}"#
        );
        assert_eq!(check(&text, NOW), Ok(()));
    }

    #[test]
    fn accepting_deletes_the_file_and_refusing_keeps_it() {
        let dir = tempfile::tempdir().unwrap();
        let good = dir.path().join("good.json");
        std::fs::write(&good, token("1", "damnationx", NOW)).unwrap();
        assert_eq!(accept_at(&good, NOW + 1_000), Ok(()));
        assert!(!good.exists());
        assert_eq!(accept_at(&good, NOW), Err(Refusal::Unreadable));

        let old = dir.path().join("old.json");
        std::fs::write(&old, token("1", "damnationx", NOW - 200_000)).unwrap();
        assert_eq!(accept_at(&old, NOW), Err(Refusal::Expired));
        assert!(old.exists());
    }

    #[test]
    fn refuses_an_oversized_or_non_utf8_file_and_keeps_it() {
        let dir = tempfile::tempdir().unwrap();
        // A valid token padded past 64 KiB with JSON whitespace.
        let big = dir.path().join("big.json");
        let mut text = token("1", "damnationx", NOW);
        text.push_str(&" ".repeat(64 * 1024 + 1 - text.len()));
        std::fs::write(&big, &text).unwrap();
        assert_eq!(accept_at(&big, NOW), Err(Refusal::Malformed));
        assert!(big.exists());
        text.truncate(64 * 1024);
        std::fs::write(&big, &text).unwrap();
        assert_eq!(accept_at(&big, NOW), Ok(()));

        let latin1 = dir.path().join("latin1.json");
        let mut bytes = token("1", "damnationx", NOW).into_bytes();
        bytes.extend_from_slice(b" \xff");
        std::fs::write(&latin1, &bytes).unwrap();
        assert_eq!(accept_at(&latin1, NOW), Err(Refusal::Malformed));
        assert!(latin1.exists());
    }

    #[cfg(unix)]
    #[test]
    fn a_read_only_token_is_still_deleted_once_accepted() {
        use std::os::unix::fs::PermissionsExt;
        let dir = tempfile::tempdir().unwrap();
        let path = dir.path().join("read-only.json");
        std::fs::write(&path, token("1", "damnationx", NOW)).unwrap();
        std::fs::set_permissions(&path, std::fs::Permissions::from_mode(0o444)).unwrap();
        assert_eq!(accept_at(&path, NOW), Ok(()));
        assert!(!path.exists());
    }

    #[test]
    fn a_written_token_passes_the_rule_once() {
        let dir = tempfile::tempdir().unwrap();
        let path = write_token(dir.path()).unwrap();
        let text = std::fs::read_to_string(&path).unwrap();
        let value: serde_json::Value = serde_json::from_str(&text).unwrap();
        let nonce = value["nonce"].as_str().unwrap();
        assert_eq!(nonce.len(), 32);
        assert!(nonce
            .bytes()
            .all(|b| b.is_ascii_digit() || (b'a'..=b'f').contains(&b)));
        assert_eq!(value["v"], 1);
        assert_eq!(value["productId"], "damnationx");
        assert_eq!(accept(&path), Ok(()));
        assert!(!path.exists());
        assert_ne!(write_token(dir.path()).unwrap(), path);
    }

    #[test]
    fn a_token_written_long_ago_is_refused() {
        let dir = tempfile::tempdir().unwrap();
        let path = write_token_at(dir.path(), NOW).unwrap();
        assert_eq!(accept_at(&path, NOW + 121_000), Err(Refusal::Expired));
    }

    #[test]
    fn finds_the_path_in_the_argument() {
        assert_eq!(
            path_in(OsStr::new("--unrest-launch=/tmp/a b.json")),
            Some(PathBuf::from("/tmp/a b.json"))
        );
        assert_eq!(path_in(OsStr::new("--unrest-launch")), None);
        assert_eq!(path_in(OsStr::new("--join")), None);
        assert_eq!(
            arg_for(Path::new("/tmp/t.json")),
            OsString::from("--unrest-launch=/tmp/t.json")
        );
    }
}
