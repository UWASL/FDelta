#!/usr/bin/env bash
# Run every encoder on every dataset, write results/results.csv, print the
# tables and draw Figures 10 and 13 into results/.
#
#   scripts/run_all.sh DATASETS_ROOT [PAIRS]
#
# DATASETS_ROOT holds one directory per dataset (linux, gnu_versions, ...).
# PAIRS limits the pairs per dataset (default: all).
# Set ENCODERS or DATASETS to run a subset, e.g. ENCODERS="fdelta gdelta".
# Set VERIFY=1 to also decode every delta and check it. Set CORE to pick the
# core to pin to (default 2).
set -euo pipefail

ROOT="${1:?usage: $0 DATASETS_ROOT [PAIRS]}"
PAIRS="${2:-}"
ENCODERS=(${ENCODERS:-fdelta gdelta edelta ddelta xdelta zdelta})
DATASETS=(${DATASETS:-linux gnu_versions wiki docker maps tpcc redis chrome debian news})

cd "$(dirname "$0")/.."
BIN=build/delta_bench
[[ -x $BIN ]] || { echo "build first: make" >&2; exit 1; }

missing=()
for ds in "${DATASETS[@]}"; do
  [[ -f $ROOT/$ds/meta/delta_map.csv ]] || missing+=("$ds")
done
if [[ ${#missing[@]} -gt 0 ]]; then
  echo "not found in $ROOT: ${missing[*]}" >&2
  echo "download them, or leave them out with DATASETS=\"...\"" >&2
  exit 1
fi

# Pin to one core if taskset is available, so runs are comparable.
PIN=""
command -v taskset >/dev/null && PIN="taskset -c ${CORE:-2}"

mkdir -p results/logs
CSV=results/results.csv
echo "dataset,encoder,pairs,input_bytes,delta_bytes,encode_s,throughput_mb_s,dce_pct" > "$CSV"

for ds in "${DATASETS[@]}"; do
  for enc in "${ENCODERS[@]}"; do
    log="results/logs/${ds}_${enc}.txt"
    echo "$(date +%H:%M:%S)  $ds  $enc"
    $PIN "$BIN" -e "$enc" -d "$ROOT/$ds" ${PAIRS:+-n "$PAIRS"} \
      ${VERIFY:+--verify} > "$log"
    awk -v ds="$ds" -v enc="$enc" '
      /^pairs:/       {p=$2}  /^input_bytes:/ {i=$2}  /^delta_bytes:/ {d=$2}
      /^encode_s:/    {s=$2}  /^throughput:/  {t=$2}  /^dce:/         {c=$2}
      END {print ds "," enc "," p "," i "," d "," s "," t "," c}' "$log" >> "$CSV"
  done
done

echo "wrote $CSV"
python3 scripts/summarize.py "$CSV"
python3 scripts/plot_results.py "$CSV"
