# TODO

## 1. Freeze the existing API and runtime contract
- [x] Inventory every current HTTP endpoint, request body, response body, status code, and SSE event emitted by `src/server.cpp`.
  - Shared `Patch` JSON shape for request/response bodies: `{name, oscillators[3], unison, filter{mode, cutoff, resonance, env{attack,decay,sustain,release}, envAmount}, amp{level, env}, glide{time, mode}, mono{envelope_legato}, effects{distortion, chorus, phaser, compressor, delay}, lfo{waveform, rate_hz, sync, retrigger}, mod_matrix[{source,target,amount}]}`. `PUT /api/patches/{id}` and `PATCH /api/parameters` both accept partial patch objects because `json_to_patch()` overlays only provided fields onto the current stored patch.
  - Common API behavior: `OPTIONS` returns `204` with empty body and CORS headers; unknown `/api/*` paths return `404` with empty body; wrong methods on known API paths return `405` with empty body; bad patch ids return `400 {"error":"invalid id"}`; malformed JSON on patch/config writes returns `400 {"error":"invalid json"}`; handler allocation/serialization failures return `500` with empty body.
  - `GET /health` -> `200 {"ok":true,"server":"bela"}`.
  - `GET /api/patches` -> `200` array of `{id:number,name:string|null,occupied:boolean}` for all `MAX_PATCHES` slots.
  - `GET /api/patches/{id}` -> `200 Patch`.
  - `PUT /api/patches/{id}` with partial/full `Patch` body -> `200 {"ok":true}` and also makes `{id}` the current slot before sending a patch-load message to audio.
  - `DELETE /api/patches/{id}` -> `200 {"ok":true}` after resetting the slot to default patch data and blank name.
  - `POST /api/patches/{id}/load` -> `200 Patch` for the loaded slot and also makes `{id}` current before sending a patch-load message to audio.
  - `GET /api/current-slot` -> `200 {"slot":number}`.
  - `GET /api/parameters` -> `200 Patch` for the current slot.
  - `PATCH /api/parameters` with partial/full `Patch` body -> `200 Patch` for the updated current slot after computing and sending RT deltas.
  - `GET /api/config` -> `200 {"midi_port":string,"patches_dir":string}`.
  - `PUT /api/config` with partial `{midi_port?:string, patches_dir?:string}` -> `200 {"ok":true}` after mutating in-memory config and calling `config_save()`.
  - `GET /api/midi-ports` -> `200` array of `{id:string,name:string}` discovered from `/dev/snd/midiC*D*`.
  - `GET /api/events` -> `200 text/event-stream` with initial `: connected` comment, periodic `: keepalive` comments, `patch_change` events carrying `{"slot":number,"patch":Patch}`, and `params_change` events carrying `Patch`; returns `503` with empty body instead if shutdown has begun.
- [x] Record the static-file serving behavior the webapp currently depends on.
  - Static root is hard-coded to `/root/bass_synth/webapp`; `/` serves `/root/bass_synth/webapp/index.html`.
  - Non-API, non-`/health` requests are treated as static files. Only `GET` and `HEAD` are allowed; other methods return `405` with empty body and no CORS headers.
  - Path resolution is direct file lookup under the static root with no SPA fallback beyond `/ -> index.html`. Missing files, directory requests, empty path segments, trailing slashes, `.`/`..`, and backslashes all return `404`.
  - Content types are extension-based only: `.html`, `.js`, `.css`, `.json`, `.svg`, `.png`, `.ico`; everything else is served as `application/octet-stream`.
  - The current Vite app uses root-relative asset URLs and `/api` requests (`BASE = '/api'`, `EventSource('/api/events')`, no custom Vite `base`), so Rust static serving must preserve root hosting rather than mounting the app under a subpath.
