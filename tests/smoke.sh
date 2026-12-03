#!/bin/sh
set -eu

ROOT_DIR=$(CDPATH= cd "$(dirname "$0")/.." && pwd)
SERVER_BIN="$ROOT_DIR/bin/srVR"
if ! command -v wrk >/dev/null 2>&1; then
  printf '%s\n' 'SKIP: wrk is not installed'
  exit 0
fi

TEST_DIR=$(mktemp -d "${TMPDIR:-/tmp}/srvr-smoke.XXXXXX")
SERVER_PID=
cleanup() {
  if [ -n "$SERVER_PID" ] && kill -0 "$SERVER_PID" 2>/dev/null; then
    kill -INT "$SERVER_PID" 2>/dev/null || true
    wait "$SERVER_PID" 2>/dev/null || true
  fi
  rm -rf "$TEST_DIR"
}
trap cleanup 0
trap 'exit 129' HUP
trap 'exit 130' INT
trap 'exit 143' TERM

port=${TEST_PORT:-18080}
printf 'port=%s\n' "$port" > "$TEST_DIR/server.conf"
log_file="$TEST_DIR/server.log"
(
  cd "$TEST_DIR"
  exec "$SERVER_BIN" "$TEST_DIR/server.conf"
) > "$log_file" 2>&1 &
SERVER_PID=$!
sleep 1
if ! kill -0 "$SERVER_PID" 2>/dev/null; then
  cat "$log_file" >&2
  exit 1
fi

if ! wrk -t2 -c16 -d5s "http://127.0.0.1:$port/health"; then
  cat "$log_file" >&2
  exit 1
fi
kill -INT "$SERVER_PID"
if ! wait "$SERVER_PID"; then
  SERVER_PID=
  cat "$log_file" >&2
  exit 1
fi
SERVER_PID=
if grep -E 'AddressSanitizer|UndefinedBehaviorSanitizer|runtime error:' "$log_file"; then
  exit 1
fi