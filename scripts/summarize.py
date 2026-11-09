import argparse
import csv
import statistics
from collections import defaultdict
from pathlib import Path


def main():
    project_dir = Path(__file__).resolve().parent.parent

    parser = argparse.ArgumentParser()
    parser.add_argument(
        "batch",
        nargs="?",
        type=Path,
        help="Batch folder; defaults to the most recently modified batch",
    )
    args = parser.parse_args()

    batch = args.batch
    if batch is None:
        batches = [
            path
            for path in (project_dir / "results" / "raw").glob("batch-*")
            if path.is_dir()
        ]
        if not batches:
            parser.error("No batch folders found.")

        batch = max(batches, key=lambda path: path.stat().st_mtime)

    batch = batch.resolve()
    files = sorted(batch.glob("*.csv"))

    if not files:
        parser.error(f"No CSV files found in {batch}")

    print(f"Reading batch: {batch}")

    groups = defaultdict(list)
    seen = set()

    for filename in files:
        with filename.open(newline="") as file:
            for row in csv.DictReader(file):
                key = (
                    row["protocol"],
                    int(row["uavs"]),
                    float(row["duration_s"]),
                    int(row["seed"]),
                )
                identity = (*key, int(row["run"]))

                if identity in seen:
                    raise ValueError(f"Duplicate experiment: {identity}")

                seen.add(identity)
                groups[key].append(row)

    summary_dir = project_dir / "results" / "summary"
    summary_dir.mkdir(parents=True, exist_ok=True)
    output_file = summary_dir / f"{batch.name}-summary.csv"

    columns = [
        "protocol",
        "uavs",
        "duration_s",
        "seed",
        "runs",
        "runs_with_delivery",
        "mean_pdr_pct",
        "mean_delay_s_successful_runs",
        "mean_control_tx_packets",
        "mean_control_ip_bytes",
    ]

    with output_file.open("w", newline="") as file:
        writer = csv.DictWriter(file, fieldnames=columns)
        writer.writeheader()

        for key, rows in sorted(groups.items()):
            protocol, uavs, duration, seed = key

            pdr_values = [float(row["pdr_pct"]) for row in rows
                          if row["pdr_pct"].strip()]
            delays = [float(row["mean_delay_s"]) for row in rows
                      if row["mean_delay_s"].strip()]

            summary = {
                "protocol": protocol,
                "uavs": uavs,
                "duration_s": duration,
                "seed": seed,
                "runs": len(rows),
                "runs_with_delivery": sum(
                    int(row["packets_received"]) > 0 for row in rows
                ),
                "mean_pdr_pct": (
                    statistics.mean(pdr_values) if pdr_values else ""
                ),
                "mean_delay_s_successful_runs": (
                    statistics.mean(delays) if delays else ""
                ),
                "mean_control_tx_packets": statistics.mean(
                    int(row["control_tx_packets"]) for row in rows
                ),
                "mean_control_ip_bytes": statistics.mean(
                    int(row["control_ip_bytes"]) for row in rows
                ),
            }

            writer.writerow(summary)
            print(summary)

    print(f"Summary saved to: {output_file}")


if __name__ == "__main__":
    main()