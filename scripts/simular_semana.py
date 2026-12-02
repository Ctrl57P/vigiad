#!/usr/bin/env python3
"""Generate ONE SIMULATED WEEK of measurements, as an example.

The numbers are invented: no real computer produced them. They only show
what a week of data looks like and how the model reacts to it. The index
and the alerts are not invented: the simulated measurements go through
build/vigia-replay, the same model the daemon uses.

Usage: simular_semana.py [output_dir]      (default data/ejemplo)

Writes, in output_dir:
  semana-simulada.csv          measurements + index + alerts (plot.py format)
  semana-simulada-eventos.csv  the situations that were simulated
  semana-simulada-top.txt      "vigia top" at two moments of the week

Then draw it with:
  python3 scripts/plot.py data/ejemplo/semana-simulada.csv \
      data/ejemplo/semana-simulada-eventos.csv data/ejemplo/semana-simulada.png
"""
import csv
import math
import os
import random
import statistics
import subprocess
import sys
import tempfile
from datetime import datetime, timedelta

METRICS = ["cpu_pct", "mem_pct", "swap_pct", "temp_c", "psi_cpu_pct",
           "psi_mem_pct", "psi_io_pct", "latency_us", "throttle_pct",
           "swapio_pps", "disk_full_pct", "disk_io_ms", "gpu_pct"]

# Same minimum sigma as src/baseline.c, only for the baseline band drawn by
# plot.py. The model itself runs in vigia-replay.
SIGMA_FLOOR = {"cpu_pct": 2, "mem_pct": 1, "swap_pct": 1, "temp_c": 2,
               "psi_cpu_pct": 1, "psi_mem_pct": 1, "psi_io_pct": 1,
               "latency_us": 100, "throttle_pct": 5, "swapio_pps": 100,
               "disk_full_pct": 2, "disk_io_ms": 5, "gpu_pct": 5}

STEP = 60                      # one sample per minute
START = datetime(2026, 11, 23, 0, 0)   # a Monday
CALIBRATION = 60               # the first hour of use

# Situations of the week: (day, start hour, minutes, kind, label, expect,
# program). expect: 1 should alert, 0 should not, ? borderline (same as the
# demo). " / " in the label is a line break in the graph.
EVENTS = [
    (0, 17.0, 40, "compile", "Lun / compilar", "0", "cc1"),
    (1, 16.0, 90, "tabs",    "Mar / pestañas", "0", "firefox"),
    (2, 20.0, 40, "cpu_hot", "Mié / CPU 100 %", "?", "ffmpeg"),
    (3, 13.0, 25, "thrash",  "Jue / sin RAM", "1", "python3"),
    (4, 10.0, 20, "backup",  "Vie / respaldo", "1", "rsync"),
]

# Programs shown in the "Processes" part of the table: (name, CPU % of one
# core, RAM MB) in normal use, and the one of each situation.
NORMAL_PROCS = [("firefox", 18.0, 1450), ("gnome-shell", 6.0, 380),
                ("code", 4.0, 620), ("vigiad", 0.3, 6)]
EVENT_PROCS = {"compile": ("cc1", 190.0, 410), "tabs": ("firefox", 45.0, 6100),
               "cpu_hot": ("ffmpeg", 396.0, 520),
               "thrash": ("python3", 35.0, 7300), "backup": ("rsync", 22.0, 90)}

# Moments of the week drawn as "vigia top": (day, hour, title).
SNAPSHOTS = [(3, 13.25, "Jueves 13:15, durante la alerta"),
             (6, 21.0, "Domingo 21:00, todo normal")]

# Rows and labels of "vigia top" (src/cli/top.c, src/collect.c).
TOP_ROWS = [("cpu_pct", "CPU usage", "%"), ("psi_cpu_pct", "CPU pressure", "%"),
            ("mem_pct", "RAM usage", "%"),
            ("psi_mem_pct", "memory pressure", "%"),
            ("psi_io_pct", "I/O pressure", "%"), ("temp_c", "CPU temperature", "C"),
            ("latency_us", "wake-up latency", "us"),
            ("disk_full_pct", "disk space", "%")]
WIDTH = 78

ON_HOURS = {weekday: (8, 24) for weekday in range(5)}
ON_HOURS.update({5: (10, 23), 6: (11, 22)})   # weekend: less use


def clamp(x, lo, hi):
    return max(lo, min(hi, x))


def active_event(day, hour):
    for d, h, minutes, kind, _, _, _ in EVENTS:
        if d == day and h <= hour < h + minutes / 60:
            return kind, (hour - h) / (minutes / 60)   # progress 0..1
    return None, 0.0


