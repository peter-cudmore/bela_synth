#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="${ROOT_DIR:-/root/bass_synth}"
SERVER_PORT="${SERVER_PORT:-8080}"
BASE_URL="http://127.0.0.1:${SERVER_PORT}"
MIDI_PORT="${MIDI_PORT:-${1:-}}"
VERIFY_MIDI_LOAD="${VERIFY_MIDI_LOAD:-0}"
WORK_DIR="$(mktemp -d /tmp/bass_synth_verify.XXXXXX)"
APP_LOG="$WORK_DIR/bass_synth.log"
SERVER_LOG="$WORK_DIR/bass_synth_server.log"
SSE_LOG="$WORK_DIR/events.log"
APP_PID=""
SERVER_PID=""
SSE_PID=""
SERVICE_WAS_ACTIVE=0

require_command() {
    command -v "$1" >/dev/null || {
        echo "error: required command '$1' was not found" >&2
        exit 1
    }
}

json_expr() {
    local json="$1"
    local expr="$2"
    python3 -c 'import json, sys; value = json.loads(sys.argv[1]); print(eval(sys.argv[2], {"__builtins__": {}}, {"value": value}))' "$json" "$expr"
}

json_transform_patch() {
    local json="$1"
    local name="$2"
    local level="$3"
    python3 -c 'import json, sys; value=json.loads(sys.argv[1]); value["name"]=sys.argv[2]; value.setdefault("amp", {})["level"]=float(sys.argv[3]); print(json.dumps(value))' "$json" "$name" "$level"
}
assert_json_number_close() {
    local json="$1"
    local expr="$2"
    local expected="$3"
    local label="$4"
    python3 -c 'import json, math, sys; value=json.loads(sys.argv[1]); actual=float(eval(sys.argv[2], {"__builtins__": {}}, {"value": value})); expected=float(sys.argv[3]); label=sys.argv[4]; tol=1e-5; 
if math.fabs(actual - expected) > tol:
    raise SystemExit("error: {} expected {} got {}".format(label, expected, actual))' "$json" "$expr" "$expected" "$label" || exit 1
}


request() {
    local method="$1"
    local path="$2"
    local body="${3:-}"
    local response_file="$WORK_DIR/response.json"
    local code
    if [[ -n "$body" ]]; then
        code=$(curl -sS -o "$response_file" -w '%{http_code}' -X "$method" -H 'Content-Type: application/json' --data "$body" "$BASE_URL$path")
    else
        code=$(curl -sS -o "$response_file" -w '%{http_code}' -X "$method" "$BASE_URL$path")
    fi
    RESPONSE_CODE="$code"
    RESPONSE_BODY="$(cat "$response_file")"
}

assert_status() {
    local expected="$1"
    if [[ "$RESPONSE_CODE" != "$expected" ]]; then
        echo "error: expected HTTP $expected, got $RESPONSE_CODE for response: $RESPONSE_BODY" >&2
        exit 1
    fi
}

wait_for_http_200() {
    local path="$1"
    local attempts="${2:-80}"
    local sleep_s="${3:-0.25}"
    local code
    for _ in $(seq 1 "$attempts"); do
        code=$(curl -sS -o /dev/null -w '%{http_code}' "$BASE_URL$path" || true)
        if [[ "$code" == "200" ]]; then
            return 0
        fi
        sleep "$sleep_s"
    done
    echo "error: timed out waiting for $path to return HTTP 200" >&2
    exit 1
}

wait_for_slot() {
    local expected="$1"
    for _ in $(seq 1 80); do
        request GET /api/current-slot
        if [[ "$RESPONSE_CODE" == "200" ]]; then
            local actual
            actual=$(json_expr "$RESPONSE_BODY" 'value["slot"]')
            if [[ "$actual" == "$expected" ]]; then
                return 0
            fi
        fi
        sleep 0.25
    done
    echo "error: timed out waiting for current slot $expected" >&2
    exit 1
}

wait_for_file_contains() {
    local needle="$1"
    local file="$2"
    for _ in $(seq 1 80); do
        if [[ -f "$file" ]] && grep -Fq "$needle" "$file"; then
            return 0
        fi
        sleep 0.25
    done
    echo "error: timed out waiting for '$needle' in $file" >&2
    exit 1
}

start_app() {
    "$ROOT_DIR/bass_synth" >>"$APP_LOG" 2>&1 &
    APP_PID=$!
}

start_server() {
    (
        cd "$ROOT_DIR"
        "$ROOT_DIR/bass_synth_server"
    ) >>"$SERVER_LOG" 2>&1 &
    SERVER_PID=$!
}

start_sse_capture() {
    : >"$SSE_LOG"
    curl -NsS "$BASE_URL/api/events" >"$SSE_LOG" 2>&1 &
    SSE_PID=$!
    wait_for_file_contains ': connected' "$SSE_LOG"
}

stop_pid() {
    local pid="$1"
    if [[ -n "$pid" ]] && kill -0 "$pid" 2>/dev/null; then
        kill "$pid"
        wait "$pid" || true
    fi
}

