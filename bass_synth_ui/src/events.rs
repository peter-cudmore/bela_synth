use std::time::Duration;

use serde_json::json;

use crate::abi::*;
use crate::patch_json::patch_to_value;
use crate::web::{AppState, SseFrame};

const POLL_INTERVAL: Duration = Duration::from_millis(25);

pub(crate) async fn event_poller(state: AppState) {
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
