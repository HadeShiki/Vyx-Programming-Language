#!/usr/bin/env python3
import argparse
import ctypes
import json
import statistics
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DEFAULT_BENCHMARKS = ["loops", "alloc", "calls", "live_memory", "closures", "strings", "dicts", "structs", "recursion"]


class LargeInteger(ctypes.Union):
    _fields_ = [
        ("LowPart", ctypes.c_uint32),
        ("HighPart", ctypes.c_int32),
        ("QuadPart", ctypes.c_int64),
    ]


class JobBasicAccounting(ctypes.Structure):
    _fields_ = [
        ("TotalUserTime", LargeInteger),
        ("TotalKernelTime", LargeInteger),
        ("ThisPeriodTotalUserTime", LargeInteger),
        ("ThisPeriodTotalKernelTime", LargeInteger),
        ("TotalPageFaultCount", ctypes.c_uint32),
        ("TotalProcesses", ctypes.c_uint32),
        ("ActiveProcesses", ctypes.c_uint32),
        ("TotalTerminatedProcesses", ctypes.c_uint32),
    ]


class BasicLimitInformation(ctypes.Structure):
    _fields_ = [
        ("PerProcessUserTimeLimit", LargeInteger),
        ("PerJobUserTimeLimit", LargeInteger),
        ("LimitFlags", ctypes.c_uint32),
        ("MinimumWorkingSetSize", ctypes.c_size_t),
        ("MaximumWorkingSetSize", ctypes.c_size_t),
        ("ActiveProcessLimit", ctypes.c_uint32),
        ("Affinity", ctypes.c_void_p),
        ("PriorityClass", ctypes.c_uint32),
        ("SchedulingClass", ctypes.c_uint32),
    ]


class IoCounters(ctypes.Structure):
    _fields_ = [
        ("ReadOperationCount", ctypes.c_uint64),
        ("WriteOperationCount", ctypes.c_uint64),
        ("OtherOperationCount", ctypes.c_uint64),
        ("ReadTransferCount", ctypes.c_uint64),
        ("WriteTransferCount", ctypes.c_uint64),
        ("OtherTransferCount", ctypes.c_uint64),
    ]


class ExtendedLimitInformation(ctypes.Structure):
    _fields_ = [
        ("BasicLimitInformation", BasicLimitInformation),
        ("IoInfo", IoCounters),
        ("ProcessMemoryLimit", ctypes.c_size_t),
        ("JobMemoryLimit", ctypes.c_size_t),
        ("PeakProcessMemoryUsed", ctypes.c_size_t),
        ("PeakJobMemoryUsed", ctypes.c_size_t),
    ]


def win_kernel32():
    if sys.platform != "win32":
        return None
    kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel32.CreateJobObjectW.restype = ctypes.c_void_p
    kernel32.CreateJobObjectW.argtypes = [ctypes.c_void_p, ctypes.c_wchar_p]
    kernel32.AssignProcessToJobObject.restype = ctypes.c_int
    kernel32.AssignProcessToJobObject.argtypes = [ctypes.c_void_p, ctypes.c_void_p]
    kernel32.OpenProcess.restype = ctypes.c_void_p
    kernel32.OpenProcess.argtypes = [ctypes.c_uint32, ctypes.c_int, ctypes.c_uint32]
    kernel32.QueryInformationJobObject.restype = ctypes.c_int
    kernel32.QueryInformationJobObject.argtypes = [
        ctypes.c_void_p, ctypes.c_int, ctypes.c_void_p, ctypes.c_uint32,
        ctypes.POINTER(ctypes.c_uint32),
    ]
    kernel32.CloseHandle.restype = ctypes.c_int
    kernel32.CloseHandle.argtypes = [ctypes.c_void_p]
    return kernel32


def run_once_windows(kernel32, exe, script):
    job = kernel32.CreateJobObjectW(None, None)
    if not job:
        raise OSError("CreateJobObjectW failed")
    start = time.perf_counter()
    proc = subprocess.Popen(
        [str(exe), "run", str(script)],
        cwd=str(ROOT),
        stdout=subprocess.DEVNULL,
        stderr=subprocess.PIPE,
    )
    process_handle = kernel32.OpenProcess(0x0100 | 0x0001 | 0x1000, 0, proc.pid)
    assigned = False
    if process_handle:
        assigned = bool(kernel32.AssignProcessToJobObject(job, process_handle))
        kernel32.CloseHandle(process_handle)
    try:
        _, stderr = proc.communicate(timeout=120)
    except subprocess.TimeoutExpired:
        proc.kill()
        proc.communicate()
        kernel32.CloseHandle(job)
        raise
    elapsed_ms = (time.perf_counter() - start) * 1000.0
    if proc.returncode != 0:
        kernel32.CloseHandle(job)
        raise RuntimeError(f"{script.name} failed with code {proc.returncode}: {stderr.decode(errors='replace')}")
    if not assigned:
        kernel32.CloseHandle(job)
        raise OSError("AssignProcessToJobObject failed")

    accounting = JobBasicAccounting()
    returned = ctypes.c_uint32()
    if not kernel32.QueryInformationJobObject(
        job, 1, ctypes.byref(accounting), ctypes.sizeof(accounting), ctypes.byref(returned)
    ):
        kernel32.CloseHandle(job)
        raise OSError("QueryInformationJobObject accounting failed")
    limits = ExtendedLimitInformation()
    if not kernel32.QueryInformationJobObject(
        job, 9, ctypes.byref(limits), ctypes.sizeof(limits), ctypes.byref(returned)
    ):
        kernel32.CloseHandle(job)
        raise OSError("QueryInformationJobObject limits failed")
    kernel32.CloseHandle(job)

    cpu_ms = (accounting.TotalUserTime.QuadPart + accounting.TotalKernelTime.QuadPart) / 10000.0
    return {
        "wall_ms": elapsed_ms,
        "cpu_ms": cpu_ms,
        "peak_mb": limits.PeakProcessMemoryUsed / (1024.0 * 1024.0),
    }


