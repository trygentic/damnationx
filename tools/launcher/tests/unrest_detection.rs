//! Unrest passes `--unrest-launch=FILE` only to a launcher binary that contains the literal
//! `--unrest-launch`, because older launchers exit on unknown options. Keep it in the binary.

#[test]
fn the_binary_contains_the_unrest_launch_literal() {
    let binary = std::fs::read(env!("CARGO_BIN_EXE_launcher")).unwrap();
    let literal = b"--unrest-launch";
    assert!(binary.windows(literal.len()).any(|bytes| bytes == literal));
}
