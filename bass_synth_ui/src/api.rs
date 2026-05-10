use axum::body::{Body, Bytes};
use axum::http::{Method, Response, StatusCode};
use serde::Serialize;
use serde_json::{json, Value};

use crate::abi::*;
use crate::patch_json::{config_to_value, patch_name, patch_to_value};
use crate::web::{empty_response, json_error, json_response, sse_response, AppState};

#[derive(Serialize)]
struct PatchListEntry {
    id: u32,
    name: Option<String>,
    occupied: bool,
}

pub(crate) async fn handle_api_request(
    state: AppState,
    method: Method,
    path: &str,
    body: Bytes,
) -> Response<Body> {
    if path == "/api/events" {
        if method != Method::GET {
            return empty_response(StatusCode::METHOD_NOT_ALLOWED, true);
        }
        if state.ipc.snapshot().is_err() {
            return empty_response(StatusCode::SERVICE_UNAVAILABLE, true);
        }
        return sse_response(state.sse_tx.subscribe());
    }

    if path == "/api/patches" {
        if method != Method::GET {
            return empty_response(StatusCode::METHOD_NOT_ALLOWED, true);
        }
        return match state.ipc.snapshot() {
            Ok(snapshot) => {
                let items: Vec<PatchListEntry> = snapshot
                    .patch_bank
                    .patches
                    .iter()
                    .enumerate()
                    .map(|(id, patch)| {
                        let name = patch_name(patch);
                        PatchListEntry {
                            id: id as u32,
                            occupied: name.is_some(),
                            name,
                        }
                    })
                    .collect();
                json_response(
                    StatusCode::OK,
                    serde_json::to_value(items).unwrap_or(Value::Null),
                    true,
                )
            }
            Err(_) => empty_response(StatusCode::INTERNAL_SERVER_ERROR, true),
        };
    }

    if path == "/api/current-slot" {
        if method != Method::GET {
            return empty_response(StatusCode::METHOD_NOT_ALLOWED, true);
        }
        return match state.ipc.snapshot() {
            Ok(snapshot) => json_response(
                StatusCode::OK,
                json!({"slot": snapshot.state.current_slot}),
                true,
            ),
            Err(_) => empty_response(StatusCode::INTERNAL_SERVER_ERROR, true),
        };
    }

    if path == "/api/parameters" {
        return match method {
            Method::GET => match state.ipc.snapshot() {
                Ok(snapshot) => {
                    let slot = snapshot.state.current_slot as usize;
                    if slot >= snapshot.patch_bank.patches.len() {
                        empty_response(StatusCode::INTERNAL_SERVER_ERROR, true)
                    } else {
                        json_response(
                            StatusCode::OK,
                            patch_to_value(&snapshot.patch_bank.patches[slot]),
                            true,
                        )
                    }
                }
                Err(_) => empty_response(StatusCode::INTERNAL_SERVER_ERROR, true),
            },
            Method::PATCH => {
                let value = match parse_json_value(&body) {
                    Ok(value) => value,
                    Err(()) => return json_error(StatusCode::BAD_REQUEST, "invalid json"),
                };
                match state.ipc.update_current_patch(&value) {
                    Ok((_slot, patch)) => {
                        if state.ipc.post_state_signal().is_err() {
                            return empty_response(StatusCode::INTERNAL_SERVER_ERROR, true);
                        }
                        if state
                            .ipc
                            .send_command(
                                BASS_SYNTH_COMMAND_APPLY_SHARED_STATE as u16,
                                (BASS_SYNTH_COMMAND_FLAG_PATCH_BANK_UPDATED
                                    | BASS_SYNTH_COMMAND_FLAG_CURRENT_PATCH_ACTIVE)
                                    as u16,
                                BASS_SYNTH_INVALID_SLOT as u32,
                            )
                            .is_err()
                        {
                            return empty_response(StatusCode::INTERNAL_SERVER_ERROR, true);
                        }
                        json_response(StatusCode::OK, patch_to_value(&patch), true)
                    }
                    Err(_) => empty_response(StatusCode::INTERNAL_SERVER_ERROR, true),
                }
            }
            _ => empty_response(StatusCode::METHOD_NOT_ALLOWED, true),
        };
    }

    if path == "/api/config" {
        return match method {
            Method::GET => match state.ipc.snapshot() {
                Ok(snapshot) => {
                    json_response(StatusCode::OK, config_to_value(&snapshot.config), true)
                }
                Err(_) => empty_response(StatusCode::INTERNAL_SERVER_ERROR, true),
            },
            Method::PUT => {
                let value = match parse_json_value(&body) {
                    Ok(value) => value,
                    Err(()) => return json_error(StatusCode::BAD_REQUEST, "invalid json"),
                };
                match state.ipc.update_config(&value) {
                    Ok(()) => {
                        if state.ipc.post_state_signal().is_err() {
                            return empty_response(StatusCode::INTERNAL_SERVER_ERROR, true);
                        }
                        json_response(StatusCode::OK, json!({"ok": true}), true)
                    }
                    Err(_) => empty_response(StatusCode::INTERNAL_SERVER_ERROR, true),
                }
            }
            _ => empty_response(StatusCode::METHOD_NOT_ALLOWED, true),
        };
    }

    if path == "/api/midi-ports" {
        if method != Method::GET {
            return empty_response(StatusCode::METHOD_NOT_ALLOWED, true);
        }
        return json_response(StatusCode::OK, list_midi_ports(), true);
    }

    if let Some(slot) = parse_patch_slot(path, None) {
        return match method {
            Method::GET => match state.ipc.snapshot() {
                Ok(snapshot) => json_response(
                    StatusCode::OK,
                    patch_to_value(&snapshot.patch_bank.patches[slot as usize]),
                    true,
                ),
                Err(_) => empty_response(StatusCode::INTERNAL_SERVER_ERROR, true),
            },
            Method::PUT => {
                let value = match parse_json_value(&body) {
                    Ok(value) => value,
                    Err(()) => return json_error(StatusCode::BAD_REQUEST, "invalid json"),
                };
                match state.ipc.update_patch_slot(slot, &value) {
                    Ok(is_current_slot) => {
                        if state.ipc.post_state_signal().is_err() {
                            return empty_response(StatusCode::INTERNAL_SERVER_ERROR, true);
                        }
                        let flags = if is_current_slot {
                            (BASS_SYNTH_COMMAND_FLAG_PATCH_BANK_UPDATED
                                | BASS_SYNTH_COMMAND_FLAG_CURRENT_PATCH_ACTIVE)
                                as u16
                        } else {
                            BASS_SYNTH_COMMAND_FLAG_PATCH_BANK_UPDATED as u16
                        };
                        if state
                            .ipc
                            .send_command(BASS_SYNTH_COMMAND_APPLY_SHARED_STATE as u16, flags, slot)
                            .is_err()
                        {
                            return empty_response(StatusCode::INTERNAL_SERVER_ERROR, true);
                        }
                        json_response(StatusCode::OK, json!({"ok": true}), true)
                    }
                    Err(_) => empty_response(StatusCode::INTERNAL_SERVER_ERROR, true),
                }
            }
            Method::DELETE => {
                match state
                    .ipc
                    .send_command(BASS_SYNTH_COMMAND_DELETE_SLOT as u16, 0, slot)
                {
                    Ok(()) => json_response(StatusCode::OK, json!({"ok": true}), true),
                    Err(_) => empty_response(StatusCode::INTERNAL_SERVER_ERROR, true),
                }
            }
            _ => empty_response(StatusCode::METHOD_NOT_ALLOWED, true),
        };
    }

    if let Some(slot) = parse_patch_slot(path, Some("/load")) {
        if method != Method::POST {
            return empty_response(StatusCode::METHOD_NOT_ALLOWED, true);
        }
        return match state.ipc.snapshot() {
            Ok(snapshot) => {
                let patch = patch_to_value(&snapshot.patch_bank.patches[slot as usize]);
                match state
                    .ipc
                    .send_command(BASS_SYNTH_COMMAND_LOAD_SLOT as u16, 0, slot)
                {
                    Ok(()) => json_response(StatusCode::OK, patch, true),
                    Err(_) => empty_response(StatusCode::INTERNAL_SERVER_ERROR, true),
                }
            }
            Err(_) => empty_response(StatusCode::INTERNAL_SERVER_ERROR, true),
        };
    }

    if path.starts_with("/api/patches/") {
        return json_error(StatusCode::BAD_REQUEST, "invalid id");
    }

    empty_response(StatusCode::NOT_FOUND, true)
}

