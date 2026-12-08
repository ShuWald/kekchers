#!/usr/bin/env bash
set -Eeuo pipefail

SCRIPT_PATH="$(realpath "${BASH_SOURCE[0]}")"
TOOLS_DIR="$(dirname "$SCRIPT_PATH")"
REPO_ROOT="$(dirname "$TOOLS_DIR")"
CPP_DIR="$REPO_ROOT/src/checkers-cpp"
AI_BIN="${AI_BIN:-$CPP_DIR/main}"
AI_RUNNER="${AI_RUNNER:-$TOOLS_DIR/AI_Runner.py}"
AI_OPPONENT="${AI_OPPONENT:-$TOOLS_DIR/Sample_AIs/Average_AI/main.py}"
AI_BIN="$(realpath -m "$AI_BIN")"
AI_RUNNER="$(realpath -m "$AI_RUNNER")"
AI_OPPONENT="$(realpath -m "$AI_OPPONENT")"

# Edit these arrays to run a parameter sweep. Every combination gets a
# separate directory and each game writes its own result and search metrics.
NUM_RUNS="${NUM_RUNS:-50}"
MAX_PARALLEL="${MAX_PARALLEL:-12}"
read -r -a TIME_LIMITS <<< "${TIME_LIMITS:-12.5}"
read -r -a ROLLOUT_LIMITS <<< "${ROLLOUT_LIMITS:-100}"
read -r -a EXPLORATIONS <<< "${EXPLORATIONS:-1.0}"
RUN_ID="${RUN_ID:-$(date +%Y%m%d_%H%M%S)}"
LOG_ROOT="${LOG_ROOT:-$TOOLS_DIR/logs/runs}"
RUN_ROOT="$LOG_ROOT/$RUN_ID"

