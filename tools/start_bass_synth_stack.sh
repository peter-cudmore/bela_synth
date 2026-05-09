#!/bin/sh
set -eu

ROOT_DIR="/root/bass_synth"
APP_BIN="$ROOT_DIR/bass_synth"
SERVER_BIN="$ROOT_DIR/bass_synth_server"
APP_LOG="$ROOT_DIR/bass_synth.log"
SERVER_LOG="$ROOT_DIR/bass_synth_server.log"

if [ ! -x "$APP_BIN" ]; then
  echo "missing executable: $APP_BIN" >&2
  exit 1
fi
if [ ! -x "$SERVER_BIN" ]; then
  echo "missing executable: $SERVER_BIN" >&2
  exit 1
fi

cleanup() {
  if [ -n "${SERVER_PID:-}" ]; then
    kill "$SERVER_PID" 2>/dev/null || true
    wait "$SERVER_PID" 2>/dev/null || true
  fi
  if [ -n "${APP_PID:-}" ]; then
    kill "$APP_PID" 2>/dev/null || true
    wait "$APP_PID" 2>/dev/null || true
  fi
}

trap cleanup INT TERM EXIT

"$APP_BIN" >>"$APP_LOG" 2>&1 &
APP_PID=$!

sleep 1

"$SERVER_BIN" >>"$SERVER_LOG" 2>&1 &
SERVER_PID=$!

wait "$APP_PID"
APP_STATUS=$?

kill "$SERVER_PID" 2>/dev/null || true
wait "$SERVER_PID" 2>/dev/null || true

exit "$APP_STATUS"
