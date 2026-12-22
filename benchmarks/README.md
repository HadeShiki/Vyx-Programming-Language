# Vyx benchmarks

Repeatable VM and GC benchmarks. Each program prints a checksum and exits with code 0, so the runner can detect failures.

## Run

```
python benchmarks/run_benchmarks.py
```

Compare two executables (for example a baseline build and a current build):

```
python benchmarks/run_benchmarks.py --baseline path/to/vyx_baseline.exe --current build/release/vyx.exe --repeats 7
```

Options:

- `--benchmarks loops,alloc,calls,live_memory` selects benchmarks.
- `--repeats N` sets measured runs per benchmark (default 5).
- `--warmup N` sets warmup runs before measuring (default 1).
- `--json results.json` writes all samples and medians.

## Metrics

The runner uses a Windows job object to measure each process exactly:

- `wall`: wall-clock time in milliseconds.
- `cpu`: user + kernel CPU time of the process in milliseconds.
- `peak`: peak process memory (`PeakProcessMemoryUsed`) in MB.

Each value is the median of all measured runs. The runner alternates baseline and current order when a baseline is given.

## Benchmarks

- `loops.vyx`: arithmetic loop and bytecode dispatch.
- `alloc.vyx`: repeated array creation, element writes, and GC pressure.
- `calls.vyx`: repeated function calls with arguments.
- `live_memory.vyx`: many live nested arrays to measure peak memory.

On non-Windows systems the runner falls back to wall time only; CPU and memory are reported as `NaN`.