def sample(rng, day, hour, state):
    """One minute of a simulated laptop with 4 cores."""
    weekend = day >= 5
    # Normal use: more in the afternoon, a little less on the weekend.
    use = 6 + 8 * math.sin(math.pi * clamp((hour - 8) / 16, 0, 1))
    use *= 0.7 if weekend else 1.0
    cpu = use + rng.expovariate(1 / 4)
    mem = state["mem"] = clamp(state["mem"] + rng.gauss(0, 0.3), 52, 68)
    swap = 7.5 + rng.gauss(0, 0.2)
    psi_mem = abs(rng.gauss(0, 0.05))
    psi_io = rng.expovariate(1 / 1.5)
    swapio = rng.expovariate(1 / 15)
    disk_io = rng.expovariate(1 / 0.6)
    throttle = 0.0

    kind, p = active_event(day, hour)
    if kind == "compile":
        cpu = 50 + rng.gauss(0, 5)
    elif kind == "tabs":
        mem = clamp(70 + 15 * p + rng.gauss(0, 1), 0, 88)
        swap = 7.5 + 6 * p
        cpu += 6
    elif kind == "cpu_hot":
        cpu = 99 + rng.gauss(0, 0.5)
        throttle = clamp(25 * p + rng.gauss(0, 3), 0, 100)
    elif kind == "thrash":
        mem = 97 + rng.gauss(0, 0.5)
        swap = 20 + 50 * p
        swapio = 2500 + rng.gauss(0, 400)
        psi_mem = 25 + rng.gauss(0, 5)
        psi_io += 15
        cpu += 15
    elif kind == "backup":
        psi_io = 40 + rng.gauss(0, 8)
        disk_io = 45 + rng.gauss(0, 10)
        cpu += 10

    # Saturday: downloads fill the disk a little.
    if day == 5 and hour >= 15:
        state["disk"] = min(state["disk"] + 0.01, 53)
    cpu = clamp(cpu, 0, 100)
    # The rest follows from the CPU, like on a real machine.
    temp = 42 + 0.4 * cpu + rng.gauss(0, 1.2)
    psi_cpu = max(0.0, 0.3 + 0.004 * cpu ** 1.6 / 10 + rng.gauss(0, 0.2))
    if kind == "cpu_hot":
        psi_cpu = 22 + rng.gauss(0, 4)
    latency = 110 * rng.lognormvariate(0, 0.25) + (
        700 if kind == "thrash" else 0)
    return {
        "cpu_pct": cpu, "mem_pct": clamp(mem, 0, 100), "swap_pct": swap,
        "temp_c": temp, "psi_cpu_pct": psi_cpu, "psi_mem_pct": psi_mem,
        "psi_io_pct": clamp(psi_io, 0, 100), "latency_us": latency,
        "throttle_pct": throttle, "swapio_pps": max(swapio, 0),
        "disk_full_pct": state["disk"] + rng.gauss(0, 0.005),
        "disk_io_ms": max(disk_io, 0), "gpu_pct": None,
    }


def simulate(seed=2026):
    rng = random.Random(seed)
    state = {"mem": 60.0, "disk": 49.0}
    rows = []
    for day in range(7):
        first, last = ON_HOURS[day]
        t = START + timedelta(days=day, hours=first)
        end = START + timedelta(days=day, hours=last)
        while t < end:
            hour = t.hour + t.minute / 60
            s = sample(rng, day, hour, state)
            s["time"] = t.timestamp()
            s["day"], s["hour"] = day, hour
            s["event"] = active_event(day, hour)[0]
            s["phase"] = "calibrate" if len(rows) < CALIBRATION else "monitor"
            rows.append(s)
            t += timedelta(seconds=STEP)
    return rows


def fmt(v):
    return "" if v is None else f"{v:.3f}"


def rule(widths):
    return "+" + "+".join("-" * w for w in widths) + "+"


def top_value(v, unit):
    if v is None:
        return "-"
    return f"{v:.0f} {unit}" if unit == "us" else f"{v:.1f} {unit}"


def draw_top(rows, verdicts, band, day, hour):
    """The "vigia top" table at one moment of the simulated week, with the
    same layout as src/cli/top.c (colours left out)."""
    now_i = max(i for i, r in enumerate(rows)
                if (r["day"], r["hour"]) <= (day, hour))
    now = rows[now_i]
    v = verdicts[f"{now['time']:.3f}"]
    seen = [verdicts.get(f"{r['time']:.3f}", {}).get("alert", "0")
            for r in rows[:now_i + 1]]
    alerts = sum(1 for a, b in zip(["0"] + seen, seen) if a != "1" and b == "1")

    def average(m, first_day, last_day):
        values = [r[m] for r in rows[:now_i + 1]
                  if first_day <= r["day"] <= last_day and r[m] is not None]
        return statistics.mean(values) if values else None

    date = (START + timedelta(days=day, hours=hour)).strftime("%Y-%m-%d %H:%M")
    state = "SLOWER" if v["alert"] == "1" else "NORMAL"
    index = f"{float(v['index']):.2f} / {float(v['threshold']):.2f}"
    left = f"VIGIA   SIMULADO   method: weights   alerts: {alerts}"
    out = [rule([26, 26, 24]),
           f"| {left:<{WIDTH - 2 - len(date)}}{date} |",
           rule([26, 26, 24]),
           f"| State   {state:<17}| Index   {index:<17}| Boot avg  {'no data':<13}|",
           rule([26, 26, 24]),
           f"| {'Metric':<17}{'Now':>11}{'Today':>11}{'Yesterday':>11}"
           f"{'Last week':>11}{'Normal':>11}{'':>{WIDTH - 73}}|"]
    for m, label, unit in TOP_ROWS:
        cells = [now[m], average(m, day, day),
                 average(m, day - 1, day - 1) if day >= 1 else None,
                 None]   # last week: the week before this one does not exist
        normal = band[m][0] if m in band else None
        out.append(f"| {label:<17}" +
                   "".join(f"{top_value(c, unit):>11}" for c in cells) +
                   f"{top_value(normal, unit):>11}{'':>{WIDTH - 73}}|")
    out.append(rule([WIDTH]))
    procs = list(NORMAL_PROCS)
    if now["event"]:
        name, cpu, ram = EVENT_PROCS[now["event"]]
        procs = [(name, cpu, ram)] + [p for p in procs if p[0] != name]
    out.append(f"| {'Processes':<49}{'CPU %':>12}{'RAM MB':>14}  |")
    for name, cpu, ram in procs:
        out.append(f"|  {name:<48}{cpu:>12.1f}{ram:>14.0f}  |")
    out.append(rule([WIDTH]))
    return "\n".join(out)


