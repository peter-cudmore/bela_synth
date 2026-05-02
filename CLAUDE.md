# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Build

**Build commands must be run inside WSL** — the cross-compiler and Bela sysroot are WSL-only.

Prerequisites (WSL):
- `clang`/`clang++` cross-compiler
- Linaro ARM toolchain at `/usr/local/linaro/arm-bela-linux-gnueabihf`
- Bela root filesystem mounted at `/mnt/bela` (sysroot)

```bash
# Configure (run once, from WSL)
cd /mnt/c/projects/bass_synth
cmake -B build -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCMAKE_TOOLCHAIN_FILE=cmake/bela-toolchain.cmake

# Build
cmake --build build -j 4
```

**Webapp** (React/TypeScript, served from Bela at port 8080):

```bash
cd webapp && pnpm install   # first time
pnpm run build              # production build
pnpm run dev                # dev server at :5173, proxies API to 192.168.1.21:8080
```

## Deploy

Use the `/deploy` skill to build and deploy both the synth binary and webapp to Bela hardware at `192.168.1.21`.

## Architecture

The synth has three thread contexts:

- **RT audio thread** (`src/kernel/`) — Bela `render()` callback. Highest priority. **No blocking, no heap allocation, no syscalls.**
- **RT MIDI thread** (`src/midi_io.cpp`) — Bela's MIDI parser thread. **Low-priority RT.** May use `writeRt` on Pipes. Must not block.
- **Non-RT thread** (`src/server.cpp`, `src/main.cpp`) — HTTP REST server (port 8080), SSE push to webapp, patch management. Runs on the main thread under Xenomai 3; we must not spawn additional threads ourselves.
- **Pipes (RT → non-RT)** — `from_audio_thread` carries `SynthMessage`s from the MIDI and audio threads to the server for SSE broadcast. Written with `writeRt`; read with `readNonRt`.
- **DataFifo (non-RT/MIDI → RT audio)** — `MidiInterface::queue` carries `SynthMessage`s into the audio render loop. Written with `queue.send`; drained each render block.

### Key files

| File | Role |
|------|------|
| `include/messages.hpp` | `SynthMessage`, `Section`/`ParameterType` enums, `Patch` struct, all config structs |
| `src/kernel/synth.cpp` | RT audio engine — voice allocation, modulation, render loop |
| `src/kernel/rt_main.h` | `synth_engine_init/start/stop` — Bela lifecycle |
| `src/server.cpp` | HTTP endpoints + SSE; translates requests into `SynthMessage`s |
| `src/message_dispatch.cpp` | Routes inbound MIDI CCs and HTTP parameter writes to the RT queue |
| `src/patch.h/.cpp` | `Patch` struct load/save and `live_patch` management |
| `src/patch_bank.cpp` | 128-slot patch bank, disk persistence |
| `webapp/packages/webapp/` | React UI — controls map 1:1 to `Section`/`ParameterType` |
| `webapp/packages/types/` | Shared TypeScript types mirroring the C++ `Patch` struct |
| `webapp/packages/mock-server/` | Dev-mode Hono server mocking the C++ HTTP API |

### Message flow

```
MIDI hardware → midi_io → message_dispatch → DataFifo → RT render()
HTTP client   → server  → message_dispatch ↗
```

### Patch binary format

`Patch` struct layout is **binary-compatible** (PATCH_VERSION 3). Field order in `include/messages.hpp` must not be reordered — it maps directly to saved patch files.

## Kernel coding rules (`src/kernel/`)

The kernel runs inside the Bela RT callback. All code under `src/kernel/` must follow these rules without exception:

- **No dynamic allocation** — no `new`, `delete`, `malloc`, `free`, or heap-allocating containers (`std::vector`, `std::string`, etc.)
- **No recursion** — all call graphs must be statically bounded
- **No Linux libraries** — no syscalls, no POSIX APIs, no threading primitives
- **Minimal C standard library** — `<cmath>` intrinsics are acceptable; `<cstdio>`, `<iostream>` are not

Write kernel code C-style: fixed-size arrays, plain structs, free functions. Avoid STL; prefer hand-rolled equivalents with explicit allocation and control flow. Never use Boost.

## Signal path

```
MIDI ch1–4 → 4 voices → 3 oscs × 2 unison = 6 oscs/voice → SVF Filter → Amp ADSR
                                                                                   ↓
                                                                             Stereo mix
                                                                                   ↓
                                                Distortion → Chorus → Phaser → Compressor → Delay
```

4 MIDI channels map to 4 fixed voices (no voice stealing). Post-mix effects run once on the stereo bus.

## Code style

C++14, 120-column limit. Format with `clang-format` (config at `.clang-format`).
