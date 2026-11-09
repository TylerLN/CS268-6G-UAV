#!/usr/bin/env bash
set -euo pipefail

# Locate this project and the working ns-3 installation.
PROJECT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
NS3_DIR="$HOME/ns3-project/ns-3.47/ns-3.47"

DURATION=3000
RUNS=1
UAV_COUNTS=(20 30 40 50 60 70 80 90 100)
PROTOCOLS=(aodv dsr olsr)

# Keep each batch in a separate results directory.
mkdir -p "$PROJECT_DIR/results/raw"
RESULTS_DIR="$(mktemp -d "$PROJECT_DIR/results/raw/batch-XXXXXX")"

# Copy the shared metrics code.
cp "$PROJECT_DIR/src/performance_metrics.h" "$NS3_DIR/scratch/"

cd "$NS3_DIR"

for protocol in "${PROTOCOLS[@]}"; do
    cp "$PROJECT_DIR/src/uav-${protocol}.cc" "$NS3_DIR/scratch/"

    for count in "${UAV_COUNTS[@]}"; do
        for ((run=1; run<=RUNS; run++)); do
            echo "Running $protocol: $count UAVs, run $run"

            ./ns3 run \
                --cwd="$RESULTS_DIR" \
                "scratch/uav-${protocol} --nUavs=$count --simulationTime=$DURATION --runNumber=$run"
        done
    done
done

echo "Batch complete. Results saved in: $RESULTS_DIR"