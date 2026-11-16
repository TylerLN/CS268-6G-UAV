#!/usr/bin/env bash
set -euo pipefail

PROJECT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
NS3_DIR="$HOME/ns3-project/ns-3.47/ns-3.47"

DURATION=3000
RUNS=3
UAV_COUNTS=(20 30 40 50 60 70 80 90 100)
PROTOCOLS=(aodv dsr olsr)

# Keep MAC-delay experiments separate from previous results.
mkdir -p "$PROJECT_DIR/results/raw"
RESULTS_DIR="$(mktemp -d "$PROJECT_DIR/results/raw/batch-mac-XXXXXX")"

cp "$PROJECT_DIR/src/performance_metrics.h" "$NS3_DIR/scratch/"

cd "$NS3_DIR"

for protocol in "${PROTOCOLS[@]}"; do
    cp "$PROJECT_DIR/src/uav-${protocol}.cc" "$NS3_DIR/scratch/"

    # Build only this program, using one compilation job.
    ./ns3 build "uav-${protocol}" -j 1

    for count in "${UAV_COUNTS[@]}"; do
        for ((run=1; run<=RUNS; run++)); do
            echo "Running $protocol: $count UAVs, run $run"

            ./ns3 run --no-build \
                --cwd="$RESULTS_DIR" \
                "scratch/uav-${protocol} --nUavs=$count --simulationTime=$DURATION --runNumber=$run"

            # Confirm this result uses the new MAC-delay measurement.
            result="$RESULTS_DIR/${protocol}-${count}uavs-$((DURATION * 1000))ms-run${run}.csv"

            if ! grep -q ',fixed_udp_mac_v1,' "$result"; then
                echo "Unexpected measurement version: $result" >&2
                exit 1
            fi
        done
    done
done

echo "Batch complete. Results saved in: $RESULTS_DIR"