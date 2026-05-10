mod abi;
mod api;
mod events;
mod ipc;
mod patch_json;
mod static_files;
mod web;

use std::net::SocketAddr;
use std::path::PathBuf;

use events::event_poller;
use web::{build_router, AppState};

const STATIC_ROOT: &str = "/root/bass_synth/webapp";
const SERVER_PORT: u16 = 8080;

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
