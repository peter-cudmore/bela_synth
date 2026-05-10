use std::path::PathBuf;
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
use serde_json::{json, Value};
use tokio::sync::broadcast;

use crate::api::handle_api_request;
use crate::ipc::Ipc;
use crate::static_files::handle_static_request;

const SSE_KEEPALIVE_INTERVAL: Duration = Duration::from_secs(15);

#[derive(Clone)]
pub(crate) struct AppState {
    pub(crate) ipc: Ipc,
    pub(crate) static_root: PathBuf,
    pub(crate) sse_tx: broadcast::Sender<SseFrame>,
}

#[derive(Clone, Debug)]
pub(crate) struct SseFrame {
    pub(crate) event: &'static str,
    pub(crate) data: String,
}

impl AppState {
    pub(crate) fn new(static_root: PathBuf) -> Self {
        let (sse_tx, _) = broadcast::channel(256);
        Self {
            ipc: Ipc::new(),
            static_root,
            sse_tx,
        }
    }
}

pub(crate) fn build_router(state: AppState) -> Router {
    Router::new()
        .fallback(any(handle_request))
        .with_state(state)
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

pub(crate) fn sse_response(receiver: broadcast::Receiver<SseFrame>) -> Response<Body> {
    let stream = stream! {
        yield Ok::<Event, std::convert::Infallible>(Event::default().comment("connected"));
        let mut receiver = receiver;
        loop {
            match receiver.recv().await {
                Ok(frame) => {
                    yield Ok(Event::default().event(frame.event).data(frame.data));
                }
                Err(broadcast::error::RecvError::Lagged(_)) => continue,
                Err(broadcast::error::RecvError::Closed) => break,
            }
        }
    };

    Sse::new(stream)
        .keep_alive(
            KeepAlive::new()
                .interval(SSE_KEEPALIVE_INTERVAL)
                .text("keepalive"),
        )
        .into_response()
}

pub(crate) fn empty_response(status: StatusCode, cors: bool) -> Response<Body> {
    let mut response = Response::new(Body::empty());
    *response.status_mut() = status;
    if cors {
        add_cors_headers(response.headers_mut());
    }
    response
}

pub(crate) fn json_response(status: StatusCode, value: Value, cors: bool) -> Response<Body> {
    let mut response = Response::new(Body::from(value.to_string()));
    *response.status_mut() = status;
    response
        .headers_mut()
        .insert(CONTENT_TYPE, HeaderValue::from_static("application/json"));
    if cors {
        add_cors_headers(response.headers_mut());
    }
    response
}

pub(crate) fn json_error(status: StatusCode, error: &str) -> Response<Body> {
    json_response(status, json!({ "error": error }), true)
}

fn add_cors_headers(headers: &mut axum::http::HeaderMap) {
    headers.insert("Access-Control-Allow-Origin", HeaderValue::from_static("*"));
    headers.insert(
        "Access-Control-Allow-Methods",
        HeaderValue::from_static("GET, PUT, POST, PATCH, DELETE, OPTIONS"),
    );
    headers.insert(
        "Access-Control-Allow-Headers",
        HeaderValue::from_static("Content-Type"),
    );
}

#[cfg(test)]
mod tests {
    use axum::body::Body;
    use axum::body::Bytes;
    use axum::http::header::CONTENT_TYPE;
    use axum::http::Request;
    use axum::http::{Method, StatusCode};
    use http_body_util::BodyExt;
    use serde_json::Value;
    use tower::ServiceExt;

    use crate::abi::*;
    use crate::ipc::test_support::{test_guard, TestEnv};
    use crate::ipc::Ipc;
    use crate::patch_json::read_c_string;

    #[tokio::test]
    async fn serves_health() {
        let _guard = test_guard();
        let env = TestEnv::new();
        let response = env
            .app()
            .oneshot(
                Request::builder()
                    .uri("/health")
                    .method(Method::GET)
                    .body(Body::empty())
                    .unwrap(),
            )
            .await
            .unwrap();
        assert_eq!(response.status(), StatusCode::OK);
        let body = response.into_body().collect().await.unwrap().to_bytes();
        assert_eq!(body, Bytes::from_static(br#"{"ok":true,"server":"bela"}"#));
    }

    #[tokio::test]
    async fn serves_static_root() {
        let _guard = test_guard();
        let env = TestEnv::new();
        let response = env
            .app()
            .oneshot(
                Request::builder()
                    .uri("/")
                    .method(Method::GET)
                    .body(Body::empty())
                    .unwrap(),
            )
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
        let direct = Ipc::new().update_current_patch(
            &serde_json::from_str::<Value>(r#"{"amp":{"level":0.5}}"#).unwrap(),
        );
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
        assert_eq!(
            command.command_type as u64,
            BASS_SYNTH_COMMAND_APPLY_SHARED_STATE
        );
        assert_eq!(
            command.flags as u64,
            BASS_SYNTH_COMMAND_FLAG_PATCH_BANK_UPDATED
                | BASS_SYNTH_COMMAND_FLAG_CURRENT_PATCH_ACTIVE
        );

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
        assert_eq!(
            command.command_type as u64,
            BASS_SYNTH_COMMAND_APPLY_SHARED_STATE
        );
        assert_eq!(
            command.flags as u64,
            BASS_SYNTH_COMMAND_FLAG_PATCH_BANK_UPDATED
        );
        assert_eq!(command.slot, 1);

        let snapshot = Ipc::new().snapshot().unwrap();
        assert_eq!(snapshot.state.current_slot, 0);
        assert_eq!(snapshot.state.current_patch_sequence, 0);
        assert_eq!(
            read_c_string(&snapshot.patch_bank.patches[1].name),
            "Background"
        );
        assert!((snapshot.patch_bank.patches[1].amp_gain - 0.25).abs() < f32::EPSILON);
    }
}
