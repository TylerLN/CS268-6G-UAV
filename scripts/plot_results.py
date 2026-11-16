#!/usr/bin/env python3
"""
Usage: python3 scripts/plot_results.py results/summary/BATCH-summary.csv
"""

import argparse
import csv
import math
from pathlib import Path

import matplotlib
matplotlib.use("Agg")  
import matplotlib.pyplot as plt


PROTOCOLS = ("AODV", "DSR", "OLSR")
COLORS = {"AODV": "#0072B2", "DSR": "#D55E00", "OLSR": "#009E73"}
MARKERS = {"AODV": "o", "DSR": "s", "OLSR": "^"}
METRICS = (
    ("mean_control_ip_bytes", "Routing overhead (bytes)", "routing_overhead"),
    ("mean_delay_s_successful_runs", "Average End-to-End delay (s)", "end_to_end_delay"),
    ("mean_pdr_pct", "Packet delivery ratio (%)", "packet_delivery_ratio"),
)
FIELDS = (
    "protocol", "uavs", "duration_s", "seed", "runs", "runs_with_delivery",
    "measurement_version", "delay_measurement", "runs_with_mac_delivery", "runs_with_delay",
) + tuple(m[0] for m in METRICS)


def number(value):
    """Preserve unavailable delay as missing rather than plotting it as zero."""
    return math.nan if value.strip().lower() in ("", "none", "nan", "n/a", "na") else float(value)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("summary", type=Path, help="Summary CSV from summarize.py")
    parser.add_argument("--output-dir", type=Path, help="Optional destination folder")
    args = parser.parse_args()
    with args.summary.open(newline="", encoding="utf-8-sig") as source:
        reader = csv.DictReader(source)
        missing = set(FIELDS) - set(reader.fieldnames or [])
        if missing:
            parser.error("Missing summary columns: " + ", ".join(sorted(missing)))
        rows = list(reader)
    if not rows:
        parser.error("The summary CSV has no results.")

    if any(r["measurement_version"] != "fixed_udp_mac_v1" or
           r["delay_measurement"] != "source_mactx_to_destination_macrx" for r in rows):
        parser.error("Use a fixed_udp_mac_v1 summary with source MacTx -> destination MacRx timing.")
    # Avoid combining experiments with different durations or seeds in one line.
    if len({(float(r["duration_s"]), int(r["seed"])) for r in rows}) != 1:
        parser.error("Use a summary with one simulation duration and one seed.")
    seen = set()
    for row in rows:
        row["protocol"] = row["protocol"].strip().upper()
        if row["protocol"] not in PROTOCOLS:
            parser.error("Unknown protocol: " + row["protocol"])
        key = (row["protocol"], int(row["uavs"]))
        if key in seen:
            parser.error(f"Duplicate summary result: {key}")
        seen.add(key)
    destination = args.output_dir or args.summary.resolve().parent.parent / "plots" / args.summary.stem
    destination.mkdir(parents=True, exist_ok=True)
    groups = {p: sorted((r for r in rows if r["protocol"] == p), key=lambda r: int(r["uavs"])) for p in PROTOCOLS}
    counts = sorted({int(r["uavs"]) for r in rows})
    for protocol, group in groups.items():
        if {int(r["uavs"]) for r in group} != set(counts):
            print(f"Warning: {protocol} is missing results for some UAV counts.")
    duration = float(rows[0]["duration_s"])
    seed = int(rows[0]["seed"])
    run_counts = sorted({int(r["runs"]) for r in rows})
    runs_text = ", ".join(map(str, run_counts))
    subtitle = f"Duration: {duration:g} s; seed: {seed}; runs per point: {runs_text}"
    plt.rcParams.update({"font.size": 11, "axes.spines.top": False, "axes.spines.right": False})

    # Three comparison graphs with the same units as the paper.
    for field, label, filename in METRICS:
        fig, ax = plt.subplots(figsize=(8, 5.5), layout="constrained")
        for protocol, group in groups.items():
            if group:
                ax.plot([int(r["uavs"]) for r in group], [number(r[field]) for r in group],
                        label="DSR (patched)" if protocol == "DSR" else protocol, color=COLORS[protocol], marker=MARKERS[protocol], linewidth=1.8)
        ax.set(xlabel="Number of UAVs", ylabel=label, title=label)
        ax.set_xticks(counts)
        ax.set_ylim(bottom=0)
        if field == "mean_pdr_pct":
            ax.set_ylim(0, 100)
        ax.ticklabel_format(axis="y", style="plain", useOffset=False)
        ax.grid(alpha=0.25)
        ax.legend()
        fig.suptitle(subtitle, fontsize=9)
        for extension in ("png", "pdf"):
            fig.savefig(destination / f"{filename}.{extension}", dpi=300)
        plt.close(fig)

    # Tables retain numeric precision in CSV and use rounded display values in PNG.
    for protocol, group in groups.items():
        if not group:
            continue
        with (destination / f"{protocol.lower()}_table.csv").open("w", newline="", encoding="utf-8") as target:
            writer = csv.DictWriter(target, fieldnames=FIELDS, extrasaction="ignore")
            writer.writeheader()
            writer.writerows(group)
        cells = []
        for row in group:
            delay = number(row["mean_delay_s_successful_runs"])
            cells.append([row["uavs"], row["runs"], row["runs_with_mac_delivery"],
                          f"{number(row['mean_pdr_pct']):.2f}",
                          "N/A" if math.isnan(delay) else f"{delay:.6f}",
                          f"{number(row['mean_control_ip_bytes']):,.2f}"])
        fig, ax = plt.subplots(figsize=(12, max(3.6, 1.8 + len(cells) * 0.4)))
        ax.axis("off")
        table = ax.table(cellText=cells, colLabels=["UAVs", "Runs", "Runs with\nMAC delivery", "PDR (%)", "MAC-to-MAC\ndelay (s)", "Routing overhead\n(bytes)"],
                         cellLoc="center", loc="center")
        table.auto_set_font_size(False)
        table.set_fontsize(10)
        table.scale(1, 1.9)
        for (index, _), cell in table.get_celld().items():
            cell.set_edgecolor("#D0D7DE")
            if index == 0:
                cell.set_facecolor(COLORS[protocol])
                cell.set_text_props(color="white", weight="bold")
            elif index % 2 == 0:
                cell.set_facecolor("#F3F5F7")
        display_name = "DSR (patched)" if protocol == "DSR" else protocol
        ax.set_title(f"{display_name} results\n{subtitle}", pad=18)
        fig.text(0.5, 0.015,
                 "Delay: first source MacTx to first destination MacRx; means across runs with MAC delivery.\n"
                 "Overhead: standalone routing control bytes including IP headers.",
                 ha="center", fontsize=9)
        fig.savefig(destination / f"{protocol.lower()}_table.png", dpi=300, bbox_inches="tight")
        plt.close(fig)

    (destination / "measurement_notes.txt").write_text(
        f"Source summary: {args.summary.resolve()}\n{subtitle}\n"
        "Measurement version: fixed_udp_mac_v1.\n"
        "Delay: first source MacTx (before MAC enqueue) to first destination MacRx (before upward IP delivery).\n"
        "PDR and routing overhead are run means from summarize.py.\n"
        "Delay is an unweighted mean of run MAC delays for runs with MAC delivery only.\n"
        "The MAC delay population is unique MAC receptions; PDR uses application receptions.\n"
        "DSR (patched) labels refer to the local retry-timer patch used for this experiment batch.\n"
        "N/A delay is missing, not zero; missing values create gaps in delay curves.\n"
        "Routing overhead counts standalone routing control transmissions at IP level.\n"
        "It excludes MAC overhead and DSR source-route headers in data packets.\n"
        "No confidence intervals are inferred from the summary means.\n",
        encoding="utf-8")
    print(f"Graphs and protocol tables saved to: {destination.resolve()}")


if __name__ == "__main__":
    main()
