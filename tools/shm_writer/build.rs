use std::env;
use std::fs;
use std::path::PathBuf;

fn parse_define(header: &str, name: &str) -> String {
    let prefix = format!("#define {name} ");
    let line = header
        .lines()
        .find(|line| line.starts_with(&prefix))
        .unwrap_or_else(|| panic!("missing define: {name}"));
    line[prefix.len()..].trim().to_string()
}

fn parse_u32(value: &str) -> u32 {
    let trimmed = value.trim();
    let inner = trimmed
        .strip_prefix("UINT32_C(")
        .and_then(|rest| rest.strip_suffix(')'))
        .unwrap_or(trimmed);
    if let Some(hex) = inner.strip_prefix("0x") {
        u32::from_str_radix(hex, 16).expect("invalid hex u32 define")
    } else {
        inner.parse().expect("invalid decimal u32 define")
    }
}

fn parse_u16(value: &str) -> u16 {
    value
        .trim()
        .trim_end_matches('u')
        .parse()
        .expect("invalid u16 define")
}

fn parse_usize(value: &str) -> usize {
    value
        .trim()
        .trim_end_matches('u')
        .parse()
        .expect("invalid usize define")
}

fn parse_string(value: &str) -> String {
    value
        .trim()
        .strip_prefix('"')
        .and_then(|rest| rest.strip_suffix('"'))
        .unwrap_or_else(|| panic!("invalid string define: {value}"))
        .to_string()
}

fn main() {
    let manifest_dir = PathBuf::from(env::var("CARGO_MANIFEST_DIR").expect("missing manifest dir"));
    let header_path = manifest_dir.join("../../include/shm_abi.h");
    println!("cargo:rerun-if-changed={}", header_path.display());

    let header = fs::read_to_string(&header_path).expect("failed to read protocol header");
    let magic = parse_u32(&parse_define(&header, "BASS_SYNTH_SHM_ABI_MAGIC"));
    let version = parse_u16(&parse_define(&header, "BASS_SYNTH_SHM_ABI_VERSION"));
    let capacity = parse_usize(&parse_define(&header, "BASS_SYNTH_BOOTSTRAP_MESSAGE_CAPACITY"));
    let object_name = parse_string(&parse_define(&header, "BASS_SYNTH_BOOTSTRAP_SHM_OBJECT_NAME"));
    let semaphore_name = parse_string(&parse_define(&header, "BASS_SYNTH_BOOTSTRAP_SEMAPHORE_NAME"));
    let payload_size = parse_usize(&parse_define(&header, "BASS_SYNTH_BOOTSTRAP_TEXT_PAYLOAD_SIZE"));

    let generated = format!(
        "pub const BASS_SYNTH_SHM_ABI_MAGIC: u32 = {magic:#010x};\n\
         pub const BASS_SYNTH_SHM_ABI_VERSION: u16 = {version};\n\
         pub const BASS_SYNTH_BOOTSTRAP_MESSAGE_CAPACITY: usize = {capacity};\n\
         pub const BASS_SYNTH_BOOTSTRAP_SHM_OBJECT_NAME: &str = {object_name:?};\n\
         pub const BASS_SYNTH_BOOTSTRAP_SEMAPHORE_NAME: &str = {semaphore_name:?};\n\
         pub const BASS_SYNTH_BOOTSTRAP_TEXT_PAYLOAD_SIZE: usize = {payload_size};\n"
    );

    let out_dir = PathBuf::from(env::var("OUT_DIR").expect("missing OUT_DIR"));
    fs::write(out_dir.join("protocol_constants.rs"), generated).expect("failed to write generated constants");
}
