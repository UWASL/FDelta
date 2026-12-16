#!/usr/bin/env bash
# Download and unpack the datasets.
#
#   scripts/download_datasets.sh DEST [NAME ...]
#
# With no NAME, fetches the 10 datasets in the paper. Each dataset is one zip;
# it is checked (unzip tests the checksum of every file in it), unpacked into
# DEST/NAME, and deleted. Datasets already in DEST are skipped, and an
# interrupted download resumes where it stopped. Needs curl and unzip.
#
# Environment:
#   BASE_URL   where the zips are (default below)
#   DL_USER    user name, if the server asks for one
#   DL_PASS    password for DL_USER (asked for if not set)
set -euo pipefail

BASE_URL="${BASE_URL:-https://cs.uwaterloo.ca/~ababa/fdelta-datasets}"
DEST="${1:?usage: $0 DEST [NAME ...]}"
shift
NAMES=("$@")
[[ ${#NAMES[@]} -gt 0 ]] ||
  NAMES=(linux gnu_versions wiki docker maps tpcc redis chrome debian news)

CURL=(curl -fL --retry 3)
if [[ -n "${DL_USER:-}" ]]; then
  if [[ -z "${DL_PASS:-}" ]]; then
    read -rsp "password for $DL_USER: " DL_PASS
    echo
  fi
  CURL+=(-u "$DL_USER:$DL_PASS")
fi

mkdir -p "$DEST"
cd "$DEST"
for name in "${NAMES[@]}"; do
  if [[ -f $name/meta/delta_map.csv ]]; then
    echo "$name: already here, skipping"
    continue
  fi
  zip="${name}_100k.zip"
  echo "$name: downloading"
  "${CURL[@]}" --progress-bar -C - -o "$zip" "$BASE_URL/$zip"
  if ! unzip -tq "$zip" >/dev/null; then
    rm -f "$zip"
    echo "$name: download is corrupt and was deleted; run the script again" >&2
    exit 1
  fi
  unzip -q -o "$zip"
  rm "$zip"
  echo "$name: ok"
done