- [x] Identify all non-HTTP responsibilities currently hidden inside `server.cpp` (patch mutation, config writes, MIDI port discovery, SSE fanout, pipe draining).
  - Patch-bank mutation and persistence decisions are embedded in route handlers: `PUT /api/patches/{id}` overwrites a bank slot, saves it to disk, changes `current_patch_id`, updates `bank->current`, and triggers `send_patch_load()`.
  - Slot lifecycle is embedded there too: `DELETE /api/patches/{id}` reinitializes slot data, and `POST /api/patches/{id}/load` changes current-slot authority and tells audio to load the slot.
  - Current-patch mutation logic is embedded in `PATCH /api/parameters`: it computes/sends RT deltas with `send_patch_delta()` and then mutates the mirrored current patch in the bank.
  - Config ownership is embedded in `PUT /api/config`: it mutates in-memory config and persists it immediately with `config_save(CONFIG_PATH)`.
  - MIDI port discovery is embedded in `GET /api/midi-ports`: it scans `/dev/snd/midiC*D*`, reads `/proc/asound/card*/id`, and formats UI labels.
  - SSE state management is embedded here: client registry, per-client buffering/backpressure cap, suspend/resume, shutdown, initial `: connected`, and periodic `: keepalive`.
  - UI-event fanout is embedded here: `broadcast_pipe_message()` translates `from_audio_thread` messages into either `patch_change` or `params_change` SSE frames.
  - The server also owns a writable mirror of runtime-visible patch state: `apply_message_to_patch()` mutates the current slot copy so outgoing SSE reflects RT/MIDI-originated changes.
  - The process loop couples HTTP polling and synth-event draining: `run_server()` drives libmicrohttpd, drains `from_audio_thread`, pumps SSE delivery, and handles shutdown sequencing.
- [x] Define the clean-cutover target: `bass_synth` owns audio + patch-bank persistence + IPC only; Rust owns HTTP/SSE/static serving only.
  - `bass_synth` keeps ownership of: startup/shutdown load/save for patch bank + config, current-slot validation/application, RT-safe message delivery into the audio thread, reconciliation of RT/MIDI-originated state changes, and all shared-memory/message-queue/semaphore endpoints exposed to the Rust process.
  - Rust takes ownership of: REST routing, SSE client fanout, static asset serving, request validation/error mapping, and non-RT UI-facing discovery endpoints such as MIDI-port listing.
  - The boundary is clean cutover, not a long-lived dual path: once Rust is in place, `server.cpp`/`libmicrohttpd`/static-file serving/SSE connection management disappear from the C++ runtime.
  - Rust reads canonical UI state from shared memory, sends control intents to C++ over IPC, and rebuilds the existing HTTP/SSE contract without C++ directly serving sockets to browsers.

## 2. Extract the shared-memory ABI for production state
- [x] Replace the test-only SHM protocol with a production C ABI header/module.
  - Existing test-only SHM stack lives in `src/shm_protocol.h` (single 128-byte `ShmTestPayload` record), `src/shm_test.cpp`/`src/shm_test.h` (C++ owner/reader behind `TEST_SHM`), and `tools/shm_writer` (Rust writer that codegens constants from the header).
  - Build/runtime cutover is currently compile-time, not production-grade: `main.cpp` swaps `server.cpp` for `shm_test.cpp` under `TEST_SHM`, and `CMakeLists.txt` selects the alternate runtime source the same way.
  - There is also an older abandoned attempt in `src/patch_bank.cpp` / `src/patch_bank.h`: commented-out `shm_open`/`mmap` wiring around `PatchBank`, with the live code falling back to `new PatchBank()`.
  - The source-of-truth ABI now lives in `include/shm_abi.h`: it defines the shared magic/version/object names plus explicit `BassSynthShmHeader`, `BassSynthShmTimestamps`, and `BassSynthBootstrapTextPayload` layouts with fixed offsets and size assertions.
  - C++ and Rust bootstrap consumers now read `include/shm_abi.h` directly (or generated constants derived from it), and `src/shm_protocol.h` no longer carries test-only alias names.
- [x] Define the shared-memory layout for the full `PatchBank` as the primary editable store used by Rust.
- [x] Add explicit versioning, names, alignment, size assertions, and sequence-counter fields for the shared-memory contract.
- [x] Add shared-memory state for config, current-slot/result state, and any minimal server-visible status Rust must read directly.
- [x] Keep Rust and C++ in sync for `Patch`, `PatchBank`, enums, and message IDs without duplicating fragile hand-written layouts.
- [x] Add C++ and Rust ABI/layout tests for every shared struct.
  - `include/shm_abi.h` now defines canonical C ABI structs for patch/config/bank/shared-state/command/event transport, with fixed names, versions, sizes, and sequence fields.
  - `tests/shm_abi_test.cpp` now asserts the ABI structs match the live C++ `Patch`, `PatchBank`, and `Config` layouts, while `tools/shm_writer` bindgen-generates Rust struct bindings from the same header and verifies the Rust-side layout contract.
  - `tools/shm_writer/build.rs` now also scrapes `include/messages.hpp` to generate Rust constants for synth enums and `synth_message_id(section, parameter)`, removing another hand-maintained cross-language copy.

