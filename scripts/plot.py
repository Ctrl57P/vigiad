#!/usr/bin/env python3
"""Draw the demo graph from the CSV written by vigiad.

Usage: plot.py data.csv events.csv output.png     (experiment)
       plot.py data.csv output.png                (real use, no events)
       --title="..." anywhere replaces the title of the graph.

One panel per measure (they have different units, so they do not share a
y-axis). Every panel shows the measured value, the baseline band
(mu +/- 2 sigma) and the periods where a known load was injected.

The last two panels are the two indexes that vigiad writes in every row:
the weighted index I with its threshold mu_I + k*sigma_I, and the max
index D with its threshold 2. The red bars are the alert of the method the
daemon was running with.
"""
import csv
import sys

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
from matplotlib.ticker import MultipleLocator

SERIES = "#2a78d6"     # measured value
BAND = "#8a8985"       # baseline band
LOAD = "#eda100"       # injected load periods
ALERT = "#e34948"      # alert raised by vigiad
INK = "#0b0b0b"
MUTED = "#52514e"
GRID = "#e4e3df"
SURFACE = "#fcfcfb"

PANELS = [
    ("cpu_pct", "Uso de CPU (%)"),
    ("mem_pct", "Uso de RAM (%)"),
    ("psi_cpu_pct", "Presión de CPU: tiempo esperando CPU (%)"),
    ("psi_mem_pct", "Presión de memoria: tiempo esperando memoria (%)"),
]

CAUSES = {
    "cpu_pct": "uso de CPU", "mem_pct": "uso de RAM", "swap_pct": "swap",
    "temp_c": "temperatura", "psi_cpu_pct": "presión de CPU",
    "psi_mem_pct": "presión de memoria", "psi_io_pct": "presión de E/S",
    "latency_us": "latencia", "throttle_pct": "límite de frecuencia",
    "swapio_pps": "actividad de swap", "disk_full_pct": "espacio en disco",
    "disk_io_ms": "latencia de disco", "gpu_pct": "uso de GPU",
}


def most_common(values):
    values = [v for v in values if v]
    return max(set(values), key=values.count) if values else ""


def number(text):
    return float(text) if text else float("nan")


def load(csv_path, events_path):
    with open(csv_path, newline="") as f:
        rows = list(csv.DictReader(f))
    if not rows:
        sys.exit(f"{csv_path}: no samples")
    t0 = float(rows[0]["time"])
    for r in rows:
        r["t"] = float(r["time"]) - t0

    events = []
    if events_path:
        with open(events_path, newline="") as f:
            for e in csv.DictReader(f):
                events.append((float(e["start"]) - t0, float(e["end"]) - t0,
                               e["label"]))

    # Long recordings read better in minutes, or hours past two days.
    unit, scale = "s", 1.0
    if rows[-1]["t"] > 2 * 86400:
        unit, scale = "h", 3600.0
    elif rows[-1]["t"] > 900:
        unit, scale = "min", 60.0
    for r in rows:
        r["t"] /= scale
    events = [(a / scale, b / scale, label) for a, b, label in events]
    return rows, events, unit


def alert_spans(rows):
    """Periods where vigiad kept the alert raised:
    (start, end, cause, process)."""
    spans, start, causes, procs = [], None, [], []
    for r in rows:
        on = r["alert"] == "1"
        if on and start is None:
            start, causes, procs = r["t"], [], []
        if on:
            causes.append(r["cause"])
            procs.append(r.get("process", ""))
        if not on and start is not None:
            spans.append((start, r["t"], most_common(causes),
                          most_common(procs)))
            start = None
    if start is not None:
        spans.append((start, rows[-1]["t"], most_common(causes),
                      most_common(procs)))
    return spans


def has_weights(monitor):
    return "index_w" in monitor[0] and monitor[0]["index_w"] not in ("", None)


def draw_index(ax, monitor, key, threshold, title, threshold_label, spans):
    values = [number(r[key]) for r in monitor]
    ax.plot([r["t"] for r in monitor], values, color=SERIES, linewidth=2)
    t_end = monitor[-1]["t"]
    if threshold == threshold:           # not NaN
        ax.axhline(threshold, color=MUTED, linewidth=1, linestyle="--")
        ax.annotate(f"{threshold_label} = {threshold:.2f}",
                    xy=(t_end, threshold), xytext=(0, 4),
                    textcoords="offset points", ha="right", fontsize=8,
                    color=MUTED)
    ax.set_title(title, loc="left", fontsize=10, color=INK)
    # Log-like scale: linear below 1, logarithmic above. Indexes go from
    # ~0.5 to ~100, and the interesting part is near the threshold.
    ax.set_yscale("symlog", linthresh=1.0)
    peak = max(v for v in values if v == v)
    ymax = max(peak, threshold if threshold == threshold else 0, 1.0) * 6
    ax.set_ylim(bottom=0, top=ymax)
    ax.set_title(title + "   (escala logarítmica)", loc="left", fontsize=10,
                 color=INK)
    for k, (start, end, cause, proc) in enumerate(spans):
        ax.plot([start, end], [ymax * 0.7] * 2, color=ALERT, linewidth=5,
                solid_capstyle="butt")
        text = f"ALERTA · {CAUSES.get(cause, cause)}"
        if proc:
            text += f"\nprograma: {proc}"
        # Every other label one step lower, so close alerts do not overlap.
        ax.annotate(text, xy=(start, ymax * 0.7), xytext=(0, -8 - 24 * (k % 2)),
                    textcoords="offset points", fontsize=8, color=INK,
                    va="top")