cleanup() {
    stop_pid "$SSE_PID"
    stop_pid "$SERVER_PID"
    stop_pid "$APP_PID"
    if [[ "$SERVICE_WAS_ACTIVE" == "1" ]] && command -v systemctl >/dev/null; then
        systemctl start bass_synth_stack.service || true
    fi
    echo "logs: $WORK_DIR" >&2
}
trap cleanup EXIT

require_command curl
require_command grep
require_command python3



killall bass_synth bass_synth_server 2>/dev/null || true

if command -v systemctl >/dev/null && systemctl is-active --quiet bass_synth_stack.service; then
    SERVICE_WAS_ACTIVE=1
    systemctl stop bass_synth_stack.service
fi

start_app
sleep 1
start_server
wait_for_http_200 /health
start_sse_capture

request GET /api/current-slot
assert_status 200
CURRENT_SLOT=$(json_expr "$RESPONSE_BODY" 'value["slot"]')
BACKGROUND_SLOT=$(( (CURRENT_SLOT + 1) % 128 ))
if [[ "$VERIFY_MIDI_LOAD" == "1" ]]; then
    require_command amidi
    if [[ -z "$MIDI_PORT" ]]; then
        request GET /api/config
        assert_status 200
        MIDI_PORT=$(json_expr "$RESPONSE_BODY" 'value["midi_port"]')
    fi
    if [[ -z "$MIDI_PORT" ]]; then
        echo "error: MIDI port is empty in both the environment and runtime config" >&2
        exit 1
    fi
fi

CURRENT_LEVEL="0.321"
request PATCH /api/parameters '{"amp":{"level":0.321}}'
assert_status 200
assert_json_number_close "$RESPONSE_BODY" 'value["amp"]["level"]' "$CURRENT_LEVEL" "current patch amp.level"
wait_for_file_contains 'event: params_change' "$SSE_LOG"

request GET "/api/patches/${BACKGROUND_SLOT}"
assert_status 200
BACKGROUND_NAME="verify-slot-${BACKGROUND_SLOT}"
BACKGROUND_LEVEL="0.876"
BACKGROUND_PATCH=$(json_transform_patch "$RESPONSE_BODY" "$BACKGROUND_NAME" "$BACKGROUND_LEVEL")
request PUT "/api/patches/${BACKGROUND_SLOT}" "$BACKGROUND_PATCH"
assert_status 200

request GET "/api/patches/${BACKGROUND_SLOT}"
assert_status 200
[[ "$(json_expr "$RESPONSE_BODY" 'value["name"]')" == "$BACKGROUND_NAME" ]] || {
    echo "error: background slot name did not persist through REST write" >&2
    exit 1
}
assert_json_number_close "$RESPONSE_BODY" 'value["amp"]["level"]' "$BACKGROUND_LEVEL" "background slot amp.level after REST write"

request GET /api/current-slot
assert_status 200
[[ "$(json_expr "$RESPONSE_BODY" 'value["slot"]')" == "$CURRENT_SLOT" ]] || {
    echo "error: background slot edit changed current slot before load" >&2
    exit 1
}
request GET /api/parameters
assert_status 200
assert_json_number_close "$RESPONSE_BODY" 'value["amp"]["level"]' "$CURRENT_LEVEL" "current patch amp.level before background slot load"

stop_pid "$SERVER_PID"
SERVER_PID=""
sleep 1
start_server
wait_for_http_200 /health
request GET /api/current-slot
assert_status 200
[[ "$(json_expr "$RESPONSE_BODY" 'value["slot"]')" == "$CURRENT_SLOT" ]] || {
    echo "error: current slot changed across Rust restart" >&2
    exit 1
}

stop_pid "$APP_PID"
APP_PID=""
sleep 1
start_app
wait_for_http_200 /api/current-slot
request GET /api/current-slot
assert_status 200
[[ "$(json_expr "$RESPONSE_BODY" 'value["slot"]')" == "$CURRENT_SLOT" ]] || {
    echo "error: current slot did not persist across C++ restart" >&2
    exit 1
}
request GET "/api/patches/${BACKGROUND_SLOT}"
assert_status 200
[[ "$(json_expr "$RESPONSE_BODY" 'value["name"]')" == "$BACKGROUND_NAME" ]] || {
    echo "error: background slot edit did not survive C++ restart" >&2
    exit 1
}

if [[ "$VERIFY_MIDI_LOAD" == "1" ]]; then
    printf -v PROGRAM_HEX '%02X' "$BACKGROUND_SLOT"
    amidi -p "$MIDI_PORT" -S "C0 ${PROGRAM_HEX}"
    wait_for_slot "$BACKGROUND_SLOT"
    wait_for_file_contains 'event: patch_change' "$SSE_LOG"
    request GET /api/parameters
    assert_status 200
    [[ "$(json_expr "$RESPONSE_BODY" 'value["name"]')" == "$BACKGROUND_NAME" ]] || {
        echo "error: MIDI program change did not load the edited background slot" >&2
        exit 1
    }
    assert_json_number_close "$RESPONSE_BODY" 'value["amp"]["level"]' "$BACKGROUND_LEVEL" "loaded background slot amp.level"
fi

echo "verification passed"