## 3. Design the IPC topology around the clarified ownership model
- [x] Shared memory is the source of truth for the full patch bank and config; write that ownership model down explicitly.
- [x] Rust rewrites full patch structs in shared memory; C++ never edits patch contents except to reflect RT/MIDI-originated changes to the current patch.
- [x] Rust -> C++ uses a POSIX message queue for commands plus semaphore wakeup for shared-memory state changes.
- [x] C++ -> Rust uses a separate POSIX message queue for UI-visible events.
- [x] Use a shared-memory global sequence counter plus semaphore wakeup for Rust -> C++ patch/config modification notification.
- [x] Define exactly which shared-memory fields Rust updates before incrementing the sequence counter and posting the semaphore.
- [x] Define restart/reconnect rules for every object: who creates, who unlinks, and how either side detects stale peers.

## 4. Define the Rust -> C++ command protocol
- [x] Define message types for load-slot request, delete-slot request, config/apply requests, and any lifecycle commands still needed.
- [x] Keep current-slot authority on the C++ side: Rust requests a slot change; C++ validates, applies, and publishes the resulting current slot.
- [x] Make non-current-slot edits passive: if Rust edits a non-current slot in shared memory, C++ does nothing until that slot is later loaded.
- [x] Make current-patch edits active: if Rust edits the current slot and signals an update, C++ reloads/applies that patch to the running synth.
- [x] Specify how C++ distinguishes "current patch changed" from "only background slots changed" when the shared-memory metadata only exposes a global sequence counter.
- [x] Define what happens when a MIDI program change races with Rust edits; current decision: program change wins immediately and Rust must reconcile.

## 5. Define the C++ -> Rust event protocol
- [x] Define event types for program/load-slot changes and current-patch parameter changes originating from RT/MIDI activity.
- [x] Exclude non-essential traffic from the first cut; current scope is not "all MIDI", only UI-visible state changes.
- [x] Guarantee that program/load-slot changes are never dropped.
- [x] Allow newest non-critical events to drop when the queue is full.
- [x] Reserve queue capacity or use priority lanes so critical program-change events survive overflow.
- [x] Define event payloads so the Rust SSE layer can rebuild the current webapp behavior without polling.
  - `include/shm_abi.h` now documents the ownership model, semaphore/queue topology, restart detection via `owner_epoch`, and the write-order contract for Rust shared-memory updates.
  - `BassSynthCommandMessage` now defines the first-cut Rust -> C++ control plane (`APPLY_SHARED_STATE`, `LOAD_SLOT`, `DELETE_SLOT`, `SHUTDOWN`) plus flags for patch-bank/config writes and active current-patch application.
  - `BassSynthEventMessage` now defines the first-cut C++ -> Rust event plane (`CURRENT_SLOT_CHANGED`, `CURRENT_PATCH_CHANGED`) with critical-vs-normal queue priorities so slot changes survive overflow and parameter-only updates remain best-effort.

## 6. Refactor C++ patch-bank ownership around shared memory
- [x] Replace the heap-backed `PatchBankManager` with POSIX shared-memory ownership for the entire patch bank.
- [x] Load the full patch bank from disk during C++ startup before audio starts.
- [x] Save the full patch bank back to disk during orderly C++ shutdown.
- [x] Persist and restore the current slot consistently.
- [x] Move config into shared memory as well; Rust writes config shared memory, C++ observes it and persists it.
- [x] Make startup/shutdown semantics explicit when patch-bank load/save or config persistence fails.
- [x] Remove the old commented-out shared-memory prototype code once the real implementation lands.

## 7. Separate C++ application logic from the old HTTP server
- [x] Extract reusable non-HTTP operations out of `server.cpp` (apply current-slot patch, load slot, delete slot, reconcile config, publish outbound events).
- [x] Ensure those operations still tell the RT audio thread the truth via existing RT-safe message paths.
- [x] Ensure RT/MIDI-originated changes update the shared current patch and publish outbound events for Rust.
- [x] Replace SSE-specific fanout code with message-queue event publication.
- [x] Rename/generalize `server_init/run_server/stop_server` so `main.cpp` no longer treats the C++ web server as the runtime owner.
- [x] Remove `libmicrohttpd` coupling from code that should remain after the migration.

