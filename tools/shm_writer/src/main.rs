use std::ffi::CString;
use std::net::SocketAddr;
use std::os::raw::c_char;
use std::path::{Component, Path, PathBuf};
use std::ptr;
use std::sync::atomic::{AtomicU32, Ordering};
use std::time::Duration;

use async_stream::stream;
use axum::body::{Body, Bytes};
use axum::extract::{OriginalUri, State};
use axum::http::header::CONTENT_TYPE;
use axum::http::{HeaderValue, Method, Response, StatusCode};
use axum::response::sse::{Event, KeepAlive, Sse};
use axum::response::IntoResponse;
use axum::routing::any;
use axum::Router;
#[cfg(test)]
use libc::mqd_t;
use serde::Serialize;
use serde_json::{json, Map, Value};
use tokio::sync::broadcast;

#[allow(dead_code, non_camel_case_types, non_snake_case, non_upper_case_globals)]
mod shm_abi {
    include!(concat!(env!("OUT_DIR"), "/shm_abi_bindings.rs"));
    include!(concat!(env!("OUT_DIR"), "/shm_abi_constants.rs"));
    include!(concat!(env!("OUT_DIR"), "/messages_constants.rs"));
}

use shm_abi::*;

const STATIC_ROOT: &str = "/root/bass_synth/webapp";
const SERVER_PORT: u16 = 8080;
const SSE_KEEPALIVE_INTERVAL: Duration = Duration::from_secs(15);
const POLL_INTERVAL: Duration = Duration::from_millis(25);
const MAX_GAIN_FACTOR: f64 = 1.9952623149688795;
const ENVELOPE_MIN_MS: f64 = 50.0;
const ENVELOPE_MAX_MS: f64 = 2000.0;
const COMPRESSOR_MIN_TIME_SECONDS: f64 = 0.05;
const COMPRESSOR_MAX_TIME_SECONDS: f64 = 2.0;
const COMPRESSOR_PRE_GAIN_MIN_DB: f64 = 0.0;
const COMPRESSOR_PRE_GAIN_MAX_DB: f64 = 24.0;

#[derive(Clone)]
struct AppState {
    ipc: Ipc,
    static_root: PathBuf,
    sse_tx: broadcast::Sender<SseFrame>,
}

#[derive(Clone)]
struct Ipc {
    next_request_id: std::sync::Arc<AtomicU32>,
}

#[derive(Clone, Debug)]
struct SseFrame {
    event: &'static str,
    data: String,
}

