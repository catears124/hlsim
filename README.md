# BTC order book simulator

- `make` included to build (minGW g++ on PATH, zstd installed under `C:/msys64/ucrt64`)
- `python -m hlsim replay` replays the bundled five-minute recording and compares the result with the final snapshot
- `python -m hlsim demo` runs the model and a random bot on that recording

To start, download the [trained SAC market maker model](https://github.com/catears124/hlsim/releases/download/v1.0/sac_mm.zip) into `build/sac_mm.zip` after building, or train your own with `python -m hlsim train`. 


## [Video Demo](https://www.youtube.com/watch?v=ocKlxyJ2LXU)
## [Report](Report.pdf)
