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

fn parse_u64(value: &str) -> u64 {
    let trimmed = value.trim();
    let inner = trimmed
        .strip_prefix("UINT64_C(")
        .or_else(|| trimmed.strip_prefix("UINT32_C("))
        .or_else(|| trimmed.strip_prefix("UINT16_C("))
        .and_then(|rest| rest.strip_suffix(')'))
        .unwrap_or(trimmed)
        .trim_end_matches('u')
        .trim_end_matches('U');

    if let Some(hex) = inner.strip_prefix("0x") {
        u64::from_str_radix(hex, 16).expect("invalid hex numeric define")
    } else {
        inner.parse().expect("invalid decimal numeric define")
    }
}

fn parse_i64(value: &str) -> i64 {
    value.trim().parse().expect("invalid signed numeric define")
}

fn parse_string(value: &str) -> String {
    value
        .trim()
        .strip_prefix('"')
        .and_then(|rest| rest.strip_suffix('"'))
        .unwrap_or_else(|| panic!("invalid string define: {value}"))
        .to_string()
}

fn strip_line_comments(input: &str) -> String {
    input
        .lines()
        .map(|line| line.split("//").next().unwrap_or(""))
        .collect::<Vec<_>>()
        .join("\n")
}

fn parse_enum_u8(header: &str, enum_name: &str) -> Vec<(String, u8)> {
    let marker = format!("enum {enum_name} : uint8_t {{");
    let start = header
        .find(&marker)
        .unwrap_or_else(|| panic!("missing enum: {enum_name}"));
    let after = &header[start + marker.len()..];
    let end = after
        .find("};")
        .unwrap_or_else(|| panic!("unterminated enum: {enum_name}"));
    let body = strip_line_comments(&after[..end]);
    let mut next_value: u64 = 0;
    let mut entries = Vec::new();

    for raw_entry in body.split(',') {
        let entry = raw_entry.trim();
        if entry.is_empty() {
            continue;
        }

        let (name, value) = if let Some((name, value_text)) = entry.split_once('=') {
            (name.trim().to_string(), parse_u64(value_text.trim()))
        } else {
            (entry.to_string(), next_value)
        };

        let value_u8 = u8::try_from(value)
            .unwrap_or_else(|_| panic!("enum value out of range for {enum_name}::{name}"));
        entries.push((name, value_u8));
        next_value = value + 1;
    }

    entries
}