def main():
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    out_dir = sys.argv[1] if len(sys.argv) > 1 else os.path.join(
        root, "data", "ejemplo")
    replay = os.path.join(root, "build", "vigia-replay")
    if not os.access(replay, os.X_OK):
        sys.exit("build/vigia-replay not found: run 'make' first")
    os.makedirs(out_dir, exist_ok=True)

    rows = simulate()

    # 1. Raw measurements -> vigia-replay (the daemon's model).
    with tempfile.TemporaryDirectory() as tmp:
        raw = os.path.join(tmp, "raw.csv")
        judged = os.path.join(tmp, "judged.csv")
        with open(raw, "w", newline="") as f:
            w = csv.writer(f)
            w.writerow(["time", "phase"] + METRICS)
            for r in rows:
                w.writerow([f"{r['time']:.3f}", r["phase"]] +
                           [fmt(r[m]) for m in METRICS])
        subprocess.run([replay, "-m", "weights", raw, judged], check=True)
        with open(judged, newline="") as f:
            verdicts = {v["time"]: v for v in csv.DictReader(f)}

    # 2. Baseline band for plot.py: first half of the calibration.
    first_half = rows[:CALIBRATION // 2]
    band = {}
    for m in METRICS:
        values = [r[m] for r in first_half if r[m] is not None]
        if values:
            band[m] = (statistics.mean(values),
                       max(statistics.stdev(values), SIGMA_FLOOR[m]))

    # 3. One CSV with everything, in the columns plot.py reads.
    extra = ["index_max", "cause_max", "index_w", "cause_w", "threshold",
             "index", "cause", "alert"]
    header = ["time", "phase"] + METRICS + extra + ["process"]
    for m in METRICS:
        header += ["mu_" + m, "sigma_" + m]
    data_path = os.path.join(out_dir, "semana-simulada.csv")
    alerts = 0
    previous = "0"
    last_event = None
    with open(data_path, "w", newline="") as f:
        w = csv.writer(f)
        w.writerow(header)
        for r in rows:
            key = f"{r['time']:.3f}"
            v = verdicts.get(key, {})
            last_event = r["event"] or last_event
            # The program vigiad would blame: the one of the situation.
            process = (EVENT_PROCS[last_event][0]
                       if v.get("alert") == "1" and last_event else "")
            line = [key, r["phase"]] + [fmt(r[m]) for m in METRICS]
            line += [v.get(c, "") for c in extra] + [process]
            for m in METRICS:
                monitor = r["phase"] == "monitor" and m in band
                line += ([f"{band[m][0]:.3f}", f"{band[m][1]:.3f}"]
                         if monitor else ["", ""])
            w.writerow(line)
            if v.get("alert") == "1" and previous != "1":
                alerts += 1
            previous = v.get("alert", "0")

    events_path = os.path.join(out_dir, "semana-simulada-eventos.csv")
    with open(events_path, "w", newline="") as f:
        w = csv.writer(f)
        w.writerow(["start", "end", "label", "expect"])
        for day, hour, minutes, _, label, expect, _ in EVENTS:
            t = START + timedelta(days=day, hours=hour)
            w.writerow([f"{t.timestamp():.3f}",
                        f"{(t + timedelta(minutes=minutes)).timestamp():.3f}",
                        label, expect])

    top_path = os.path.join(out_dir, "semana-simulada-top.txt")
    with open(top_path, "w") as f:
        f.write("SIMULADO: datos inventados por scripts/simular_semana.py.\n"
                "El estado, el índice y las alertas los calculó vigia-replay.\n")
        for day, hour, title in SNAPSHOTS:
            f.write(f"\n{title}\n{draw_top(rows, verdicts, band, day, hour)}\n")

    print(f"{len(rows)} simulated samples, {alerts} alerts")
    print(f"  {data_path}\n  {events_path}\n  {top_path}")


if __name__ == "__main__":
    main()
