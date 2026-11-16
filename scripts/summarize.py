import argparse
import csv
import math
import statistics
from collections import defaultdict
from pathlib import Path


def delay_value(row, column, received):
    value = row[column].strip()
    if received == 0:
        if value:
            raise ValueError(f"{column} must be blank when no packets arrived")
        return None
    if not value:
        raise ValueError(f"{column} is missing despite received packets")
    number = float(value)
    if not math.isfinite(number) or number < 0:
        raise ValueError(f"Invalid {column}: {value}")
    return number


def average(values):
    available = [value for value in values if value is not None]
    return statistics.mean(available) if available else ""


def main():
    project_dir = Path(__file__).resolve().parent.parent
    parser = argparse.ArgumentParser(description="Average runs without mixing delay measurements.")
    parser.add_argument("batch", nargs="?", type=Path,
                        help="Batch folder; defaults to the most recently modified batch")
    args = parser.parse_args()
    batch = args.batch
    if batch is None:
        batches = [path for path in (project_dir / "results/raw").glob("batch-*") if path.is_dir()]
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
    methods = set()
    for filename in files:
        try:
            with filename.open(newline="", encoding="utf-8-sig") as file:
                records = list(csv.DictReader(file))
            if len(records) != 1:
                raise ValueError("Expected exactly one result row per experiment file")
            row = records[0]
            version = row["measurement_version"]
            received = int(row["packets_received"])
            if received < 0:
                raise ValueError("Negative received-packet count")

            if version == "fixed_udp_mac_v1":
                method = "source_mactx_to_destination_macrx"
                if row["delay_measurement"] != method:
                    raise ValueError("Unexpected MAC delay definition")
                if int(row["mac_tracking_errors"]) != 0:
                    raise ValueError("MAC tracking errors were recorded")
                mac_received = int(row["mac_rx_unique_packets"])
                if mac_received < 0:
                    raise ValueError("Negative MAC received-packet count")
                primary = delay_value(row, "mean_delay_s", mac_received)
                explicit_mac = delay_value(row, "mac_to_mac_mean_delay_s", mac_received)
                if primary is not None and not math.isclose(primary, explicit_mac, rel_tol=1e-9, abs_tol=1e-12):
                    raise ValueError("Primary delay does not match the MAC delay column")
                app_delay = delay_value(row, "application_mean_delay_s", received)
            elif version == "fixed_udp_v2":
                method = "application_to_application"
                if row.get("delay_measurement", method) != method:
                    raise ValueError("Unexpected application delay definition")
                mac_received = None
                primary = delay_value(row, "mean_delay_s", received)
                app_delay = primary
            else:
                raise ValueError(f"Unsupported measurement version: {version!r}")

            key = (row["protocol"], int(row["uavs"]), float(row["duration_s"]), int(row["seed"]))
            identity = (*key, int(row["run"]))
            if identity in seen:
                raise ValueError(f"Duplicate experiment: {identity}")
            seen.add(identity)
            methods.add((version, method))
            pdr = float(row["pdr_pct"]) if row["pdr_pct"].strip() else None
            if pdr is not None and (not math.isfinite(pdr) or not 0 <= pdr <= 100):
                raise ValueError("PDR must be between 0 and 100")
            row.update(_delay=primary, _app_delay=app_delay, _mac_received=mac_received,
                       _received=received, _pdr=pdr,
                       _control_packets=int(row["control_tx_packets"]),
                       _control_bytes=int(row["control_ip_bytes"]))
            if min(row["_control_packets"], row["_control_bytes"]) < 0:
                raise ValueError("Negative routing control count")
            groups[key].append(row)
        except (KeyError, TypeError, ValueError) as error:
            parser.error(f"{filename.name}: {error}")

    if len(methods) != 1:
        parser.error("Mixed measurement versions or delay definitions. Summarize each batch separately.")
    version, method = next(iter(methods))
    print(f"Delay measurement: {method}; version: {version}")

    columns = [
        "protocol", "uavs", "duration_s", "seed", "runs", "runs_with_delivery",
        "mean_pdr_pct", "mean_delay_s_successful_runs", "mean_control_tx_packets",
        "mean_control_ip_bytes", "measurement_version", "delay_measurement",
        "runs_with_mac_delivery", "runs_with_delay", "mean_application_delay_s_successful_runs",
    ]
    summaries = []
    for key, rows in sorted(groups.items()):
        protocol, uavs, duration, seed = key
        summaries.append({
            "protocol": protocol, "uavs": uavs, "duration_s": duration, "seed": seed,
            "runs": len(rows),
            "runs_with_delivery": sum(row["_received"] > 0 for row in rows),
            "mean_pdr_pct": average(row["_pdr"] for row in rows),
            "mean_delay_s_successful_runs": average(row["_delay"] for row in rows),
            "mean_control_tx_packets": statistics.mean(row["_control_packets"] for row in rows),
            "mean_control_ip_bytes": statistics.mean(row["_control_bytes"] for row in rows),
            "measurement_version": version, "delay_measurement": method,
            "runs_with_mac_delivery": (sum(row["_mac_received"] > 0 for row in rows)
                                       if version == "fixed_udp_mac_v1" else ""),
            "runs_with_delay": sum(row["_delay"] is not None for row in rows),
            "mean_application_delay_s_successful_runs": average(row["_app_delay"] for row in rows),
        })

 
    summary_dir = project_dir / "results/summary"
    summary_dir.mkdir(parents=True, exist_ok=True)
    output_file = summary_dir / f"{batch.name}-summary.csv"
    with output_file.open("w", newline="", encoding="utf-8") as file:
        writer = csv.DictWriter(file, fieldnames=columns)
        writer.writeheader()
        for summary in summaries:
            writer.writerow(summary)
            print(summary)
    print(f"Summary saved to: {output_file}")


if __name__ == "__main__":
    main()
