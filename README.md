# BTC order book simulator

`python -m hlsim replay` replays the [bundled five-minute recording](data/btc_20261202T1200_5m/MANIFEST.md) and compares the result with the final snapshot. `python -m hlsim demo` runs the trained SAC market maker and a random bot on that recording. Build the Windows executables first with `make`. Replay then needs only Python 3.

To build, run `make` with MinGW g++ on your PATH and zstd installed under `C:/msys64/ucrt64`. For the demo and evaluation, download the [trained SAC model](https://github.com/catears124/hlsim/releases/download/v1.0/sac_mm.zip) into `build/sac_mm.zip` after building, or train your own with `python -m hlsim train`. See [REPORT.md](REPORT.md) for the data structures and results.