fn parse_json_value(body: &Bytes) -> Result<Value, ()> {
    serde_json::from_slice(body).map_err(|_| ())
}

fn parse_patch_slot(path: &str, suffix: Option<&str>) -> Option<u32> {
    let prefix = "/api/patches/";
    if !path.starts_with(prefix) {
        return None;
    }
    let rest = &path[prefix.len()..];
    let id_text = match suffix {
        Some(suffix) => rest.strip_suffix(suffix)?,
        None => rest,
    };
    if id_text.is_empty() || id_text.contains('/') {
        return None;
    }
    id_text
        .parse::<u32>()
        .ok()
        .filter(|slot| *slot < BASS_SYNTH_MAX_PATCHES as u32)
}

fn list_midi_ports() -> Value {
    let mut ports = Vec::new();
    if let Ok(entries) = std::fs::read_dir("/dev/snd") {
        for entry in entries.flatten() {
            let file_name = entry.file_name();
            let name = file_name.to_string_lossy();
            if !name.starts_with("midiC") {
                continue;
            }
            let rest = &name[5..];
            let parts: Vec<&str> = rest.split('D').collect();
            if parts.len() != 2 {
                continue;
            }
            let card = match parts[0].parse::<i32>() {
                Ok(card) if card >= 0 => card,
                _ => continue,
            };
            let dev = match parts[1].parse::<i32>() {
                Ok(dev) if dev >= 0 => dev,
                _ => continue,
            };
            let hw = format!("hw:{card},{dev},0");
            let card_name_path = format!("/proc/asound/card{card}/id");
            let label = std::fs::read_to_string(card_name_path)
                .ok()
                .map(|value| value.trim().to_string())
                .filter(|value| !value.is_empty())
                .map(|value| format!("{value} (dev {dev})"))
                .unwrap_or_else(|| hw.clone());
            ports.push(json!({"id": hw, "name": label}));
        }
    }
    Value::Array(ports)
}
