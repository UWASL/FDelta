# FDelta: Fast Delta Encoding for Deduplication Systems

Artifact for the paper:

>  FDelta: Fast Delta Encoding for Deduplication Systems. In *25th USENIX Conference on File and Storage Technologies (FAST '27)*, 2027.

```bibtex
@inproceedings{fdelta-fast27,
  author    = {Abdelrahman Baba and Ahmed Alquraan and Samer Al-Kiswany},
  title     = {{FDelta}: Fast Delta Encoding for Deduplication Systems},
  booktitle = {25th USENIX Conference on File and Storage Technologies (FAST '27)},
  year      = {2027},
  publisher = {USENIX Association}
}
```

It contains:

- FDelta, our delta encoder (`fdelta/`)
- the five baselines from the paper: GDelta, EDelta, DDelta, XDelta and ZDelta (`baselines/`)
- `delta_bench`, a benchmark that runs any of the six encoders and reports encode throughput and delta compression efficiency (DCE)


## Requirements

- `g++` with C++17 support (tested with GCC 11.4), `make`, `python3`
- `curl` and `unzip`, to download the datasets
- 20 GB of free disk for the datasets

On Ubuntu, install `curl` and `unzip` with:

```bash
sudo apt-get update
sudo apt-get install -y curl unzip
```

Throughput depends on the CPU, so your speed up might not match the speed up reported exactly. Nonetheless, FDelta should be is the fastest encoder on every dataset.

## Reproducing the results

1. The steps below put the datasets in `~/fdelta-data`

2. The whole thing takes about 30 minutes.

### Step 1: build and check (under a minute)

From the repo root run:
```bash
scripts/smoke_test.sh
```

This compiles `build/delta_bench`, writes a small sample dataset to `sample/` with `scripts/make_sample_dataset.py`, and runs every encoder on it. Each encoder also decodes its deltas and checks them against the input. 

```
fdelta      1468.8 MB/s   DCE  96.31 %   round trip ok
gdelta       164.8 MB/s   DCE  96.20 %   round trip ok
edelta       411.8 MB/s   DCE  95.64 %   round trip ok
ddelta       243.5 MB/s   DCE  95.41 %   round trip ok
xdelta       312.1 MB/s   DCE  96.53 %   round trip ok
zdelta        34.3 MB/s   DCE  98.32 %   round trip ok
```

The step worked if every line says `round trip ok`. the MB/s values will differ on your machine.

The sample data only tests that everything works. It is not one of the paper's datasets.

### Step 2: download the datasets (about 6 minutes)

The paper's datasets are about 2.5 TB in total, which we are unable to host. We provide a subset of each one instead, which is enough to support the paper's claims.

```bash
DL_USER=fast DL_PASS=***** scripts/download_datasets.sh ~/fdelta-data
```

The real password must replace ***** in the command above. The password will be provided in our artifacts submission.

This downloads the 10 datasets in Table 1 of the paper. For each one it downloads a zip, unpacks it into `~/fdelta-data/<name>`, and deletes the zip. It prints `<name>: ok` for each dataset.

The time depends on your connection.


The files can also be downloaded by hand from https://cs.uwaterloo.ca/~ababa/fdelta-datasets/ (same login).


Every dataset directory has the same layout:

```
~/fdelta-data/linux/
  chunks/<hash>            one file per chunk
  meta/delta_map.csv       one line per pair
```

### Step 3: run the benchmark (about 10 minutes)

```bash
scripts/run_all.sh ~/fdelta-data
```

This runs all 6 encoders on all 10 datasets, one run at a time, pinned to CPU core 2 (set `CORE=5`, for example, to use another). 

It writes:

- `results/results.csv`: one line per dataset and encoder
- `results/figure10_throughput.svg` and `results/figure13_dce.svg`: the figures described in step 4
- `results/logs/<dataset>_<encoder>.txt`: the full output of each run

### Step 4: Understanding the output

`run_all.sh` prints the results and draws two figures when it finishes. To do both again later:

```bash
python3 scripts/summarize.py results/results.csv
python3 scripts/plot_results.py results/results.csv
```

`plot_results.py` draws the same data as the paper's two main figures. Open both figures in a web browser and compare each one with the matching figure in the paper:

- `results/figure10_throughput.svg`: encoding throughput per dataset, in GB/s. Compare it with **Figure 10** in the paper. 
- `results/figure13_dce.svg`: DCE per dataset. Compare it with **Figure 13** in the paper.

Throughput depends on the CPU, and these datasets are subsets of the paper's (step 2), so DCE also differs slightly. The shape should be the same: which encoder is fastest, and roughly by how much.

If your figures match the paper's in this way, with FDelta the fastest encoder on every dataset in Figure 10 and its DCE close to the baselines' in Figure 13, this confirms the paper's main claim: FDelta encodes faster than all five baselines.

## Code layout

```
fdelta/fdelta.cc          FDelta encoder and decoder
fdelta/fdelta_internal.h  compare primitives, gear table, delta format
src/bench.cc              delta_bench
src/encoders.cc           adapters from each encoder's API to the benchmark
src/encoder.h             shared buffers and the LZ4 pass
baselines/                GDelta, EDelta, DDelta, XDelta (xdelta3), ZDelta
scripts/                  smoke test, dataset download, full run, summary, figures, sample data generator
```

## License

Our code is under the MIT license in `LICENSE`. The other baselines and libraries are copies of other projects and keep their own licenses. `THIRD_PARTY.md` lists where each one comes from.
