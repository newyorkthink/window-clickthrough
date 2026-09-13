#!/usr/bin/env bash
set -euo pipefail

project_root="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
runtime_dir="$(mktemp -d)"
xvfb_pid=""
first_window_pid=""
second_window_pid=""
toggle_pid=""

cleanup() {
  set +e
  [[ -n "$toggle_pid" ]] && kill "$toggle_pid" 2>/dev/null
  [[ -n "$first_window_pid" ]] && kill "$first_window_pid" 2>/dev/null
  [[ -n "$second_window_pid" ]] && kill "$second_window_pid" 2>/dev/null
  [[ -n "$xvfb_pid" ]] && kill "$xvfb_pid" 2>/dev/null
  rm -rf "$runtime_dir"
}
trap cleanup EXIT

toggle_at() {
  local x="$1"
  local y="$2"
  local log="$3"

  "$project_root/build/window-clickthrough" >"$log" 2>&1 &
  toggle_pid=$!
  sleep 0.2
  xdotool mousemove --sync "$x" "$y" click 1
  wait "$toggle_pid"
  toggle_pid=""
}

export DISPLAY=:98
export XDG_RUNTIME_DIR="$runtime_dir"

Xvfb "$DISPLAY" -screen 0 1024x768x24 -nolisten tcp >"$runtime_dir/xvfb.log" 2>&1 &
xvfb_pid=$!

for _ in {1..50}; do
  if xdpyinfo >/dev/null 2>&1; then
    break
  fi
  sleep 0.1
done
xdpyinfo >/dev/null

"$project_root/build/test-window" 40 40 >"$runtime_dir/first-window-id" &
first_window_pid=$!
"$project_root/build/test-window" 500 40 >"$runtime_dir/second-window-id" &
second_window_pid=$!

for _ in {1..50}; do
  [[ -s "$runtime_dir/first-window-id" && -s "$runtime_dir/second-window-id" ]] && break
  sleep 0.1
done
first_window_id="$(<"$runtime_dir/first-window-id")"
second_window_id="$(<"$runtime_dir/second-window-id")"
[[ "$first_window_id" == 0x* && "$second_window_id" == 0x* ]]

if "$project_root/build/window-clickthrough" --status >"$runtime_dir/status-inactive"; then
  echo "status unexpectedly reported active" >&2
  exit 1
fi
grep -qx 'inactive' "$runtime_dir/status-inactive"

toggle_at 100 100 "$runtime_dir/enable-first.log"
grep -q 'Mouse click-through enabled' "$runtime_dir/enable-first.log"
[[ "$("$project_root/build/query-shape" "$first_window_id")" == "0" ]]

toggle_at 550 100 "$runtime_dir/enable-second.log"
grep -q 'Mouse click-through enabled' "$runtime_dir/enable-second.log"
"$project_root/build/window-clickthrough" --status >"$runtime_dir/status-two"
grep -qx 'active 2' "$runtime_dir/status-two"
grep -Fqx "window $first_window_id" "$runtime_dir/status-two"
grep -Fqx "window $second_window_id" "$runtime_dir/status-two"
[[ "$("$project_root/build/query-shape" "$first_window_id")" == "0" ]]
[[ "$("$project_root/build/query-shape" "$second_window_id")" == "0" ]]

toggle_at 100 100 "$runtime_dir/disable-first.log"
grep -q 'Mouse click-through disabled' "$runtime_dir/disable-first.log"
"$project_root/build/window-clickthrough" --status | grep -qx 'active 1'
[[ "$("$project_root/build/query-shape" "$first_window_id")" != "0" ]]
[[ "$("$project_root/build/query-shape" "$second_window_id")" == "0" ]]

toggle_at 100 100 "$runtime_dir/reenable-first.log"
grep -q 'Mouse click-through enabled' "$runtime_dir/reenable-first.log"
"$project_root/build/window-clickthrough" --status | grep -qx 'active 2'

"$project_root/build/window-clickthrough" --restore >"$runtime_dir/restore-all.log"
grep -qx 'Mouse click-through disabled for 2 windows' "$runtime_dir/restore-all.log"
if "$project_root/build/window-clickthrough" --status >"$runtime_dir/status-restored"; then
  echo "status unexpectedly reported active after restore" >&2
  exit 1
fi
grep -qx 'inactive' "$runtime_dir/status-restored"
[[ "$("$project_root/build/query-shape" "$first_window_id")" != "0" ]]
[[ "$("$project_root/build/query-shape" "$second_window_id")" != "0" ]]

"$project_root/build/window-clickthrough" >"$runtime_dir/cancel.log" 2>&1 &
toggle_pid=$!
sleep 0.2
xdotool click 3
wait "$toggle_pid"
toggle_pid=""
if "$project_root/build/window-clickthrough" --status >/dev/null; then
  echo "right-click cancellation left an active window" >&2
  exit 1
fi

"$project_root/build/window-clickthrough" --version | grep -qx 'window-clickthrough 1.1.0'
"$project_root/build/window-clickthrough" --help | grep -q '^Usage:'

echo "integration tests passed"
