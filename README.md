# CS268-6G-UAV

CS268 project using ns-3.47 to compare AODV, DSR, and OLSR routing protocols in a UAV ad hoc network.

The simulation implements 3D Random Waypoint mobility and measures packet delivery ratio, average end-to-end delay, and routing control traffic.

## Project structure

- src/: Simulation programs and shared performance metrics.
- scripts/: Experiment runner and result summarization.
- results/: Simulation outputs.


## Requirements

matplotlib is needed for plotting. 

For installation, run the following lines:

```bash
python3 -m venv .venv
source .venv/bin/activate
pip install -r requirements.txt
```

## Folder locations

The commands below assume these folder locations:

- Project: `~/ns3-project/6g-uav`
- ns-3 installation: `~/ns3-project/ns-3.47/ns-3.47`

If downloading the GitHub ZIP, rename the extracted project folder to `6g-uav` and place it under `~/ns3-project/`. If your ns-3 installation is elsewhere, update `NS3_DIR` in `scripts/run.sh`.

## Patch

Due to initial DSR route errors that resulted in postponed or dropped packets, a patch was implemented to change how DSR handles a retry timer after a route error. 

Before, another error canceled the pending retry and restarted the wait. Now, DSR lets it run until the deadline. 

To apply this patch, run the following commands:

```bash
cd ~/ns3-project/ns-3.47/ns-3.47
patch -p1 --dry-run < ~/ns3-project/6g-uav/patches/dsr-retry-timer.patch
patch -p1 < ~/ns3-project/6g-uav/patches/dsr-retry-timer.patch
```
This modifies the ns-3 installation and should be applied once, before running the experiments.

## Running The experiment

Use the created run.sh script to perform the UAV simulation tests.

```bash
bash ~/ns3-project/6g-uav/scripts/run.sh
```

## Summarizing and Plotting the results

The commands below regenerate the summary tables and plots from the submitted final results from batch-mac-q2WKro. To analyze a new experiment batch, replace that folder name with the name printed by run.sh.

```bash
cd ~/ns3-project/6g-uav

python3 scripts/summarize.py results/raw/batch-mac-q2WKro

python3 scripts/plot_results.py \
  results/summary/batch-mac-q2WKro-summary.csv
```

## Reference

"Performance Evaluation of Routing Protocol for 6G UAV Communication Networks," IEEE VTC2024-Spring.
DOI: 10.1109/VTC2024-Spring62846.2024.10683157

This project is an independent reproduction. Assumptions and implementation differences may produce results that differ from the paper.