def main():
    custom_title = next((a[len("--title="):] for a in sys.argv[1:]
                         if a.startswith("--title=")), None)
    args = [a for a in sys.argv[1:] if not a.startswith("--title=")]
    if len(args) not in (2, 3):
        sys.exit(__doc__)
    events_path = args[1] if len(args) == 3 else None
    out_path = args[-1]
    rows, events, unit = load(args[0], events_path)
    monitor = [r for r in rows if r["phase"] == "monitor"]
    if not monitor:
        sys.exit("no monitoring samples: calibration never finished")
    t_ready = monitor[0]["t"]
    t_end = rows[-1]["t"]
    spans = alert_spans(rows)

    plt.rcParams.update({
        "font.size": 10, "axes.edgecolor": GRID, "axes.labelcolor": MUTED,
        "xtick.color": MUTED, "ytick.color": MUTED, "text.color": INK,
        "axes.facecolor": SURFACE, "figure.facecolor": SURFACE,
        "savefig.facecolor": SURFACE,
    })
    fig, axes = plt.subplots(len(PANELS) + 2, 1, figsize=(10, 14), sharex=True,
                             gridspec_kw={"hspace": 0.32})

    t = [r["t"] for r in rows]
    for ax, (key, title) in zip(axes, PANELS):
        mu = number(monitor[0]["mu_" + key])
        sigma = number(monitor[0]["sigma_" + key])
        ax.fill_between([t_ready, t_end], mu - 2 * sigma, mu + 2 * sigma,
                        color=BAND, alpha=0.25, linewidth=0,
                        label="Baseline (μ ± 2σ)")
        ax.plot(t, [number(r[key]) for r in rows], color=SERIES, linewidth=2,
                label="Medido")
        ax.set_title(title, loc="left", fontsize=10, color=INK)
        ax.margins(y=0.15)

    weights_mode = has_weights(monitor) and monitor[0]["threshold"] != "2.000"
    index_panels = [axes[-2], axes[-1]]
    if has_weights(monitor):
        thr_w = number(monitor[0]["threshold"]) if weights_mode else float("nan")
        draw_index(index_panels[0], monitor, "index_w", thr_w,
                   "Índice con pesos  I = Σ wᵢ·sᵢ", "umbral μ_I + k·σ_I",
                   spans if weights_mode else [])
        draw_index(index_panels[1], monitor, "index_max", 2.0,
                   "Índice máximo  D = max(sᵢ)  (método anterior)",
                   "umbral 2σ", [] if weights_mode else spans)
    else:                                # CSV of an older version
        draw_index(index_panels[1], monitor, "index", 2.0,
                   "Índice de degradación  D = max(sᵢ)", "umbral 2σ", spans)
        index_panels[0].set_visible(False)
    axes[-1].set_xlabel(f"Tiempo ({unit})")
    if unit == "h":                      # one tick per day
        axes[-1].xaxis.set_major_locator(MultipleLocator(24))

    for i, ax in enumerate(axes):
        ax.axvspan(0, t_ready, color=BAND, alpha=0.10, linewidth=0)
        for start, end, label in events:
            ax.axvspan(start, end, color=LOAD, alpha=0.18, linewidth=0)
            if i == 0:
                ax.annotate(label.replace("CPU load", "Carga de CPU")
                                 .replace("Memory load", "Carga de memoria")
                                 .replace(" / ", "\n"),
                            xy=((start + end) / 2, 1.0),
                            xycoords=("data", "axes fraction"),
                            xytext=(0, -12), textcoords="offset points",
                            ha="center", fontsize=9, color=INK)
        # On long recordings the calibration is too narrow for its label.
        if i == 0 and t_ready > 0.03 * t_end:
            ax.annotate("Calibración", xy=(t_ready / 2, 1.0),
                        xycoords=("data", "axes fraction"), xytext=(0, -12),
                        textcoords="offset points", ha="center", fontsize=9,
                        color=MUTED)
        ax.grid(axis="y", color=GRID, linewidth=0.8)
        ax.set_axisbelow(True)
        ax.spines[["top", "right"]].set_visible(False)
        ax.set_xlim(0, t_end)

    axes[0].legend(loc="upper right", frameon=False, fontsize=8, ncols=2,
                   bbox_to_anchor=(1.0, 1.22))
    title = ("Vigía: qué cargas detecta cada método y cuándo vuelve a "
             "normal")
    if not events:
        title = "Vigía: el sistema medido contra su baseline"
    title = custom_title or title
    fig.suptitle(title, x=0.125, ha="left", fontsize=13, weight="bold")
    fig.savefig(out_path, dpi=150, bbox_inches="tight")

    # Text summary: how long each injected load took to be detected.
    print(f"graph written to {out_path}")
    if not events:
        for start, end, cause, proc in spans:
            print(f"  alert from {start:.1f} to {end:.1f} {unit}, "
                  f"cause: {cause}, program: {proc or '-'}")
        return
    for start, end, label in events:
        hit = next((s for s in spans if s[0] < end and s[1] > start), None)
        if hit:
            print(f"  {label}: injected at {start:.1f}{unit}, alert at "
                  f"{hit[0]:.1f}{unit} (+{hit[0] - start:.1f}{unit}), cleared "
                  f"at {hit[1]:.1f}{unit} (+{hit[1] - end:.1f}{unit} after the "
                  f"load ended), cause: {hit[2]}, program: {hit[3] or '-'}")
        else:
            print(f"  {label}: injected at {start:.1f}{unit}, NOT detected")
    # How close an alert must be to a load to count as caused by it:
    # 30 units of the time axis, as before, but half an hour in hours.
    near = 0.5 if unit == "h" else 30
    outside = [s for s in spans
               if not any(s[0] < e[1] + near and s[1] > e[0] for e in events)]
    print(f"  alerts with no injected load nearby: {len(outside)}")


if __name__ == "__main__":
    main()
