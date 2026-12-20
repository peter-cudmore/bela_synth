# CLAUDE.md

Repository guidance for Claude Code.

## Build

Build inside WSL only; the cross-compiler and Bela sysroot are WSL-only.

```bash
cd /mnt/c/projects/bass_synth
cmake -B build -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCMAKE_TOOLCHAIN_FILE=cmake/bela-toolchain.cmake
cmake --build build -j 4
```

## Webapp

```bash
cd webapp && pnpm install   # first time
pnpm run build              # production build
pnpm run dev                # dev server at :5173, proxies API to 192.168.1.21:8080
```

## Deploy

Use the `/deploy` skill for guided deployment, or run `uv run deploy.py --bela-host 192.168.1.21` from the repo root to build and deploy the synth binary, support services, overlay, and webapp to Bela.

## ST7796S / FT6336U pinout

BeagleBone Black header mapping for the current display/touch integration attempt:

### P8
- `P8.13` — `LCD_BL`
- `P8.17` — `LCD_CS`
- `P8.19` — `LCD_DC`
- `P8.14` — `SPI_MISO`
- `P8.35` — `SPI_MOSI`
- `P8.31` — `SD_CS`
- `P8.37` — `LCD_RST`
- `P8.36` — `SPI_SCL`
- `P8.40` — `TP_RST`

### P9
- `P9.11` — `TP_INT` (GPIO0_30; keep UART4 disabled)
- `P9.24` — `I2C_SCL`
- `P9.26` — `I2C_SDA`


## Concurrency model

Three contexts:
- **RT audio thread** (`src/kernel/`) — Bela `render()` callback. No blocking, heap allocation, or syscalls.
- **RT MIDI thread** (`src/midi_io.cpp`) — low-priority RT. Must not block.
- **Non-RT main/server thread** (`src/main.cpp`, `src/server.cpp`) — HTTP API, SSE, patch management.

Queues and pipes:
- `MidiInterface::queue` (`DataFifo`) carries MIDI-thread events into the RT audio render loop.
- `to_audio_thread` (`Pipe`) carries non-RT control messages into the RT audio thread.
- `from_audio_thread` (`Pipe`) carries RT/MIDI updates back to the server for SSE broadcast.

Invariant: the RT audio thread is the sole writer to synth state.

## Critical invariants

- `include/messages.hpp` defines `SynthMessage`, parameter enums, and `Patch`. `Patch` layout is binary-compatible (`PATCH_VERSION 3`); do not reorder fields.
- All code under `src/kernel/` runs in the Bela RT callback: no dynamic allocation, no recursion, no Linux/POSIX APIs, minimal C standard library only.
- Write kernel code C-style: fixed-size arrays, plain structs, free functions. Avoid STL heap allocators and never use Boost.

## Critical files

- `include/messages.hpp` — message types, enums, patch/config layout
- `src/kernel/synth.cpp` — RT audio engine, modulation, render loop
- `src/midi_io.cpp` — MIDI input and RT event forwarding
- `src/server.cpp` — HTTP endpoints and SSE
- `src/message_dispatch.cpp` — routes HTTP and MIDI parameter changes into RT-safe messaging

## Code style

C++14, 120-column limit. Format with `clang-format` (config at `.clang-format`).