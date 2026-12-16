#!/usr/bin/env bash
# Build, make a small synthetic dataset, and run every encoder on it with
# round-trip checking. Takes a minute or two.
set -euo pipefail
cd "$(dirname "$0")/.."

make -j"$(nproc)"
[[ -d sample ]] || python3 scripts/make_sample_dataset.py sample 2000

for enc in fdelta gdelta edelta ddelta xdelta zdelta; do
  build/delta_bench -e "$enc" -d sample --verify | \
    awk -v e="$enc" '/^throughput:/{t=$2} /^dce:/{d=$2} /^round_trip:/{r=$2}
                     END{printf "%-8s %9.1f MB/s   DCE %6.2f %%   round trip %s\n", e, t, d, r}'
done
