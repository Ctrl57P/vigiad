#!/usr/bin/env bash
# Controlled experiment: calibrate a baseline on an idle system, inject four
# known loads and record what vigiad detects.
#
#   1. CPU load, all cores        borderline: no task should wait, but with
#                                 every core busy the desktop does wait a bit
#   2. memory load, 25 % of RAM   held, not used: should NOT alert
#   3. intense normal use         half of the cores busy (like "make -j8"):
#                                 should NOT alert
#   4. real degradation           twice as many CPU threads as cores, plus a
#                                 program that does not fit in its memory
#                                 limit and keeps swapping: SHOULD alert
#
# The memory pressure of load 4 is created inside its own cgroup
# (systemd-run --user, MemoryHigh), so only that program is squeezed and
# the rest of the system keeps its memory.
#
# The run uses the whole pipeline: vigiad writes an ENCRYPTED history with a
# throwaway key (password "demo"), and "vigia export" decrypts it to the CSV
# that is plotted. The daemon runs with the weights method (-m weights); the
# CSV also keeps the max index, and scripts/compare.py replays the same
# recording with other methods, k and weights.
#
# Leave the computer idle while it runs (about 9 minutes).
set -euo pipefail
cd "$(dirname "$0")/.."

CALIBRATE=${CALIBRATE:-120}  # samples (1 per second): half metrics, half index
LOAD=${LOAD:-45}             # seconds of each load
REST=${REST:-45}             # seconds of rest between phases
METHOD=${METHOD:-weights}
CORES=$(nproc)
# Memory load: 25% of total RAM, never more than half of what is available.
MEM_MB=$(awk '/MemTotal/ {t=$2} /MemAvailable/ {a=$2}
              END {m=t/4; if (m > a/2) m = a/2; printf "%d", m/1024}' /proc/meminfo)
THRASH_MB=2048               # program size in load 4 ...
THRASH_LIMIT=1G              # ... and the memory it is allowed to keep

if ! systemd-run --user --scope -q true 2>/dev/null; then
    echo "[demo] needs 'systemd-run --user' for the memory-pressure load" >&2
    exit 1
fi

mkdir -p data docs
CSV=data/demo.csv
EVENTS=data/demo-events.csv
# The thrash load can overrun LOAD by a few seconds: leave some margin.
TOTAL=$((CALIBRATE + REST + 4 * (LOAD + REST) + 15))

echo "start,end,label,expect" > "$EVENTS"
event() {   # start label expect
    echo "$1,$(date +%s.%N),$2,$3" >> "$EVENTS"
}

# Fresh state and a throwaway key pair for this run only.
STATE=build/demo-state
KEYS=build/demo-keys
rm -rf "$STATE" "$KEYS"
mkdir -p "$STATE"
VIGIA=(./build/vigia -C "$KEYS" -D "$STATE")
printf 'demo\ndemo\n' | "${VIGIA[@]}" init > /dev/null

./build/vigiad -i 1000 -c "$CALIBRATE" -n "$TOTAL" -d "$STATE" \
               -k "$KEYS/public.key" -m "$METHOD" &
VIGIAD=$!
trap 'kill $VIGIAD 2>/dev/null || true' EXIT

echo "[demo] calibrating baseline for ${CALIBRATE}s, then ${REST}s idle"
sleep $((CALIBRATE + REST))

echo "[demo] 1/4 CPU load: ${CORES} threads for ${LOAD}s"
START=$(date +%s.%N)
./build/loadgen cpu "$CORES" "$LOAD"
event "$START" "CPU todos los núcleos" "?"
sleep "$REST"

echo "[demo] 2/4 memory load: ${MEM_MB} MB held for ${LOAD}s"
START=$(date +%s.%N)
./build/loadgen mem "$MEM_MB" "$LOAD"
event "$START" "RAM retenida" 0
sleep "$REST"

echo "[demo] 3/4 intense normal use: $((CORES / 2)) threads for ${LOAD}s"
START=$(date +%s.%N)
./build/loadgen cpu $((CORES / 2)) "$LOAD"
event "$START" "Uso intenso normal" 0
sleep "$REST"

echo "[demo] 4/4 degradation: $((2 * CORES)) threads + ${THRASH_MB} MB" \
     "in a ${THRASH_LIMIT} cgroup for ${LOAD}s"
START=$(date +%s.%N)
systemd-run --user --scope -q -p MemoryHigh="$THRASH_LIMIT" \
            -p MemoryMax=$((THRASH_MB + 512))M \
            ./build/loadgen thrash "$THRASH_MB" "$LOAD" &
THRASH=$!
./build/loadgen cpu $((2 * CORES)) "$LOAD"
wait "$THRASH" || true
event "$START" "Degradación" 1

echo "[demo] resting until vigiad finishes"
wait $VIGIAD
trap - EXIT

echo "[demo] decrypting the history"
echo demo | "${VIGIA[@]}" export "$CSV"
echo demo | "${VIGIA[@]}" report > build/demo-report.txt

PYTHON=python3
[ -x .venv/bin/python ] && PYTHON=.venv/bin/python
"$PYTHON" scripts/plot.py "$CSV" "$EVENTS" docs/demo-completa.png
"$PYTHON" scripts/plot_simple.py "$CSV" "$EVENTS" docs/demo.png
"$PYTHON" scripts/compare.py "$CSV" "$EVENTS" docs/comparacion.md
