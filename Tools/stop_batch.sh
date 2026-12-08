
#!/usr/bin/env bash
set -Eeuo pipefail

SCRIPT_PATH="$(realpath "${BASH_SOURCE[0]}")"
TOOLS_DIR="$(dirname "$SCRIPT_PATH")"

RUN_ID="${1:-}"

if [[ -z "$RUN_ID" ]]; then
    echo "Usage: $0 RUN_ID" >&2
    exit 2
fi

if [[ ! "$RUN_ID" =~ ^[A-Za-z0-9._-]+$ ]]; then
    echo "Invalid RUN_ID." >&2
    exit 2
fi

LOG_ROOT="${LOG_ROOT:-$TOOLS_DIR/logs/runs}"

if [[ "$LOG_ROOT" != /* ]]; then
    LOG_ROOT="$(realpath -m "$LOG_ROOT")"
fi

RUN_ROOT="$LOG_ROOT/$RUN_ID"
PID_FILE="$RUN_ROOT/launcher.pid"
PGID_FILE="$RUN_ROOT/launcher.pgid"

if [[ ! -f "$PID_FILE" || ! -f "$PGID_FILE" ]]; then
    echo "Missing launcher.pid or launcher.pgid in $RUN_ROOT" >&2
    exit 1
fi

PID="$(cat "$PID_FILE")"
PGID="$(cat "$PGID_FILE")"

if [[ ! "$PID" =~ ^[1-9][0-9]*$ ||
      ! "$PGID" =~ ^[1-9][0-9]*$ ||
      "$PID" != "$PGID" ]]; then
    echo "Invalid batch PID or process group ID." >&2
    exit 1
fi

# If the original launcher still exists, verify its identity.
if [[ -e "/proc/$PID/cmdline" ]]; then
    CMDLINE="$(tr '\0' ' ' < "/proc/$PID/cmdline")"

    if [[ "$CMDLINE" != *"--detached"* ]]; then
        echo "PID $PID does not look like the expected batch launcher." >&2
        echo "Refusing to signal process group $PGID." >&2
        exit 1
    fi
fi

if ! kill -0 -- "-$PGID" 2>/dev/null; then
    echo "Batch $RUN_ID is not running."
    exit 0
fi

echo "Stopping batch $RUN_ID (process group $PGID)..."

# Gracefully terminate the launcher and all workers.
kill -TERM -- "-$PGID"

# Allow workers time to exit cleanly.
for ((i = 0; i < 10; i++)); do
    if ! kill -0 -- "-$PGID" 2>/dev/null; then
        echo "Batch $RUN_ID stopped successfully."
        exit 0
    fi
    sleep 1
done

# Force-stop remaining processes in this batch only.
if kill -0 -- "-$PGID" 2>/dev/null; then
    echo "Some processes did not exit. Sending SIGKILL..."
    kill -KILL -- "-$PGID" 2>/dev/null || true
fi

echo "Batch $RUN_ID stopped."