## 8. Build the Rust IPC runtime
- [x] Replace the toy `shm_writer` crate with the real Rust control/web process.
- [x] Implement shared-memory mapping for patch bank, config, current-slot/result state, and sequence counters.
- [x] Implement the Rust -> C++ POSIX message queue client for control commands.
- [x] Implement the C++ -> Rust POSIX message queue listener for outbound events.
- [x] Implement Rust-side reconciliation when the current slot changes externally due to MIDI/program changes.
- [x] Ensure Rust writes complete patch/config structs before bumping the sequence counter and posting the semaphore.
- [x] Add graceful handling for C++ restart, Rust restart, stale SHM objects, and stale queue endpoints.

## 9. Rebuild the web server in Rust with axum/tokio
- [x] Create an `axum` application state object that wraps shared-memory views, MQ clients, and SSE fanout.
- [x] Reimplement the existing REST API with response compatibility for the current webapp.
- [x] Reimplement the SSE endpoint using `axum::response::sse` and keepalive frames.
- [x] Serve the static webapp assets from Rust.
- [x] Reimplement health/config/MIDI-port endpoints.
- [x] Make config edits write shared memory on the Rust side, with C++ observing and persisting them.

## 10. Preserve RT-thread and ownership invariants
- [x] Keep all blocking/shared-memory/semaphore/message-queue work off the Bela RT audio callback.
- [x] Ensure the RT audio thread remains the sole writer of synth runtime state.
- [x] Audit every new C++ IPC touchpoint for blocking behavior, heap allocation, and syscall placement.
- [x] Audit the queue-overflow path so non-critical drops never hide program changes.
- [x] Make sure Rust-side concurrency does not hold async locks across unrelated awaits.
  - `src/patch_bank.cpp`, `src/runtime.cpp`, and `src/main.cpp` now make the shared region/config authoritative in non-RT code, persist runtime config/current-slot at startup+shutdown, and keep all POSIX IPC on the non-RT runtime thread.
  - `src/kernel/rt_main.cpp` now seeds the synth from shared patch-bank state before audio starts; the RT audio callback still only drains `MidiInterface::queue` and `to_audio_thread`.
  - `tools/shm_writer/src/main.rs` is now an axum/tokio server that snapshots shared memory per request, writes full patch/config structs before bumping sequences and posting the semaphore, sends MQ commands for active control actions, and fans out SSE from MQ-delivered UI events.

## 11. Update build, deploy, and process model
- [x] Replace the temporary Rust writer build target with the real Rust server binary in the deploy flow.
- [x] Deploy the Rust server beside `bass_synth` and stop deploying the old C++ HTTP server path once cutover is complete.
- [x] Decide how the two binaries are started together on target during development and on reboot.
- [x] Add explicit build toggles only if they are truly needed during the migration; prefer a clean cutover over long-lived dual paths.

## 12. Verification and cleanup
- [x] Add C++ tests for shared-memory patch-bank lifecycle, config lifecycle, and persistence behavior.
- [x] Add Rust tests for ABI/layout compatibility, MQ framing, queue-overflow policy, and HTTP route behavior.
- [x] Add an on-target end-to-end verification script: start C++, start Rust, edit the current patch from HTTP, edit a background slot from HTTP, trigger MIDI/program changes, observe Rust reconciliation, restart either side, confirm recovery.
- [ ] Confirm that non-current-slot edits stay dormant until loaded.
- [ ] Confirm that current-patch edits apply after Rust updates shared memory, bumps the sequence counter, and posts the semaphore.
- [ ] Confirm that patch-bank edits survive C++ restart because startup reloads and shutdown saves the full bank.
- [x] Remove `libmicrohttpd`/C++ SSE code and delete obsolete deployment/build plumbing after parity is proven.
- [x] Remove the temporary shared-memory test harness and rename production modules/protocols accordingly.
  - `tools/verify_bass_synth_stack.sh` now drives the target-side check sequence against `http://127.0.0.1:8080`: current-patch HTTP edit, dormant background-slot edit, Rust restart recovery, C++ restart recovery, and MIDI program-change reconciliation via `amidi`.
  - Local host verification covers the shared-state C++ test binary and Rust HTTP/MQ tests, but the Bela-target Rust cross-link is still blocked by a sysroot/toolchain ABI mismatch (`__libc_csu_init`, `__aeabi_read_tp`, `stat64`/`fstat64`) after fixing the earlier unversioned `librt`/`libdl` resolution issue.
  - `tests/shared_state_test.cpp` now covers shared-memory manager lifecycle, config/current-slot persistence, and sequence/semaphore behavior using a host-built test binary with patch I/O stubs.
  - `tools/shm_writer/src/main.rs` tests now cover ABI helpers, MQ command framing, static route behavior, and `/api/parameters` command emission against temporary SHM/MQ fixtures.
