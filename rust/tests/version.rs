//! The crate ships in PunderCAN's tags, so its version is the library's (`../library.json`).

#[test]
fn crate_version_matches_library_json() {
    let manifest = concat!(env!("CARGO_MANIFEST_DIR"), "/../library.json");
    let json = std::fs::read_to_string(manifest).unwrap();
    let version = json
        .split("\"version\"")
        .nth(1)
        .and_then(|rest| rest.split('"').nth(1))
        .expect("a version in library.json");
    assert_eq!(
        env!("CARGO_PKG_VERSION"),
        version,
        "rust/Cargo.toml and library.json must carry the same version"
    );
}
