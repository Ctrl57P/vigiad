#!/usr/bin/env python3
"""A simple version of the demo graph, for the README.

Usage: plot_simple.py data.csv events.csv output.png

Two panels instead of six:
  1. what I did to the computer (CPU and RAM use, and the loads)
  2. what Vigia decided (the weighted index, its limit and the alerts)
plot.py keeps drawing the complete graph.
"""
import csv
import sys

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt

CPU = "#2a78d6"
RAM = "#8a5cc2"
LOAD = "#eda100"
ALERT = "#e34948"
OK = "#2e9e5b"
INK = "#0b0b0b"
MUTED = "#52514e"
GRID = "#e4e3df"
SURFACE = "#fcfcfb"

# Plain names for the loads of scripts/demo.sh.
NAMES = {
    "CPU todos los núcleos": "CPU al 100 %",
    "RAM retenida": "Ocupar RAM\nsin usarla",
    "Uso intenso normal": "Como\ncompilar",
    "Degradación": "Compu lenta\nde verdad",
}


def number(text):
    return float(text) if text else float("nan")


def main():
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    with open(sys.argv[1], newline="") as f:
        rows = list(csv.DictReader(f))
    with open(sys.argv[2], newline="") as f:
        events = list(csv.DictReader(f))
    t0 = float(rows[0]["time"])
    t = [float(r["time"]) - t0 for r in rows]
    monitor = [i for i, r in enumerate(rows) if r["phase"] == "monitor"]
    if not monitor:
        sys.exit("no monitoring samples: calibration never finished")
    t_ready, t_end = t[monitor[0]], t[-1]
    limit = number(rows[monitor[0]]["threshold"])

    plt.rcParams.update({
        "font.size": 12, "axes.edgecolor": GRID, "text.color": INK,
        "xtick.color": MUTED, "ytick.color": MUTED, "axes.labelcolor": MUTED,
        "axes.facecolor": SURFACE, "figure.facecolor": SURFACE,
        "savefig.facecolor": SURFACE,
    })
    fig, (top, bottom) = plt.subplots(2, 1, figsize=(11, 7.5), sharex=True,
                                      gridspec_kw={"hspace": 0.45})

    # 1. What I did.
    top.plot(t, [number(r["cpu_pct"]) for r in rows], color=CPU, lw=2.5,
             label="CPU")
    top.plot(t, [number(r["mem_pct"]) for r in rows], color=RAM, lw=2.5,
             label="RAM")
    top.set_ylim(0, 115)
    top.set_ylabel("uso (%)")
    top.set_title("1. Lo que le hice a la computadora", loc="left",
                  fontsize=14, weight="bold")
    top.legend(loc="upper right", frameon=False, ncols=2,
               bbox_to_anchor=(1.0, 1.18))

    # 2. What Vigia decided. Linear scale, cut at 3 times the limit: what
    # matters is whether the line is above or below the limit.
    ymax = limit * 3
    index = [min(number(r["index_w"]), ymax * 0.98) for r in rows]
    bottom.plot(t, index, color=INK, lw=2.5)
    bottom.axhline(limit, color=ALERT, lw=1.5, ls="--")
    bottom.annotate("límite: si pasa de aquí, avisa", xy=(t_ready, limit),
                    xytext=(4, 5), textcoords="offset points", ha="left",
                    fontsize=10, color=ALERT)
    bottom.set_ylim(0, ymax)
    bottom.set_ylabel("qué tan raro se ve")
    bottom.set_xlabel("tiempo (segundos)")
    bottom.set_title("2. Lo que decidió Vigía", loc="left", fontsize=14,
                     weight="bold")

    # Alerts: red bars at the top of panel 2. One that starts outside every
    # load gets a label, so it is not hidden.
    loads = [(float(e["start"]) - t0, float(e["end"]) - t0) for e in events]
    start = None
    for i, r in enumerate(rows):
        on = r.get("alert") == "1"
        if on and start is None:
            start = t[i]
        if (not on or i == len(rows) - 1) and start is not None:
            bottom.axvspan(start, t[i], ymin=0.92, ymax=1.0, color=ALERT,
                           lw=0)
            if not any(a <= start <= b + 15 for a, b in loads):
                bottom.text((start + t[i]) / 2, ymax * 0.8,
                            f"alerta extra\n({t[i] - start:.0f} s)",
                            ha="center", fontsize=9, color=ALERT)
            start = None

    for ax in (top, bottom):
        ax.axvspan(0, t_ready, color=GRID, alpha=0.6, lw=0)
        ax.grid(axis="y", color=GRID, lw=0.8)
        ax.set_axisbelow(True)
        ax.spines[["top", "right"]].set_visible(False)
        ax.set_xlim(0, t_end)
    top.text(t_ready / 2, 108, "Aprendiendo\nlo normal", ha="center",
             va="top", fontsize=10, color=MUTED)

    # Each load: its name above, and below whether Vigia alerted.
    for e in events:
        a, b = float(e["start"]) - t0, float(e["end"]) - t0
        alerted = any(r.get("alert") == "1" and a <= t[i] <= b + 15
                      for i, r in enumerate(rows))
        for ax in (top, bottom):
            ax.axvspan(a, b, color=LOAD, alpha=0.2, lw=0)
        top.text((a + b) / 2, 108, NAMES.get(e["label"], e["label"]),
                 ha="center", va="top", fontsize=10)
        bottom.text((a + b) / 2, ymax * 0.8, "avisó" if alerted else "no avisó",
                    ha="center", fontsize=11, weight="bold",
                    color=ALERT if alerted else OK)

    fig.suptitle("Vigía: ¿avisa cuando debe y se calla cuando no?", x=0.125,
                 ha="left", fontsize=16, weight="bold")
    fig.savefig(sys.argv[3], dpi=150, bbox_inches="tight")
    print(f"graph written to {sys.argv[3]}")


if __name__ == "__main__":
    main()