fn main() {
    let manifest_dir = PathBuf::from(env::var("CARGO_MANIFEST_DIR").expect("missing manifest dir"));
    let abi_header_path = manifest_dir.join("../include/shm_abi.h");
    let messages_header_path = manifest_dir.join("../include/messages.hpp");
    println!("cargo:rerun-if-changed={}", abi_header_path.display());
    println!("cargo:rerun-if-changed={}", messages_header_path.display());

    let abi_header = fs::read_to_string(&abi_header_path).expect("failed to read protocol header");
    let messages_header =
        fs::read_to_string(&messages_header_path).expect("failed to read messages header");

    let strings = [
        (
            "BASS_SYNTH_STATE_SHM_OBJECT_NAME",
            parse_string(&parse_define(
                &abi_header,
                "BASS_SYNTH_STATE_SHM_OBJECT_NAME",
            )),
        ),
        (
            "BASS_SYNTH_STATE_SEMAPHORE_NAME",
            parse_string(&parse_define(
                &abi_header,
                "BASS_SYNTH_STATE_SEMAPHORE_NAME",
            )),
        ),
        (
            "BASS_SYNTH_COMMAND_QUEUE_NAME",
            parse_string(&parse_define(&abi_header, "BASS_SYNTH_COMMAND_QUEUE_NAME")),
        ),
        (
            "BASS_SYNTH_EVENT_QUEUE_NAME",
            parse_string(&parse_define(&abi_header, "BASS_SYNTH_EVENT_QUEUE_NAME")),
        ),
    ];

    let unsigned = [
        (
            "BASS_SYNTH_SHM_ABI_MAGIC",
            parse_u64(&parse_define(&abi_header, "BASS_SYNTH_SHM_ABI_MAGIC")),
        ),
        (
            "BASS_SYNTH_SHM_ABI_VERSION",
            parse_u64(&parse_define(&abi_header, "BASS_SYNTH_SHM_ABI_VERSION")),
        ),
        (
            "BASS_SYNTH_MAX_PATCHES",
            parse_u64(&parse_define(&abi_header, "BASS_SYNTH_MAX_PATCHES")),
        ),
        (
            "BASS_SYNTH_PATCH_NAME_LENGTH",
            parse_u64(&parse_define(&abi_header, "BASS_SYNTH_PATCH_NAME_LENGTH")),
        ),
        (
            "BASS_SYNTH_MOD_SLOT_COUNT",
            parse_u64(&parse_define(&abi_header, "BASS_SYNTH_MOD_SLOT_COUNT")),
        ),
        (
            "BASS_SYNTH_CONFIG_MIDI_PORT_LENGTH",
            parse_u64(&parse_define(
                &abi_header,
                "BASS_SYNTH_CONFIG_MIDI_PORT_LENGTH",
            )),
        ),
        (
            "BASS_SYNTH_CONFIG_PATCHES_DIR_LENGTH",
            parse_u64(&parse_define(
                &abi_header,
                "BASS_SYNTH_CONFIG_PATCHES_DIR_LENGTH",
            )),
        ),
        (
            "BASS_SYNTH_INVALID_SLOT",
            parse_u64(&parse_define(&abi_header, "BASS_SYNTH_INVALID_SLOT")),
        ),
        (
            "BASS_SYNTH_COMMAND_APPLY_SHARED_STATE",
            parse_u64(&parse_define(
                &abi_header,
                "BASS_SYNTH_COMMAND_APPLY_SHARED_STATE",
            )),
        ),
        (
            "BASS_SYNTH_COMMAND_LOAD_SLOT",
            parse_u64(&parse_define(&abi_header, "BASS_SYNTH_COMMAND_LOAD_SLOT")),
        ),
        (
            "BASS_SYNTH_COMMAND_DELETE_SLOT",
            parse_u64(&parse_define(&abi_header, "BASS_SYNTH_COMMAND_DELETE_SLOT")),
        ),
        (
            "BASS_SYNTH_COMMAND_SHUTDOWN",
            parse_u64(&parse_define(&abi_header, "BASS_SYNTH_COMMAND_SHUTDOWN")),
        ),
        (
            "BASS_SYNTH_COMMAND_FLAG_PATCH_BANK_UPDATED",
            parse_u64(&parse_define(
                &abi_header,
                "BASS_SYNTH_COMMAND_FLAG_PATCH_BANK_UPDATED",
            )),
        ),
        (
            "BASS_SYNTH_COMMAND_FLAG_CONFIG_UPDATED",
            parse_u64(&parse_define(
                &abi_header,
                "BASS_SYNTH_COMMAND_FLAG_CONFIG_UPDATED",
            )),
        ),
        (
            "BASS_SYNTH_COMMAND_FLAG_CURRENT_PATCH_ACTIVE",
            parse_u64(&parse_define(
                &abi_header,
                "BASS_SYNTH_COMMAND_FLAG_CURRENT_PATCH_ACTIVE",
            )),
        ),
        (
            "BASS_SYNTH_EVENT_CURRENT_SLOT_CHANGED",
            parse_u64(&parse_define(
                &abi_header,
                "BASS_SYNTH_EVENT_CURRENT_SLOT_CHANGED",
            )),
        ),
        (
            "BASS_SYNTH_EVENT_CURRENT_PATCH_CHANGED",
            parse_u64(&parse_define(
                &abi_header,
                "BASS_SYNTH_EVENT_CURRENT_PATCH_CHANGED",
            )),
        ),
        (
            "BASS_SYNTH_EVENT_PRIORITY_NORMAL",
            parse_u64(&parse_define(
                &abi_header,
                "BASS_SYNTH_EVENT_PRIORITY_NORMAL",
            )),
        ),
        (
            "BASS_SYNTH_EVENT_PRIORITY_CRITICAL",
            parse_u64(&parse_define(
                &abi_header,
                "BASS_SYNTH_EVENT_PRIORITY_CRITICAL",
            )),
        ),
    ];

    let signed = [
        (
            "BASS_SYNTH_COMMAND_STATUS_OK",
            parse_i64(&parse_define(&abi_header, "BASS_SYNTH_COMMAND_STATUS_OK")),
        ),
        (
            "BASS_SYNTH_COMMAND_STATUS_INVALID_SLOT",
            parse_i64(&parse_define(
                &abi_header,
                "BASS_SYNTH_COMMAND_STATUS_INVALID_SLOT",
            )),
        ),
        (
            "BASS_SYNTH_COMMAND_STATUS_APPLY_FAILED",
            parse_i64(&parse_define(
                &abi_header,
                "BASS_SYNTH_COMMAND_STATUS_APPLY_FAILED",
            )),
        ),
        (
            "BASS_SYNTH_COMMAND_STATUS_PERSIST_FAILED",
            parse_i64(&parse_define(
                &abi_header,
                "BASS_SYNTH_COMMAND_STATUS_PERSIST_FAILED",
            )),
        ),
    ];

    let mut generated_constants = String::new();
    for (name, value) in strings {
        generated_constants.push_str(&format!("pub const {name}: &str = {value:?};\n"));
    }
    for (name, value) in unsigned {
        generated_constants.push_str(&format!("pub const {name}: u64 = {value};\n"));
    }
    for (name, value) in signed {
        generated_constants.push_str(&format!("pub const {name}: i32 = {value};\n"));
    }

    let enums = [
        "WaveformEnum",
        "FilterModeEnum",
        "GlideModeEnum",
        "Section",
        "ParameterType",
        "LfoWaveform",
        "ModSource",
        "ModTarget",
    ];
    let mut generated_message_constants = String::new();
    for enum_name in enums {
        for (name, value) in parse_enum_u8(&messages_header, enum_name) {
            generated_message_constants.push_str(&format!("pub const {name}: u8 = {value};\n"));
        }
    }
    generated_message_constants.push_str(
        "pub const fn synth_message_id(section: u8, parameter: u8) -> u16 {\n    ((parameter as u16) << 8) | (section as u16)\n}\n",
    );

    let host_target = env::var("HOST").expect("missing HOST");
    let bindings = bindgen::Builder::default()
        .header(abi_header_path.display().to_string())
        .allowlist_type("BassSynth.*")
        .clang_arg("-x")
        .clang_arg("c")
        .clang_arg(format!("--target={host_target}"))
        .generate_comments(false)
        .layout_tests(false)
        .parse_callbacks(Box::new(bindgen::CargoCallbacks::new()))
        .generate()
        .expect("failed to generate shm ABI bindings");

    let out_dir = PathBuf::from(env::var("OUT_DIR").expect("missing OUT_DIR"));

    fs::write(out_dir.join("shm_abi_constants.rs"), generated_constants)
        .expect("failed to write generated ABI constants");
    fs::write(
        out_dir.join("messages_constants.rs"),
        generated_message_constants,
    )
    .expect("failed to write generated message constants");
    bindings
        .write_to_file(out_dir.join("shm_abi_bindings.rs"))
        .expect("failed to write bindgen output");
}
