#!/usr/bin/env python3
"""Compare alert methods on one recorded experiment.

    compare.py data.csv events.csv [table.md]

For every configuration (method, k, weights, alpha) it runs
build/vigia-replay, which applies the daemon's own model (src/baseline.c)
to the raw values of the CSV. This script only COUNTS the results:

  - for each injected load: did the alert go up, and how many seconds after
    the load started (a load marked expect=0 should NOT raise it);
  - false alarms: alert episodes that start outside the loads that should
    be detected (they include alerts during the expect=0 loads), and the
    seconds spent in alert there (one long episode counts once above).

events.csv has columns start,end,label[,expect]:
  expect=1  the load should raise the alert (a miss is a failure)
  expect=0  the load should NOT raise it (an alert there is a false alarm)
  expect=?  borderline load: only reported, never counted as an error
expect defaults to 1 (event files of older experiments).
"""
import csv
import io
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
REPLAY = ROOT / "build" / "vigia-replay"
GRACE = 20.0   # seconds after a load during which an alert still belongs to it

# Weight sets. Names of the metrics as in the CSV header.
ALL = ["cpu_pct", "mem_pct", "swap_pct", "temp_c", "psi_cpu_pct",
       "psi_mem_pct", "psi_io_pct", "latency_us", "throttle_pct",
       "swapio_pps", "disk_full_pct", "disk_io_ms", "gpu_pct"]
WEIGHT_SETS = {
    # The table in src/baseline.c, unchanged.
    "propuesta": "",
    # The teacher's example: only CPU and RAM use.
    "profesor (CPU 0.7, RAM 0.4)":
        ",".join(f"{m}=0" for m in ALL) + ",cpu_pct=0.7,mem_pct=0.4",
    # Every metric counts the same.
    "iguales (todas 1)": ",".join(f"{m}=1" for m in ALL),
}

CONFIGS = [("max", None, None, 0.3)]
for name in WEIGHT_SETS:
    for k in (3, 5, 10):
        CONFIGS.append(("weights", k, name, 0.3))
CONFIGS += [("weights", 5, "propuesta", 0.1), ("weights", 5, "propuesta", 0.6),
            ("max", None, None, 0.1), ("max", None, None, 0.6)]


def replay(data, method, k, weights, alpha):
    cmd = [str(REPLAY), "-m", method, "-a", str(alpha)]
    if k is not None:
        cmd += ["-t", str(k)]
    if weights:
        cmd += ["-w", weights]
    cmd.append(str(data))
    out = subprocess.run(cmd, check=True, capture_output=True, text=True)
    rows = [r for r in csv.DictReader(io.StringIO(out.stdout))
            if r["phase"] == "monitor"]
    return [(float(r["time"]), r["alert"] == "1") for r in rows]


def episodes(samples):
    """Start time of every alert episode (0 -> 1 transitions)."""
    starts, before = [], False
    for t, alert in samples:
        if alert and not before:
            starts.append(t)
        before = alert
    return starts


def evaluate(samples, events):
    starts = episodes(samples)
    results = []
    for ev in events:
        first = next((t for t in starts if ev["start"] <= t <= ev["end"] + GRACE),
                     None)
        # An alert already up when the load starts also counts.
        if first is None:
            up = [a for t, a in samples if ev["start"] <= t <= ev["end"]]
            if up and up[0]:
                first = ev["start"]
        results.append(None if first is None else first - ev["start"])
    expected = [e for e in events if e["expect"] in ("1", "?")]
    def allowed(t):
        return any(e["start"] <= t <= e["end"] + GRACE for e in expected)
    false_alarms = sum(1 for t in starts if not allowed(t))
    # Samples are 1 s apart, so samples = seconds.
    false_seconds = sum(1 for t, alert in samples if alert and not allowed(t))
    return results, false_alarms, false_seconds


def cell(delay, expect):
    if expect == "1":
        return "no ✗" if delay is None else f"sí ✓ ({delay:.0f} s)"
    if expect == "0":
        return "no ✓" if delay is None else f"sí ✗ ({delay:.0f} s)"
    return "no" if delay is None else f"sí ({delay:.0f} s)"


def main():
    if len(sys.argv) not in (3, 4):
        sys.exit(__doc__)
    data, events_path = Path(sys.argv[1]), Path(sys.argv[2])
    with open(events_path) as f:
        events = [{"start": float(r["start"]), "end": float(r["end"]),
                   "label": r["label"],
                   "expect": r.get("expect") or "1"}
                  for r in csv.DictReader(f)]

    head = ["método", "k", "pesos", "α"]
    for e in events:
        want = {"1": "debe avisar", "0": "no debe avisar", "?": "frontera"}
        head.append(f"{e['label']} ({want.get(e['expect'], '?')})")
    head += ["falsas alarmas", "segundos en alerta indebida"]
    lines = ["| " + " | ".join(head) + " |",
             "|" + "---|" * len(head)]

    for method, k, wname, alpha in CONFIGS:
        weights = WEIGHT_SETS[wname] if wname else None
        results, fa, fs = evaluate(replay(data, method, k, weights, alpha),
                                   events)
        row = [method, "—" if k is None else str(k), wname or "—", str(alpha)]
        row += [cell(d, e["expect"]) for d, e in zip(results, events)]
        row += [str(fa), str(fs)]
        lines.append("| " + " | ".join(row) + " |")

    table = "\n".join(lines) + "\n"
    print(table)
    if len(sys.argv) == 4:
        Path(sys.argv[3]).write_text(table)


if __name__ == "__main__":
    main()