def run_once_other(exe, script):
    start = time.perf_counter()
    proc = subprocess.run(
        [str(exe), "run", str(script)],
        cwd=str(ROOT),
        stdout=subprocess.DEVNULL,
        stderr=subprocess.PIPE,
        timeout=120,
    )
    elapsed_ms = (time.perf_counter() - start) * 1000.0
    if proc.returncode != 0:
        raise RuntimeError(f"{script.name} failed with code {proc.returncode}")
    return {"wall_ms": elapsed_ms, "cpu_ms": float("nan"), "peak_mb": float("nan")}


def run_benchmark(kernel32, exe, script):
    if kernel32 is not None:
        return run_once_windows(kernel32, exe, script)
    return run_once_other(exe, script)


def summarize(samples):
    return {
        "wall_ms": statistics.median(s["wall_ms"] for s in samples),
        "cpu_ms": statistics.median(s["cpu_ms"] for s in samples),
        "peak_mb": statistics.median(s["peak_mb"] for s in samples),
        "samples": samples,
    }


def format_row(label, stats):
    return f"  {label:<10} wall {stats['wall_ms']:8.1f} ms   cpu {stats['cpu_ms']:8.1f} ms   peak {stats['peak_mb']:6.2f} MB"


def percent_change(before, after):
    if before == 0 or before != before:
        return float("nan")
    return (before - after) / before * 100.0


def main():
    parser = argparse.ArgumentParser(description="Run repeatable Vyx VM and GC benchmarks")
    parser.add_argument("--current", default=str(ROOT / "build" / "release" / "vyx.exe"))
    parser.add_argument("--baseline", default=None, help="optional baseline vyx executable to compare")
    parser.add_argument("--benchmarks", default=",".join(DEFAULT_BENCHMARKS))
    parser.add_argument("--repeats", type=int, default=5)
    parser.add_argument("--warmup", type=int, default=1)
    parser.add_argument("--json", default=None, help="write all results as JSON")
    args = parser.parse_args()

    current = Path(args.current).resolve()
    baseline = Path(args.baseline).resolve() if args.baseline else None
    if not current.exists():
        parser.error(f"current executable not found: {current}")
    if baseline is not None and not baseline.exists():
        parser.error(f"baseline executable not found: {baseline}")

    kernel32 = win_kernel32()
    if kernel32 is None:
        print("warning: Windows job object metrics unavailable; CPU and memory are reported as NaN")
    names = [name.strip() for name in args.benchmarks.split(",") if name.strip()]
    results = {}
    for name in names:
        script = ROOT / "benchmarks" / f"{name}.vyx"
        if not script.exists():
            parser.error(f"benchmark not found: {script}")
        for label, exe in [("current", current), ("baseline", baseline)]:
            if exe is None:
                continue
            for _ in range(args.warmup):
                run_benchmark(kernel32, exe, script)
        samples = {"current": []}
        if baseline is not None:
            samples["baseline"] = []
        for repeat in range(args.repeats):
            order = [("current", current)]
            if baseline is not None:
                order.append(("baseline", baseline))
            if repeat % 2 == 1:
                order.reverse()
            for label, exe in order:
                samples[label].append(run_benchmark(kernel32, exe, script))
        results[name] = {label: summarize(values) for label, values in samples.items()}

        print(f"benchmark: {name}")
        if baseline is not None:
            print(format_row("baseline", results[name]["baseline"]))
        print(format_row("current", results[name]["current"]))
        if baseline is not None:
            before = results[name]["baseline"]
            after = results[name]["current"]
            print(
                f"  {'change':<10} wall {percent_change(before['wall_ms'], after['wall_ms']):7.1f}%   "
                f"cpu {percent_change(before['cpu_ms'], after['cpu_ms']):7.1f}%   "
                f"peak {percent_change(before['peak_mb'], after['peak_mb']):7.1f}%"
            )
        print()

    if args.json:
        Path(args.json).write_text(json.dumps(results, indent=2), encoding="utf-8")


if __name__ == "__main__":
    main()