#[derive(Debug)]
#[allow(dead_code)]
enum IpcError {
    Unavailable,
    Os(&'static str, std::io::Error),
    InvalidState(&'static str),
}

#[derive(Clone, Copy)]
#[allow(dead_code)]
struct SharedSnapshot {
    owner_epoch: u64,
    state: BassSynthSharedState,
    config: BassSynthConfig,
    patch_bank: BassSynthPatchBank,
}

#[derive(Serialize)]
struct PatchListEntry {
    id: u32,
    name: Option<String>,
    occupied: bool,
}

impl AppState {
    fn new(static_root: PathBuf) -> Self {
        let (sse_tx, _) = broadcast::channel(256);
        Self {
            ipc: Ipc::new(),
            static_root,
            sse_tx,
        }
    }
}

impl Ipc {
    fn new() -> Self {
        Self {
            next_request_id: std::sync::Arc::new(AtomicU32::new(1)),
        }
    }

    fn snapshot(&self) -> Result<SharedSnapshot, IpcError> {
        self.with_region(false, |region| {
            let header = region.header;
            if header.magic != BASS_SYNTH_SHM_ABI_MAGIC as u32 || header.abi_version != BASS_SYNTH_SHM_ABI_VERSION as u16 {
                return Err(IpcError::InvalidState("ABI mismatch"));
            }

            loop {
                let state_before = region.state;
                let config = region.config;
                let patch_bank = region.patch_bank;
                let state_after = region.state;
                if state_before.patch_bank_sequence == state_after.patch_bank_sequence
                    && state_before.current_patch_sequence == state_after.current_patch_sequence
                    && state_before.config_sequence == state_after.config_sequence
                    && state_before.current_slot == state_after.current_slot
                {
                    return Ok(SharedSnapshot {
                        owner_epoch: header.owner_epoch,
                        state: state_after,
                        config,
                        patch_bank,
                    });
                }
            }
        })
    }

    fn update_patch_slot(&self, slot: u32, body: &Value) -> Result<bool, IpcError> {
        self.with_region(true, |region| {
            if slot >= BASS_SYNTH_MAX_PATCHES as u32 {
                return Err(IpcError::InvalidState("invalid slot"));
            }
            let current_slot = region.state.current_slot as u32;
            let patch = &mut region.patch_bank.patches[slot as usize];
            apply_patch_value(patch, body);
            region.state.patch_bank_sequence = region.state.patch_bank_sequence.wrapping_add(1);
            let is_current_slot = slot == current_slot;
            if is_current_slot {
                region.state.current_patch_sequence = region.state.current_patch_sequence.wrapping_add(1);
            }
            region.state.last_command_status = BASS_SYNTH_COMMAND_STATUS_OK as i16;
            Ok(is_current_slot)
        })
    }

    fn update_current_patch(&self, body: &Value) -> Result<(u32, BassSynthPatch), IpcError> {
        self.with_region(true, |region| {
            let slot = region.state.current_slot as usize;
            if slot >= BASS_SYNTH_MAX_PATCHES as usize {
                return Err(IpcError::InvalidState("invalid current slot"));
            }
            let patch = &mut region.patch_bank.patches[slot];
            apply_patch_value(patch, body);
            region.state.patch_bank_sequence = region.state.patch_bank_sequence.wrapping_add(1);
            region.state.current_patch_sequence = region.state.current_patch_sequence.wrapping_add(1);
            region.state.last_command_status = BASS_SYNTH_COMMAND_STATUS_OK as i16;
            Ok((slot as u32, *patch))
        })
    }

    fn update_config(&self, body: &Value) -> Result<(), IpcError> {
        self.with_region(true, |region| {
            apply_config_value(&mut region.config, body);
            region.state.config_sequence = region.state.config_sequence.wrapping_add(1);
            region.state.last_command_status = BASS_SYNTH_COMMAND_STATUS_OK as i16;
            Ok(())
        })
    }

    fn post_state_signal(&self) -> Result<(), IpcError> {
        let name = c_string(BASS_SYNTH_STATE_SEMAPHORE_NAME)?;
        unsafe {
            let sem = libc::sem_open(name.as_ptr(), 0);
            if sem == libc::SEM_FAILED {
                return Err(last_os_error("sem_open"));
            }
            let result = libc::sem_post(sem);
            let close_result = libc::sem_close(sem);
            if result != 0 {
                return Err(last_os_error("sem_post"));
            }
            if close_result != 0 {
                return Err(last_os_error("sem_close"));
            }
        }
        Ok(())
    }

    fn send_command(&self, command_type: u16, flags: u16, slot: u32) -> Result<(), IpcError> {
        let snapshot = self.snapshot()?;
        let request_id = self.next_request_id.fetch_add(1, Ordering::Relaxed);
        let message = BassSynthCommandMessage {
            size: std::mem::size_of::<BassSynthCommandMessage>() as u32,
            request_id,
            command_type,
            flags,
            slot,
            patch_bank_sequence: snapshot.state.patch_bank_sequence,
            config_sequence: snapshot.state.config_sequence,
        };

        let name = c_string(BASS_SYNTH_COMMAND_QUEUE_NAME)?;
        unsafe {
            let queue = libc::mq_open(name.as_ptr(), libc::O_WRONLY | libc::O_NONBLOCK);
            if queue == -1 {
                return Err(last_os_error("mq_open"));
            }
            let send_result = libc::mq_send(
                queue,
                (&message as *const BassSynthCommandMessage).cast::<c_char>(),
                std::mem::size_of::<BassSynthCommandMessage>(),
                0,
            );
            let close_result = libc::mq_close(queue);
            if send_result != 0 {
                return Err(last_os_error("mq_send"));
            }
            if close_result != 0 {
                return Err(last_os_error("mq_close"));
            }
        }
        Ok(())
    }

    fn drain_events(&self) -> Result<Vec<BassSynthEventMessage>, IpcError> {
        let name = c_string(BASS_SYNTH_EVENT_QUEUE_NAME)?;
        unsafe {
            let queue = libc::mq_open(name.as_ptr(), libc::O_RDONLY | libc::O_NONBLOCK);
            if queue == -1 {
                return Err(last_os_error("mq_open"));
            }

            let mut events = Vec::new();
            loop {
                let mut event: BassSynthEventMessage = std::mem::zeroed();
                let mut priority = 0u32;
                let result = libc::mq_receive(
                    queue,
                    (&mut event as *mut BassSynthEventMessage).cast::<c_char>(),
                    std::mem::size_of::<BassSynthEventMessage>(),
                    &mut priority,
                );
                if result < 0 {
                    let error = std::io::Error::last_os_error();
                    if error.kind() == std::io::ErrorKind::WouldBlock {
                        break;
                    }
                    let _ = libc::mq_close(queue);
                    return Err(IpcError::Os("mq_receive", error));
                }
                if result as usize == std::mem::size_of::<BassSynthEventMessage>()
                    && event.size as usize == std::mem::size_of::<BassSynthEventMessage>()
                {
                    events.push(event);
                }
            }

            if libc::mq_close(queue) != 0 {
                return Err(last_os_error("mq_close"));
            }
            Ok(events)
        }
    }

    fn with_region<T>(&self, writable: bool, f: impl FnOnce(&mut BassSynthSharedRegion) -> Result<T, IpcError>) -> Result<T, IpcError> {
        let name = c_string(BASS_SYNTH_STATE_SHM_OBJECT_NAME)?;
        unsafe {
            let flags = if writable { libc::O_RDWR } else { libc::O_RDONLY };
            let fd = libc::shm_open(name.as_ptr(), flags, 0);
            if fd < 0 {
                return Err(last_os_error("shm_open"));
            }
            let prot = if writable { libc::PROT_READ | libc::PROT_WRITE } else { libc::PROT_READ };
            let mapping = libc::mmap(
                ptr::null_mut(),
                std::mem::size_of::<BassSynthSharedRegion>(),
                prot,
                libc::MAP_SHARED,
                fd,
                0,
            );
            if mapping == libc::MAP_FAILED {
                let error = last_os_error("mmap");
                libc::close(fd);
                return Err(error);
            }

            let region = &mut *mapping.cast::<BassSynthSharedRegion>();
            let result = f(region);
            let unmap_result = libc::munmap(mapping, std::mem::size_of::<BassSynthSharedRegion>());
            let close_result = libc::close(fd);
            if unmap_result != 0 {
                return Err(last_os_error("munmap"));
            }
            if close_result != 0 {
                return Err(last_os_error("close"));
            }
            result
        }
    }
}

#[tokio::main]
async fn main() {
    let state = AppState::new(PathBuf::from(STATIC_ROOT));
    let poll_state = state.clone();
    tokio::spawn(async move {
        event_poller(poll_state).await;
    });

    let app = build_router(state);
    let address = SocketAddr::from(([0, 0, 0, 0], SERVER_PORT));
    let listener = tokio::net::TcpListener::bind(address)
        .await
        .expect("bind axum listener");
    axum::serve(listener, app).await.expect("run axum server");
}

fn build_router(state: AppState) -> Router {
    Router::new().fallback(any(handle_request)).with_state(state)
}

async fn event_poller(state: AppState) {
    loop {
        if let Ok(events) = state.ipc.drain_events() {
            for event in events {
                if let Ok(snapshot) = state.ipc.snapshot() {
                    match event.event_type as u64 {
                        BASS_SYNTH_EVENT_CURRENT_SLOT_CHANGED => {
                            let slot = snapshot.state.current_slot as usize;
                            if slot < snapshot.patch_bank.patches.len() {
                                let patch = patch_to_value(&snapshot.patch_bank.patches[slot]);
                                let payload = json!({
                                    "slot": snapshot.state.current_slot,
                                    "patch": patch,
                                });
                                let _ = state.sse_tx.send(SseFrame {
                                    event: "patch_change",
                                    data: payload.to_string(),
                                });
                            }
                        }
                        BASS_SYNTH_EVENT_CURRENT_PATCH_CHANGED => {
                            let slot = snapshot.state.current_slot as usize;
                            if slot < snapshot.patch_bank.patches.len() {
                                let patch = patch_to_value(&snapshot.patch_bank.patches[slot]);
                                let _ = state.sse_tx.send(SseFrame {
                                    event: "params_change",
                                    data: patch.to_string(),
                                });
                            }
                        }
                        _ => {}
                    }
                }
            }
        }
        tokio::time::sleep(POLL_INTERVAL).await;
    }
}

async fn handle_request(
    State(state): State<AppState>,
    method: Method,
    uri: OriginalUri,
    body: Bytes,
) -> Response<Body> {
    let path = uri.path();

    if method == Method::OPTIONS && path.starts_with("/api/") {
        return empty_response(StatusCode::NO_CONTENT, true);
    }

    if path == "/health" {
        if method == Method::GET {
            return json_response(StatusCode::OK, json!({"ok": true, "server": "bela"}), true);
        }
        return empty_response(StatusCode::METHOD_NOT_ALLOWED, true);
    }

    if path.starts_with("/api/") {
        return handle_api_request(state, method, path, body).await;
    }

    handle_static_request(state.static_root.as_path(), method, path).await
}

async fn handle_api_request(state: AppState, method: Method, path: &str, body: Bytes) -> Response<Body> {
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
                json_response(StatusCode::OK, serde_json::to_value(items).unwrap_or(Value::Null), true)
            }
            Err(_) => empty_response(StatusCode::INTERNAL_SERVER_ERROR, true),
        };
    }

    if path == "/api/current-slot" {
        if method != Method::GET {
            return empty_response(StatusCode::METHOD_NOT_ALLOWED, true);
        }
        return match state.ipc.snapshot() {
            Ok(snapshot) => json_response(StatusCode::OK, json!({"slot": snapshot.state.current_slot}), true),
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
                        json_response(StatusCode::OK, patch_to_value(&snapshot.patch_bank.patches[slot]), true)
                    }
                }
                Err(_) => empty_response(StatusCode::INTERNAL_SERVER_ERROR, true),
            },
            Method::PATCH => {
                let parsed = parse_json_value(&body);
                let value = match parsed {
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
                                (BASS_SYNTH_COMMAND_FLAG_PATCH_BANK_UPDATED | BASS_SYNTH_COMMAND_FLAG_CURRENT_PATCH_ACTIVE) as u16,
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
                Ok(snapshot) => json_response(StatusCode::OK, config_to_value(&snapshot.config), true),
                Err(_) => empty_response(StatusCode::INTERNAL_SERVER_ERROR, true),
            },
            Method::PUT => {
                let parsed = parse_json_value(&body);
                let value = match parsed {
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
                Ok(snapshot) => json_response(StatusCode::OK, patch_to_value(&snapshot.patch_bank.patches[slot as usize]), true),
                Err(_) => empty_response(StatusCode::INTERNAL_SERVER_ERROR, true),
            },
            Method::PUT => {
                let parsed = parse_json_value(&body);
                let value = match parsed {
                    Ok(value) => value,
                    Err(()) => return json_error(StatusCode::BAD_REQUEST, "invalid json"),
                };
                match state.ipc.update_patch_slot(slot, &value) {
                    Ok(is_current_slot) => {
                        if state.ipc.post_state_signal().is_err() {
                            return empty_response(StatusCode::INTERNAL_SERVER_ERROR, true);
                        }
                        let flags = if is_current_slot {
                            (BASS_SYNTH_COMMAND_FLAG_PATCH_BANK_UPDATED | BASS_SYNTH_COMMAND_FLAG_CURRENT_PATCH_ACTIVE) as u16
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
            Method::DELETE => match state.ipc.send_command(BASS_SYNTH_COMMAND_DELETE_SLOT as u16, 0, slot) {
                Ok(()) => json_response(StatusCode::OK, json!({"ok": true}), true),
                Err(_) => empty_response(StatusCode::INTERNAL_SERVER_ERROR, true),
            },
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
                match state.ipc.send_command(BASS_SYNTH_COMMAND_LOAD_SLOT as u16, 0, slot) {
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

async fn handle_static_request(static_root: &Path, method: Method, path: &str) -> Response<Body> {
    if method != Method::GET && method != Method::HEAD {
        return empty_response(StatusCode::METHOD_NOT_ALLOWED, false);
    }

    let resolved = match resolve_static_path(static_root, path) {
        Some(path) => path,
        None => return empty_response(StatusCode::NOT_FOUND, false),
    };

    let metadata = match tokio::fs::metadata(&resolved).await {
        Ok(metadata) if metadata.is_file() => metadata,
        _ => return empty_response(StatusCode::NOT_FOUND, false),
    };

    match tokio::fs::read(&resolved).await {
        Ok(bytes) => {
            let body = if method == Method::HEAD { Body::empty() } else { Body::from(bytes) };
            let mut response = Response::new(body);
            *response.status_mut() = StatusCode::OK;
            response.headers_mut().insert(
                CONTENT_TYPE,
                HeaderValue::from_static(content_type_for_path(&resolved)),
            );
            if method == Method::HEAD {
                let len = metadata.len().to_string();
                if let Ok(value) = HeaderValue::from_str(&len) {
                    response.headers_mut().insert(axum::http::header::CONTENT_LENGTH, value);
                }
            }
            response
        }
        Err(_) => empty_response(StatusCode::INTERNAL_SERVER_ERROR, false),
    }
}

fn sse_response(receiver: broadcast::Receiver<SseFrame>) -> Response<Body> {
    let stream = stream! {
        yield Ok::<Event, std::convert::Infallible>(Event::default().comment("connected"));
        let mut receiver = receiver;
        loop {
            match receiver.recv().await {
                Ok(frame) => {
                    yield Ok(Event::default().event(frame.event).data(frame.data));
                }
                Err(broadcast::error::RecvError::Lagged(_)) => {
                    continue;
                }
                Err(broadcast::error::RecvError::Closed) => {
                    break;
                }
            }
        }
    };

    Sse::new(stream)
        .keep_alive(KeepAlive::new().interval(SSE_KEEPALIVE_INTERVAL).text("keepalive"))
        .into_response()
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
    id_text.parse::<u32>().ok().filter(|slot| *slot < BASS_SYNTH_MAX_PATCHES as u32)
}

fn resolve_static_path(root: &Path, request_path: &str) -> Option<PathBuf> {
    if request_path == "/" {
        return Some(root.join("index.html"));
    }
    if !request_path.starts_with('/') || request_path.ends_with('/') || request_path.contains('\\') {
        return None;
    }

    let mut resolved = root.to_path_buf();
    for component in Path::new(&request_path[1..]).components() {
        match component {
            Component::Normal(part) => resolved.push(part),
            _ => return None,
        }
    }
    Some(resolved)
}

fn content_type_for_path(path: &Path) -> &'static str {
    match path.extension().and_then(|ext| ext.to_str()) {
        Some("html") => "text/html; charset=utf-8",
        Some("js") => "application/javascript",
        Some("css") => "text/css; charset=utf-8",
        Some("json") => "application/json",
        Some("svg") => "image/svg+xml",
        Some("png") => "image/png",
        Some("ico") => "image/x-icon",
        _ => "application/octet-stream",
    }
}

fn empty_response(status: StatusCode, cors: bool) -> Response<Body> {
    let mut response = Response::new(Body::empty());
    *response.status_mut() = status;
    if cors {
        add_cors_headers(response.headers_mut());
    }
    response
}

fn json_response(status: StatusCode, value: Value, cors: bool) -> Response<Body> {
    let mut response = Response::new(Body::from(value.to_string()));
    *response.status_mut() = status;
    response.headers_mut().insert(CONTENT_TYPE, HeaderValue::from_static("application/json"));
    if cors {
        add_cors_headers(response.headers_mut());
    }
    response
}

fn json_error(status: StatusCode, error: &str) -> Response<Body> {
    json_response(status, json!({ "error": error }), true)
}

fn add_cors_headers(headers: &mut axum::http::HeaderMap) {
    headers.insert("Access-Control-Allow-Origin", HeaderValue::from_static("*"));
    headers.insert(
        "Access-Control-Allow-Methods",
        HeaderValue::from_static("GET, PUT, POST, PATCH, DELETE, OPTIONS"),
    );
    headers.insert("Access-Control-Allow-Headers", HeaderValue::from_static("Content-Type"));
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

fn config_to_value(config: &BassSynthConfig) -> Value {
    json!({
        "midi_port": read_c_string(&config.midi_port),
        "patches_dir": read_c_string(&config.patches_dir),
    })
}

fn patch_name(patch: &BassSynthPatch) -> Option<String> {
    let name = read_c_string(&patch.name);
    if name.is_empty() { None } else { Some(name) }
}

fn patch_to_value(patch: &BassSynthPatch) -> Value {
    let mut mod_slots = Vec::new();
    for slot in &patch.mod_slots {
        if slot.amount == 0.0 {
            continue;
        }
        mod_slots.push(json!({
            "source": mod_source_name(slot.source),
            "target": mod_target_name(slot.target),
            "amount": slot.amount,
        }));
    }

    json!({
        "name": read_c_string(&patch.name),
        "oscillators": [
            osc_to_value(patch.osc1_waveform, patch.osc1_gain, patch.osc1_coarse, patch.osc1_fine),
            osc_to_value(patch.osc2_waveform, patch.osc2_gain, patch.osc2_coarse, patch.osc2_fine),
            osc_to_value(patch.osc3_waveform, patch.osc3_gain, patch.osc3_coarse, patch.osc3_fine),
        ],
        "unison": {
            "detune": patch.unison_detune,
            "spread": patch.unison_spread,
        },
        "filter": {
            "mode": if patch.filter_mode == HP { "hp" } else { "lp" },
            "cutoff": patch.filter_cutoff,
            "resonance": patch.filter_resonance,
            "env": env_to_value(patch.filter_attack, patch.filter_decay, patch.filter_sustain, patch.filter_release),
            "envAmount": patch.filter_emphasis,
        },
        "amp": {
            "level": patch.amp_gain,
            "env": env_to_value(patch.amp_attack, patch.amp_decay, patch.amp_sustain, patch.amp_release),
        },
        "glide": {
            "time": patch.glide_time / 1000.0,
            "mode": glide_mode_name(patch.glide_mode),
        },
        "mono": {
            "envelope_legato": patch.mono_envelope_legato != 0,
        },
        "effects": {
            "distortion": {
                "enabled": patch.effects.distortion.enabled != 0,
                "drive": patch.effects.distortion.drive,
                "level": patch.effects.distortion.level,
            },
            "chorus": {
                "enabled": patch.effects.chorus.enabled != 0,
                "rate": patch.effects.chorus.rate,
                "depth": patch.effects.chorus.depth,
                "mix": patch.effects.chorus.mix,
            },
            "phaser": {
                "enabled": patch.effects.phaser.enabled != 0,
                "rate": patch.effects.phaser.rate,
                "depth": patch.effects.phaser.depth,
                "feedback": patch.effects.phaser.feedback,
                "mix": patch.effects.phaser.mix,
            },
            "compressor": {
                "enabled": patch.effects.compressor.enabled != 0,
                "threshold": patch.effects.compressor.threshold,
                "ratio": patch.effects.compressor.ratio,
                "attack": patch.effects.compressor.attack,
                "release": patch.effects.compressor.release,
                "preGainDb": patch.effects.compressor.pre_gain_db,
            },
            "delay": {
                "enabled": patch.effects.delay.enabled != 0,
                "time": patch.effects.delay.time,
                "feedback": patch.effects.delay.feedback,
                "mix": patch.effects.delay.mix,
            },
        },
        "lfo": {
            "waveform": lfo_waveform_name(patch.lfo.waveform),
            "rate_hz": patch.lfo.rate_hz,
            "sync": patch.lfo.sync != 0,
            "retrigger": patch.lfo.retrigger != 0,
        },
        "mod_matrix": mod_slots,
    })
}

fn osc_to_value(waveform: u8, level: f32, coarse: i8, fine: i8) -> Value {
    let octave = coarse / 12;
    let semi = coarse - octave * 12;
    json!({
        "waveform": waveform_name(waveform),
        "level": level,
        "octave": octave,
        "semi": semi,
        "fine": fine,
    })
}

fn env_to_value(attack_ms: f32, decay_ms: f32, sustain: f32, release_ms: f32) -> Value {
    json!({
        "attack": attack_ms as f64 / 1000.0,
        "decay": decay_ms as f64 / 1000.0,
        "sustain": sustain,
        "release": release_ms as f64 / 1000.0,
    })
}

fn apply_config_value(config: &mut BassSynthConfig, value: &Value) {
    let Some(root) = value.as_object() else { return; };
    if let Some(midi_port) = root.get("midi_port").and_then(Value::as_str) {
        write_c_string(&mut config.midi_port, midi_port);
    }
    if let Some(patches_dir) = root.get("patches_dir").and_then(Value::as_str) {
        write_c_string(&mut config.patches_dir, patches_dir);
    }
}

fn apply_patch_value(patch: &mut BassSynthPatch, value: &Value) {
    let Some(root) = value.as_object() else { return; };

    if let Some(name) = root.get("name").and_then(Value::as_str) {
        write_c_string(&mut patch.name, name);
    }

    if let Some(oscillators) = root.get("oscillators").and_then(Value::as_array) {
        apply_oscillator_value(oscillators.get(0), &mut patch.osc1_waveform, &mut patch.osc1_gain, &mut patch.osc1_coarse, &mut patch.osc1_fine);
        apply_oscillator_value(oscillators.get(1), &mut patch.osc2_waveform, &mut patch.osc2_gain, &mut patch.osc2_coarse, &mut patch.osc2_fine);
        apply_oscillator_value(oscillators.get(2), &mut patch.osc3_waveform, &mut patch.osc3_gain, &mut patch.osc3_coarse, &mut patch.osc3_fine);
    }

    if let Some(unison) = root.get("unison").and_then(Value::as_object) {
        if let Some(detune) = unison.get("detune").and_then(Value::as_f64) {
            patch.unison_detune = clamp(detune, 0.0, 100.0) as f32;
        }
        if let Some(spread) = unison.get("spread").and_then(Value::as_f64) {
            patch.unison_spread = clamp(spread, 0.0, 1.0) as f32;
        }
    }

    if let Some(filter) = root.get("filter").and_then(Value::as_object) {
        if let Some(mode) = filter.get("mode").and_then(Value::as_str) {
            patch.filter_mode = if mode == "hp" { HP } else { LP };
        }
        if let Some(cutoff) = filter.get("cutoff").and_then(Value::as_f64) {
            patch.filter_cutoff = clamp(cutoff, 20.0, 20000.0) as f32;
        }
        if let Some(resonance) = filter.get("resonance").and_then(Value::as_f64) {
            patch.filter_resonance = clamp(resonance, 0.0, 1.0) as f32;
        }
        if let Some(env_amount) = filter.get("envAmount").and_then(Value::as_f64) {
            patch.filter_emphasis = clamp(env_amount, -1.0, 1.0) as f32;
        }
        apply_env_value(filter.get("env"), &mut patch.filter_attack, &mut patch.filter_decay, &mut patch.filter_sustain, &mut patch.filter_release);
    }

    if let Some(amp) = root.get("amp").and_then(Value::as_object) {
        if let Some(level) = amp.get("level").and_then(Value::as_f64) {
            patch.amp_gain = clamp(level, 0.0, MAX_GAIN_FACTOR) as f32;
        }
        apply_env_value(amp.get("env"), &mut patch.amp_attack, &mut patch.amp_decay, &mut patch.amp_sustain, &mut patch.amp_release);
    }

    let mut legacy_glide_legato: Option<bool> = None;
    if let Some(glide) = root.get("glide").and_then(Value::as_object) {
        if let Some(time_seconds) = glide.get("time").and_then(Value::as_f64) {
            patch.glide_time = clamp(time_seconds * 1000.0, 0.0, 2000.0) as f32;
        }
        if let Some(mode) = glide.get("mode").and_then(Value::as_str) {
            patch.glide_mode = glide_mode_from_str(mode);
        } else if let Some(legato) = glide.get("legato").and_then(Value::as_bool) {
            legacy_glide_legato = Some(legato);
            patch.glide_mode = if legato { GLIDE_LEGATO } else { GLIDE_OFF };
        }
    }

    let mut mono_overrode_legacy = false;
    if let Some(mono) = root.get("mono").and_then(Value::as_object) {
        if let Some(envelope_legato) = mono.get("envelope_legato").and_then(Value::as_bool) {
            patch.mono_envelope_legato = if envelope_legato { 1 } else { 0 };
            mono_overrode_legacy = true;
        }
    }
    if !mono_overrode_legacy {
        if let Some(legacy) = legacy_glide_legato {
            patch.mono_envelope_legato = if legacy { 1 } else { 0 };
        }
    }

    if let Some(effects) = root.get("effects").and_then(Value::as_object) {
        if let Some(dist) = effects.get("distortion").and_then(Value::as_object) {
            apply_bool_number_effect(dist, &mut patch.effects.distortion.enabled, "enabled");
            apply_number(dist, &mut patch.effects.distortion.drive, "drive", 0.0, 1.0);
            apply_number(dist, &mut patch.effects.distortion.level, "level", 0.0, MAX_GAIN_FACTOR);
        }
        if let Some(chorus) = effects.get("chorus").and_then(Value::as_object) {
            apply_bool_number_effect(chorus, &mut patch.effects.chorus.enabled, "enabled");
            apply_number(chorus, &mut patch.effects.chorus.rate, "rate", 0.01, 20.0);
            apply_number(chorus, &mut patch.effects.chorus.depth, "depth", 0.0, 1.0);
            apply_number(chorus, &mut patch.effects.chorus.mix, "mix", 0.0, 1.0);
        }
        if let Some(phaser) = effects.get("phaser").and_then(Value::as_object) {
            apply_bool_number_effect(phaser, &mut patch.effects.phaser.enabled, "enabled");
            apply_number(phaser, &mut patch.effects.phaser.rate, "rate", 0.01, 20.0);
            apply_number(phaser, &mut patch.effects.phaser.depth, "depth", 0.0, 1.0);
            apply_number(phaser, &mut patch.effects.phaser.feedback, "feedback", 0.0, 1.0);
            apply_number(phaser, &mut patch.effects.phaser.mix, "mix", 0.0, 1.0);
        }
        if let Some(compressor) = effects.get("compressor").and_then(Value::as_object) {
            apply_bool_number_effect(compressor, &mut patch.effects.compressor.enabled, "enabled");
            apply_number(compressor, &mut patch.effects.compressor.threshold, "threshold", -60.0, 0.0);
            apply_number(compressor, &mut patch.effects.compressor.ratio, "ratio", 1.0, 20.0);
            apply_number(compressor, &mut patch.effects.compressor.attack, "attack", COMPRESSOR_MIN_TIME_SECONDS, COMPRESSOR_MAX_TIME_SECONDS);
            apply_number(compressor, &mut patch.effects.compressor.release, "release", COMPRESSOR_MIN_TIME_SECONDS, COMPRESSOR_MAX_TIME_SECONDS);
            apply_number(compressor, &mut patch.effects.compressor.pre_gain_db, "preGainDb", COMPRESSOR_PRE_GAIN_MIN_DB, COMPRESSOR_PRE_GAIN_MAX_DB);
        }
        if let Some(delay) = effects.get("delay").and_then(Value::as_object) {
            apply_bool_number_effect(delay, &mut patch.effects.delay.enabled, "enabled");
            apply_number(delay, &mut patch.effects.delay.time, "time", 0.001, 2.0);
            apply_number(delay, &mut patch.effects.delay.feedback, "feedback", 0.0, 1.0);
            apply_number(delay, &mut patch.effects.delay.mix, "mix", 0.0, 1.0);
        }
    }

    if let Some(lfo) = root.get("lfo").and_then(Value::as_object) {
        if let Some(waveform) = lfo.get("waveform").and_then(Value::as_str) {
            patch.lfo.waveform = lfo_waveform_from_str(waveform);
        }
        apply_number(lfo, &mut patch.lfo.rate_hz, "rate_hz", 0.01, 20.0);
        if let Some(sync) = lfo.get("sync").and_then(Value::as_bool) {
            patch.lfo.sync = if sync { 1 } else { 0 };
        }
        if let Some(retrigger) = lfo.get("retrigger").and_then(Value::as_bool) {
            patch.lfo.retrigger = if retrigger { 1 } else { 0 };
        }
    }

    if let Some(slots) = root.get("mod_matrix").and_then(Value::as_array) {
        let mut written = 0usize;
        for slot_value in slots {
            let Some(slot) = slot_value.as_object() else { continue; };
            if written >= patch.mod_slots.len() {
                break;
            }
            patch.mod_slots[written].source = mod_source_from_str(slot.get("source").and_then(Value::as_str));
            patch.mod_slots[written].target = mod_target_from_str(slot.get("target").and_then(Value::as_str));
            patch.mod_slots[written].amount = clamp(slot.get("amount").and_then(Value::as_f64).unwrap_or(0.0), -1.0, 1.0) as f32;
            written += 1;
        }
        while written < patch.mod_slots.len() {
            patch.mod_slots[written] = BassSynthModSlot {
                source: MOD_LFO,
                target: MOD_FILTER_CUTOFF,
                reserved0: [0; 2],
                amount: 0.0,
            };
            written += 1;
        }
    }
}

fn apply_oscillator_value(value: Option<&Value>, waveform: &mut u8, level: &mut f32, coarse: &mut i8, fine: &mut i8) {
    let Some(obj) = value.and_then(Value::as_object) else { return; };
    if let Some(wf) = obj.get("waveform").and_then(Value::as_str) {
        *waveform = waveform_from_str(wf);
    }
    if let Some(raw_level) = obj.get("level").and_then(Value::as_f64) {
        *level = clamp(raw_level, 0.0, MAX_GAIN_FACTOR) as f32;
    }
    let octave = obj
        .get("octave")
        .and_then(Value::as_i64)
        .unwrap_or((*coarse as i64) / 12);
    let semi = obj
        .get("semi")
        .and_then(Value::as_i64)
        .unwrap_or((*coarse as i64) - ((*coarse as i64) / 12) * 12);
    *coarse = clamp_i8(octave * 12 + semi, -24, 24);
    if let Some(raw_fine) = obj.get("fine").and_then(Value::as_i64) {
        *fine = clamp_i8(raw_fine, -100, 100);
    }
}

fn apply_env_value(value: Option<&Value>, attack_ms: &mut f32, decay_ms: &mut f32, sustain: &mut f32, release_ms: &mut f32) {
    let Some(obj) = value.and_then(Value::as_object) else { return; };
    if let Some(attack) = obj.get("attack").and_then(Value::as_f64) {
        *attack_ms = clamp(attack * 1000.0, ENVELOPE_MIN_MS, ENVELOPE_MAX_MS) as f32;
    }
    if let Some(decay) = obj.get("decay").and_then(Value::as_f64) {
        *decay_ms = clamp(decay * 1000.0, ENVELOPE_MIN_MS, ENVELOPE_MAX_MS) as f32;
    }
    if let Some(sustain_value) = obj.get("sustain").and_then(Value::as_f64) {
        *sustain = clamp(sustain_value, 0.0, 1.0) as f32;
    }
    if let Some(release) = obj.get("release").and_then(Value::as_f64) {
        *release_ms = clamp(release * 1000.0, ENVELOPE_MIN_MS, ENVELOPE_MAX_MS) as f32;
    }
}

fn apply_bool_number_effect(obj: &Map<String, Value>, enabled: &mut u8, key: &str) {
    if let Some(value) = obj.get(key).and_then(Value::as_bool) {
        *enabled = if value { 1 } else { 0 };
    }
}

fn apply_number(obj: &Map<String, Value>, target: &mut f32, key: &str, min: f64, max: f64) {
    if let Some(value) = obj.get(key).and_then(Value::as_f64) {
        *target = clamp(value, min, max) as f32;
    }
}

fn clamp(value: f64, min: f64, max: f64) -> f64 {
    value.max(min).min(max)
}

fn clamp_i8(value: i64, min: i64, max: i64) -> i8 {
    clamp(value as f64, min as f64, max as f64) as i8
}

fn read_c_string<const N: usize>(bytes: &[c_char; N]) -> String {
    let len = bytes.iter().position(|&b| b == 0).unwrap_or(N);
    let raw = bytes[..len].iter().map(|&b| b as u8).collect::<Vec<u8>>();
    String::from_utf8_lossy(&raw).to_string()
}

fn write_c_string<const N: usize>(bytes: &mut [c_char; N], value: &str) {
    for byte in bytes.iter_mut() {
        *byte = 0;
    }
    let raw = value.as_bytes();
    let max_len = N.saturating_sub(1).min(raw.len());
    for (index, byte) in raw.iter().take(max_len).enumerate() {
        bytes[index] = *byte as c_char;
    }
}

fn waveform_name(value: u8) -> &'static str {
    match value {
        SQR => "square",
        SIN => "sine",
        _ => "saw",
    }
}

fn waveform_from_str(value: &str) -> u8 {
    match value {
        "square" => SQR,
        "sine" => SIN,
        _ => SAW,
    }
}

fn lfo_waveform_name(value: u8) -> &'static str {
    match value {
        LFO_TRI => "tri",
        LFO_SAW => "saw",
        LFO_SQR => "square",
        _ => "sine",
    }
}

fn lfo_waveform_from_str(value: &str) -> u8 {
    match value {
        "tri" => LFO_TRI,
        "saw" => LFO_SAW,
        "square" => LFO_SQR,
        _ => LFO_SIN,
    }
}

fn glide_mode_name(value: u8) -> &'static str {
    match value {
        GLIDE_LEGATO => "legato",
        GLIDE_ALWAYS => "always",
        _ => "off",
    }
}

fn glide_mode_from_str(value: &str) -> u8 {
    match value {
        "legato" => GLIDE_LEGATO,
        "always" => GLIDE_ALWAYS,
        _ => GLIDE_OFF,
    }
}

fn mod_source_name(value: u8) -> &'static str {
    match value {
        MOD_PITCH => "pitch",
        MOD_VELOCITY => "velocity",
        MOD_AFTERTOUCH => "aftertouch",
        _ => "lfo",
    }
}

fn mod_source_from_str(value: Option<&str>) -> u8 {
    match value.unwrap_or("lfo") {
        "pitch" => MOD_PITCH,
        "velocity" => MOD_VELOCITY,
        "aftertouch" => MOD_AFTERTOUCH,
        _ => MOD_LFO,
    }
}

fn mod_target_name(value: u8) -> &'static str {
    match value {
        MOD_FILTER_RESONANCE => "filter_resonance",
        MOD_OSC_PITCH => "osc_pitch",
        MOD_OSC_GAIN => "osc_gain",
        MOD_AMP_LEVEL => "amp_level",
        MOD_UNISON_DETUNE => "unison_detune",
        MOD_ENV_ATTACK => "env_attack",
        MOD_ENV_DECAY => "env_decay",
        MOD_ENV_SUSTAIN => "env_sustain",
        MOD_ENV_RELEASE => "env_release",
        MOD_OSC1_PITCH => "osc1_pitch",
        MOD_OSC2_PITCH => "osc2_pitch",
        MOD_OSC3_PITCH => "osc3_pitch",
        MOD_OSC1_GAIN => "osc1_gain",
        MOD_OSC2_GAIN => "osc2_gain",
        MOD_OSC3_GAIN => "osc3_gain",
        MOD_FILTER_ENV_ATTACK => "filter_env_attack",
        MOD_FILTER_ENV_DECAY => "filter_env_decay",
        MOD_FILTER_ENV_SUSTAIN => "filter_env_sustain",
        MOD_FILTER_ENV_RELEASE => "filter_env_release",
        MOD_AMP_ENV_ATTACK => "amp_env_attack",
        MOD_AMP_ENV_DECAY => "amp_env_decay",
        MOD_AMP_ENV_SUSTAIN => "amp_env_sustain",
        MOD_AMP_ENV_RELEASE => "amp_env_release",
        _ => "filter_cutoff",
    }
}

fn mod_target_from_str(value: Option<&str>) -> u8 {
    match value.unwrap_or("filter_cutoff") {
        "filter_resonance" => MOD_FILTER_RESONANCE,
        "osc_pitch" => MOD_OSC_PITCH,
        "osc_gain" => MOD_OSC_GAIN,
        "amp_level" => MOD_AMP_LEVEL,
        "unison_detune" => MOD_UNISON_DETUNE,
        "env_attack" => MOD_ENV_ATTACK,
        "env_decay" => MOD_ENV_DECAY,
        "env_sustain" => MOD_ENV_SUSTAIN,
        "env_release" => MOD_ENV_RELEASE,
        "osc1_pitch" => MOD_OSC1_PITCH,
        "osc2_pitch" => MOD_OSC2_PITCH,
        "osc3_pitch" => MOD_OSC3_PITCH,
        "osc1_gain" => MOD_OSC1_GAIN,
        "osc2_gain" => MOD_OSC2_GAIN,
        "osc3_gain" => MOD_OSC3_GAIN,
        "filter_env_attack" => MOD_FILTER_ENV_ATTACK,
        "filter_env_decay" => MOD_FILTER_ENV_DECAY,
        "filter_env_sustain" => MOD_FILTER_ENV_SUSTAIN,
        "filter_env_release" => MOD_FILTER_ENV_RELEASE,
        "amp_env_attack" => MOD_AMP_ENV_ATTACK,
        "amp_env_decay" => MOD_AMP_ENV_DECAY,
        "amp_env_sustain" => MOD_AMP_ENV_SUSTAIN,
        "amp_env_release" => MOD_AMP_ENV_RELEASE,
        _ => MOD_FILTER_CUTOFF,
    }
}

fn c_string(value: &str) -> Result<CString, IpcError> {
    CString::new(value).map_err(|_| IpcError::InvalidState("invalid c string"))
}

fn last_os_error(op: &'static str) -> IpcError {
    let error = std::io::Error::last_os_error();
    if error.kind() == std::io::ErrorKind::NotFound {
        IpcError::Unavailable
    } else {
        IpcError::Os(op, error)
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use axum::http::Request;
    use http_body_util::BodyExt;
    use tempfile::TempDir;
    use tower::ServiceExt;
    use std::sync::{Mutex, OnceLock};

    fn test_guard() -> std::sync::MutexGuard<'static, ()> {
        static LOCK: OnceLock<Mutex<()>> = OnceLock::new();
        LOCK.get_or_init(|| Mutex::new(())).lock().unwrap()
    }

    struct TestEnv {
        temp_dir: TempDir,
        command_queue: mqd_t,
        event_queue: mqd_t,
        semaphore: *mut libc::sem_t,
    }

    impl TestEnv {
        fn new() -> Self {
            unsafe {
                libc::mq_unlink(CString::new(BASS_SYNTH_COMMAND_QUEUE_NAME).unwrap().as_ptr());
                libc::mq_unlink(CString::new(BASS_SYNTH_EVENT_QUEUE_NAME).unwrap().as_ptr());
                libc::shm_unlink(CString::new(BASS_SYNTH_STATE_SHM_OBJECT_NAME).unwrap().as_ptr());
                libc::sem_unlink(CString::new(BASS_SYNTH_STATE_SEMAPHORE_NAME).unwrap().as_ptr());
            }

            let temp_dir = TempDir::new().unwrap();
            std::fs::write(temp_dir.path().join("index.html"), "<html>ok</html>").unwrap();

            let shm_name = CString::new(BASS_SYNTH_STATE_SHM_OBJECT_NAME).unwrap();
            let sem_name = CString::new(BASS_SYNTH_STATE_SEMAPHORE_NAME).unwrap();
            let cmd_name = CString::new(BASS_SYNTH_COMMAND_QUEUE_NAME).unwrap();
            let evt_name = CString::new(BASS_SYNTH_EVENT_QUEUE_NAME).unwrap();

            unsafe {
                let shm_fd = libc::shm_open(shm_name.as_ptr(), libc::O_CREAT | libc::O_RDWR, 0o600);
                assert!(shm_fd >= 0);
                assert_eq!(libc::ftruncate(shm_fd, std::mem::size_of::<BassSynthSharedRegion>() as i64), 0);
                let mapping = libc::mmap(
                    ptr::null_mut(),
                    std::mem::size_of::<BassSynthSharedRegion>(),
                    libc::PROT_READ | libc::PROT_WRITE,
                    libc::MAP_SHARED,
                    shm_fd,
                    0,
                );
                assert_ne!(mapping, libc::MAP_FAILED);
                let region = &mut *mapping.cast::<BassSynthSharedRegion>();
                ptr::write_bytes(region as *mut BassSynthSharedRegion, 0, 1);
                region.header.magic = BASS_SYNTH_SHM_ABI_MAGIC as u32;
                region.header.abi_version = BASS_SYNTH_SHM_ABI_VERSION as u16;
                region.header.region_size = std::mem::size_of::<BassSynthSharedRegion>() as u32;
                region.header.owner_epoch = 1;
                region.state.current_slot = 0;
                region.patch_bank.count = 1;
                region.patch_bank.current_slot = 0;
                write_c_string(&mut region.config.midi_port, "hw:1,0,0");
                write_c_string(&mut region.config.patches_dir, "/tmp/patches");
                write_c_string(&mut region.patch_bank.patches[0].name, "Init");
                region.patch_bank.patches[0].osc1_gain = 1.0;
                region.patch_bank.patches[0].amp_gain = 0.8;
                region.patch_bank.patches[0].filter_cutoff = 2000.0;
                region.patch_bank.patches[0].filter_mode = LP;
                region.patch_bank.patches[0].glide_mode = GLIDE_OFF;
                region.patch_bank.patches[0].lfo.waveform = LFO_SIN;
                region.patch_bank.patches[0].effects.compressor.attack = COMPRESSOR_MIN_TIME_SECONDS as f32;
                region.patch_bank.patches[0].effects.compressor.release = 0.1;
                assert_eq!(libc::munmap(mapping, std::mem::size_of::<BassSynthSharedRegion>()), 0);
                assert_eq!(libc::close(shm_fd), 0);

                let semaphore = libc::sem_open(sem_name.as_ptr(), libc::O_CREAT, 0o600, 0);
                assert_ne!(semaphore, libc::SEM_FAILED);

                let mut command_attr: libc::mq_attr = std::mem::zeroed();
                command_attr.mq_maxmsg = 8;
                command_attr.mq_msgsize = std::mem::size_of::<BassSynthCommandMessage>() as _;
                let command_queue = libc::mq_open(cmd_name.as_ptr(), libc::O_CREAT | libc::O_RDWR | libc::O_NONBLOCK, 0o600, &command_attr);
                assert_ne!(command_queue, -1);

                let mut event_attr: libc::mq_attr = std::mem::zeroed();
                event_attr.mq_maxmsg = 8;
                event_attr.mq_msgsize = std::mem::size_of::<BassSynthEventMessage>() as _;
                let event_queue = libc::mq_open(evt_name.as_ptr(), libc::O_CREAT | libc::O_RDWR | libc::O_NONBLOCK, 0o600, &event_attr);
                assert_ne!(event_queue, -1);

                Self { temp_dir, command_queue, event_queue, semaphore }
            }
        }

        fn app(&self) -> Router {
            build_router(AppState::new(self.temp_dir.path().to_path_buf()))
        }

        fn recv_command(&self) -> BassSynthCommandMessage {
            unsafe {
                let mut message: BassSynthCommandMessage = std::mem::zeroed();
                let n = libc::mq_receive(
                    self.command_queue,
                    (&mut message as *mut BassSynthCommandMessage).cast::<c_char>(),
                    std::mem::size_of::<BassSynthCommandMessage>(),
                    ptr::null_mut(),
                );
                assert_eq!(n as usize, std::mem::size_of::<BassSynthCommandMessage>());
                message
            }
        }
    }

    impl Drop for TestEnv {
        fn drop(&mut self) {
            unsafe {
                libc::mq_close(self.command_queue);
                libc::mq_close(self.event_queue);
                libc::sem_close(self.semaphore);
                libc::mq_unlink(CString::new(BASS_SYNTH_COMMAND_QUEUE_NAME).unwrap().as_ptr());
                libc::mq_unlink(CString::new(BASS_SYNTH_EVENT_QUEUE_NAME).unwrap().as_ptr());
                libc::shm_unlink(CString::new(BASS_SYNTH_STATE_SHM_OBJECT_NAME).unwrap().as_ptr());
                libc::sem_unlink(CString::new(BASS_SYNTH_STATE_SEMAPHORE_NAME).unwrap().as_ptr());
            }
        }
    }

    #[tokio::test]
    async fn serves_health() {
        let _guard = test_guard();
        let env = TestEnv::new();
        let response = env
            .app()
            .oneshot(Request::builder().uri("/health").method(Method::GET).body(Body::empty()).unwrap())
            .await
            .unwrap();
        assert_eq!(response.status(), StatusCode::OK);
        let body = response.into_body().collect().await.unwrap().to_bytes();
        assert_eq!(body, Bytes::from_static(br#"{"ok":true,"server":"bela"}"#));
    }
    #[test]
    fn ipc_helpers_work_in_test_env() {
        let _guard = test_guard();
        let _env = TestEnv::new();
        let ipc = Ipc::new();
        assert!(ipc.post_state_signal().is_ok());
        assert!(ipc.send_command(BASS_SYNTH_COMMAND_APPLY_SHARED_STATE as u16, 0, 0).is_ok());
    }

    #[tokio::test]
    async fn serves_static_root() {
        let _guard = test_guard();
        let env = TestEnv::new();
        let response = env
            .app()
            .oneshot(Request::builder().uri("/").method(Method::GET).body(Body::empty()).unwrap())
            .await
            .unwrap();
        assert_eq!(response.status(), StatusCode::OK);
        let body = response.into_body().collect().await.unwrap().to_bytes();
        assert_eq!(body, Bytes::from_static(b"<html>ok</html>"));
    }

    #[tokio::test]
    async fn patch_parameters_updates_shm_and_sends_command() {
        let _guard = test_guard();
        let env = TestEnv::new();
        let direct = Ipc::new().update_current_patch(&serde_json::from_str::<Value>(r#"{"amp":{"level":0.5}}"#).unwrap());
        assert!(direct.is_ok());
        let response = env
            .app()
            .oneshot(
                Request::builder()
                    .uri("/api/parameters")
                    .method(Method::PATCH)
                    .header(CONTENT_TYPE, "application/json")
                    .body(Body::from(r#"{"amp":{"level":0.5}}"#))
                    .unwrap(),
            )
            .await
            .unwrap();
        assert_eq!(response.status(), StatusCode::OK);

        let command = env.recv_command();
        assert_eq!(command.command_type as u64, BASS_SYNTH_COMMAND_APPLY_SHARED_STATE);
        assert_eq!(command.flags as u64, BASS_SYNTH_COMMAND_FLAG_PATCH_BANK_UPDATED | BASS_SYNTH_COMMAND_FLAG_CURRENT_PATCH_ACTIVE);

        let snapshot = Ipc::new().snapshot().unwrap();
        assert!((snapshot.patch_bank.patches[0].amp_gain - 0.5).abs() < f32::EPSILON);
    }

    #[tokio::test]
    async fn patch_slot_put_keeps_background_slot_dormant() {
        let _guard = test_guard();
        let env = TestEnv::new();
        let response = env
            .app()
            .oneshot(
                Request::builder()
                    .uri("/api/patches/1")
                    .method(Method::PUT)
                    .header(CONTENT_TYPE, "application/json")
                    .body(Body::from(r#"{"name":"Background","amp":{"level":0.25}}"#))
                    .unwrap(),
            )
            .await
            .unwrap();
        assert_eq!(response.status(), StatusCode::OK);

        let command = env.recv_command();
        assert_eq!(command.command_type as u64, BASS_SYNTH_COMMAND_APPLY_SHARED_STATE);
        assert_eq!(command.flags as u64, BASS_SYNTH_COMMAND_FLAG_PATCH_BANK_UPDATED);
        assert_eq!(command.slot, 1);

        let snapshot = Ipc::new().snapshot().unwrap();
        assert_eq!(snapshot.state.current_slot, 0);
        assert_eq!(snapshot.state.current_patch_sequence, 0);
        assert_eq!(read_c_string(&snapshot.patch_bank.patches[1].name), "Background");
        assert!((snapshot.patch_bank.patches[1].amp_gain - 0.25).abs() < f32::EPSILON);
    }

    #[test]
    fn rejects_invalid_static_paths() {
        let _guard = test_guard();
        let root = Path::new("/tmp/webapp");
        assert!(resolve_static_path(root, "/foo/../bar").is_none());
        assert!(resolve_static_path(root, "/foo/").is_none());
        assert!(resolve_static_path(root, "/foo\\bar").is_none());
    }
}
