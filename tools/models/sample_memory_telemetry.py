#!/usr/bin/env python3
"""Maintain a fixed-cadence Granite memory window from a MOLI process on Linux."""
from __future__ import annotations

import argparse
from collections import deque
import json
import os
from pathlib import Path
import signal
import tempfile
import time

from granite_contract import MOLI_MEMORY_FEATURES
_STOP = False


def _read_kib_value(path: Path, key: str) -> int:
    for line in path.read_text(encoding="ascii").splitlines():
        parts = line.split()
        if parts and parts[0].rstrip(":") == key:
            if len(parts) < 2:
                break
            return int(parts[1]) * 1024
    raise ValueError(f"missing {key} in {path}")


def _read_scalar(path: Path) -> int | None:
    try:
        value = path.read_text(encoding="ascii").strip()
    except OSError:
        return None
    if not value or value == "max":
        return None
    try:
        parsed = int(value)
    except ValueError:
        return None
    return parsed if parsed >= 0 else None


def _within(path: Path, root: Path) -> bool:
    try:
        path.relative_to(root)
        return True
    except ValueError:
        return False


def _apply_cgroup(pid: int, total: int, available: int,
                  proc_root: Path, cgroup_root: Path) -> tuple[int, int]:
    group_file = proc_root / str(pid) / "cgroup"
    try:
        lines = group_file.read_text(encoding="ascii").splitlines()
    except OSError:
        return total, available
    v2_path = None
    v1_path = None
    for line in lines:
        parts = line.split(":", 2)
        if len(parts) != 3 or not parts[2].startswith("/"):
            continue
        if parts[1] == "":
            v2_path = parts[2]
        elif "memory" in parts[1].split(","):
            v1_path = parts[2]
    selected = v2_path if v2_path is not None else v1_path
    if selected is None:
        return total, available
    mount = cgroup_root if v2_path is not None else cgroup_root / "memory"
    root = mount.resolve()
    directory = (mount / selected.lstrip("/")).resolve()
    if not _within(directory, root):
        raise ValueError("process cgroup path escapes the expected cgroup mount")
    limit_name, usage_name = (
        ("memory.max", "memory.current") if v2_path is not None
        else ("memory.limit_in_bytes", "memory.usage_in_bytes")
    )
    while True:
        limit = _read_scalar(directory / limit_name)
        usage = _read_scalar(directory / usage_name)
        if limit is not None and usage is not None:
            # Ignore the effectively-unlimited v1 sentinel.
            if v2_path is not None or limit < (1 << 60):
                total = min(total, limit)
                available = min(available, max(0, limit - usage))
        if directory == root:
            break
        parent = directory.parent
        if parent == directory or not _within(parent, root):
            break
        directory = parent
    return total, available


def read_memory_sample(pid: int, proc_root: Path = Path("/proc"),
                       cgroup_root: Path = Path("/sys/fs/cgroup")) -> list[int]:
    process = proc_root / str(pid)
    total = _read_kib_value(proc_root / "meminfo", "MemTotal")
    try:
        available = _read_kib_value(proc_root / "meminfo", "MemAvailable")
    except ValueError:
        free = _read_kib_value(proc_root / "meminfo", "MemFree")
        buffers = _read_kib_value(proc_root / "meminfo", "Buffers")
        cached = _read_kib_value(proc_root / "meminfo", "Cached")
        available = free + buffers + cached
    rss = _read_kib_value(process / "status", "VmRSS")
    total, available = _apply_cgroup(pid, total, min(available, total), proc_root, cgroup_root)
    return [total, min(available, total), rss]


def atomic_write_window(path: Path, features: list[str], rows: list[list[int]],
                        interval_seconds: float) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    payload = {
        "features": features,
        "past_values": rows,
        "sampling_interval_seconds": interval_seconds,
    }
    encoded = (json.dumps(payload, separators=(",", ":"), allow_nan=False) + "\n").encode("utf-8")
    descriptor, temporary = tempfile.mkstemp(prefix=".granite-window-", dir=path.parent)
    try:
        os.fchmod(descriptor, 0o600)
        with os.fdopen(descriptor, "wb", closefd=True) as stream:
            descriptor = -1
            stream.write(encoded)
            stream.flush()
            os.fsync(stream.fileno())
        os.replace(temporary, path)
    except BaseException:
        if descriptor >= 0:
            os.close(descriptor)
        try:
            os.unlink(temporary)
        except FileNotFoundError:
            pass
        raise


def _stop(_signum, _frame):
    global _STOP
    _STOP = True


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--pid", type=int, required=True, help="PID of the MOLI process to observe")
    parser.add_argument("--manifest", type=Path, default=Path("Assets/Models/GraniteTTM/model.onnx.manifest.json"))
    parser.add_argument("--output", type=Path, required=True, help="Rolling telemetry JSON path")
    parser.add_argument("--interval", type=float, default=1.0, help="Fixed sampling cadence in seconds")
    parser.add_argument("--once", action="store_true", help="Exit after the first complete window")
    args = parser.parse_args()
    if args.pid <= 0 or args.interval <= 0 or args.interval > 3600:
        parser.error("--pid and --interval must be positive; interval must be <= 3600 seconds")
    try:
        manifest = json.loads(args.manifest.read_text(encoding="utf-8"))
        input_spec = manifest["input"]
        features = input_spec["features"]
        context = input_spec["context_length"]
        if features != MOLI_MEMORY_FEATURES or input_spec["channels"] != len(MOLI_MEMORY_FEATURES):
            raise ValueError("model manifest does not use MOLI's exact MemorySnapshot feature order")
        if not isinstance(context, int) or isinstance(context, bool) or not 1 <= context <= 4096:
            raise ValueError("model manifest has an invalid context length")
        history: deque[list[int]] = deque(maxlen=context)
        signal.signal(signal.SIGINT, _stop)
        signal.signal(signal.SIGTERM, _stop)
        next_sample = time.monotonic()
        while not _STOP:
            sample = read_memory_sample(args.pid)
            history.append(sample)
            if len(history) == context:
                atomic_write_window(args.output, features, list(history), args.interval)
                if args.once:
                    return 0
            next_sample += args.interval
            delay = next_sample - time.monotonic()
            if delay > 0:
                time.sleep(delay)
        return 0
    except (OSError, KeyError, TypeError, ValueError, json.JSONDecodeError) as error:
        parser.exit(2, f"granite-sampler: {error}\n")


if __name__ == "__main__":
    raise SystemExit(main())