if [[ "$LOG_ROOT" != /* ]]; then
    LOG_ROOT="$(realpath -m "$LOG_ROOT")"
    RUN_ROOT="$LOG_ROOT/$RUN_ID"
fi
if [[ ! "$RUN_ID" =~ ^[A-Za-z0-9._-]+$ ]]; then
    echo "RUN_ID may contain only letters, numbers, '.', '_' and '-'" >&2
    exit 2
fi
if [[ ! "$NUM_RUNS" =~ ^[1-9][0-9]*$ || ! "$MAX_PARALLEL" =~ ^[1-9][0-9]*$ ]]; then
    echo "NUM_RUNS and MAX_PARALLEL must be positive integers" >&2
    exit 2
fi


if [[ "${1:-}" != "--detached" ]]; then
    mkdir -p "$RUN_ROOT"

    if ! command -v setsid >/dev/null 2>&1; then
        echo "ERROR: setsid is required to manage batch processes." >&2
        exit 1
    fi

    if [[ -e "$RUN_ROOT/launcher.pid" ]]; then
        echo "Batch PID file already exists. Check whether this batch is running." >&2
        exit 1
    fi

    nohup setsid env \
        TIME_LIMITS="${TIME_LIMITS[*]}" \
        ROLLOUT_LIMITS="${ROLLOUT_LIMITS[*]}" \
        EXPLORATIONS="${EXPLORATIONS[*]}" \
        bash "$SCRIPT_PATH" --detached \
        > "$RUN_ROOT/launcher.log" 2>&1 < /dev/null &

    BATCH_PID=$!

    echo "$BATCH_PID" > "$RUN_ROOT/launcher.pid"
    echo "$BATCH_PID" > "$RUN_ROOT/launcher.pgid"

    echo "Started detached batch $RUN_ID."
    echo "Launcher PID: $BATCH_PID"
    echo "Process group: $BATCH_PID"
    echo "Logs and results: $RUN_ROOT"
    echo "Stop with: $TOOLS_DIR/stop_batch.sh $RUN_ID"
    exit 0
fi


mkdir -p "$RUN_ROOT"
cd "$TOOLS_DIR"
exec 9>"$RUN_ROOT/.lock"
if ! flock -n 9; then
    echo "Batch $RUN_ID is already running." >&2
    exit 1
fi

if [[ ! -x "$AI_BIN" ]]; then
    echo "AI executable not found: $AI_BIN (build it first with make -C $CPP_DIR)" >&2
    exit 1
fi
if [[ ! -f "$AI_RUNNER" || ! -f "$AI_OPPONENT" ]]; then
    echo "AI runner or opponent script was not found." >&2
    exit 1
fi

safe_value() {
    local value="$1"
    value="${value//./p}"
    value="${value//-/_}"
    printf '%s' "$value"
}


run_game() {
    local config="$1"
    local run="$2"
    local time_limit="$3"
    local rollout_limit="$4"
    local exploration="$5"
    local worker_dir="$RUN_ROOT/$config/worker_$(printf '%03d' "$run")"
    local result_file="$worker_dir/result.csv"
    local temp_output="$worker_dir/filtered_output.tmp"
    local start end duration status result
    local search_log worker_id

    if [[ -f "$result_file" ]]; then
        echo "[SKIP] $config worker $run already completed"
        return 0
    fi

    # One execution per worker; no retry directories.
    mkdir -p "$worker_dir"

    attempt=1
    search_log="$worker_dir/search.csv"
    worker_id="$config/worker_$(printf '%03d' "$run")"

    start="$(date +%s.%N)"
    echo "[START] $config worker $run/$NUM_RUNS"

    set +e
    CHECKERS_TIME_LIMIT="$time_limit" \
    CHECKERS_ROLLOUT_LIMIT="$rollout_limit" \
    CHECKERS_EXPLORATION="$exploration" \
    CHECKERS_WORKER_ID="$worker_id" \
    CHECKERS_SEARCH_LOG="$search_log" \
        python3 -u "$AI_RUNNER" 8 8 3 l \
            "$AI_OPPONENT" "$AI_BIN" 2>&1 |
        awk '
            {
                line = tolower($0)
                if (line ~ /^[[:space:]]*player[[:space:]]+[12][[:space:]]+wins!?[[:space:]]*$/ ||
                    line ~ /^[[:space:]]*tie[[:space:]]*$/) {
                    print $0
                } else if (line ~ /traceback|exception|error:|failed/) {
                    print $0
                }
            }
        ' > "$temp_output"

    local -a pipeline_status=("${PIPESTATUS[@]}")
    set -e

    status="${pipeline_status[0]}"
    end="$(date +%s.%N)"
    duration="$(awk -v s="$start" -v e="$end" 'BEGIN {printf "%.3f", e-s}')"

    if grep -qiE '^[[:space:]]*player[[:space:]]+1[[:space:]]+wins' "$temp_output"; then
        result="Player 1 wins"
    elif grep -qiE '^[[:space:]]*player[[:space:]]+2[[:space:]]+wins' "$temp_output"; then
        result="Player 2 wins"
    elif grep -qiE '^[[:space:]]*tie[[:space:]]*$' "$temp_output"; then
        result="Tie"
    elif (( status != 0 )); then
        result="Failed"
    else
        result="Unknown"
    fi

    # Preserve diagnostic output only for unsuccessful or ambiguous games.
    if [[ "$result" == "Failed" || "$result" == "Unknown" ]]; then
        mv "$temp_output" "$worker_dir/filtered_output.log"
    else
        rm -f "$temp_output"
    fi

    printf 'Worker,Result,Duration_Seconds,Exit_Code,Time_Limit,Rollout_Limit,Exploration\n' \
        > "$worker_dir/result.tmp"

    printf '%s,"%s",%s,%s,%s,%s,%s\n' \
        "$run" "$result" "$duration" "$status" \
        "$time_limit" "$rollout_limit" "$exploration" \
        >> "$worker_dir/result.tmp"

    mv "$worker_dir/result.tmp" "$result_file"

    echo "[$result] $config worker $run (${duration}s, exit $status)"
}


echo "Batch $RUN_ID running on $(hostname) (PID $$)"
echo "Games per configuration: $NUM_RUNS; maximum parallel workers: $MAX_PARALLEL"

if (( ${#TIME_LIMITS[@]} != ${#ROLLOUT_LIMITS[@]} ||
      ${#TIME_LIMITS[@]} != ${#EXPLORATIONS[@]} )); then
    echo "ERROR: TIME_LIMITS, ROLLOUT_LIMITS, and EXPLORATIONS must have equal lengths" >&2
    exit 1
fi

for ((i = 0; i < ${#TIME_LIMITS[@]}; i++)); do
    time_limit="${TIME_LIMITS[$i]}"
    rollout_limit="${ROLLOUT_LIMITS[$i]}"
    exploration="${EXPLORATIONS[$i]}"

    config="time_$(safe_value "$time_limit")_rollout_$(safe_value "$rollout_limit")_explore_$(safe_value "$exploration")"

    mkdir -p "$RUN_ROOT/$config"

    for ((run = 1; run <= NUM_RUNS; run++)); do
        run_game "$config" "$run" "$time_limit" "$rollout_limit" "$exploration" &

        while (( $(jobs -rp | wc -l) >= MAX_PARALLEL )); do
            wait -n || true
        done
    done

    wait || true

    summary="$RUN_ROOT/$config/results.csv"
    printf 'Worker,Result,Duration_Seconds,Exit_Code,Time_Limit,Rollout_Limit,Exploration\n' \
        > "$summary"
    for ((run = 1; run <= NUM_RUNS; run++)); do
        result_file="$RUN_ROOT/$config/worker_$(printf '%03d' "$run")/result.csv"
        if [[ -f "$result_file" ]]; then
            tail -n +2 "$result_file" >> "$summary"
        fi
    done
done


echo "Batch finished. Per-worker metrics and results are in: $RUN_ROOT"
