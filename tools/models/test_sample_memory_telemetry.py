import json
from pathlib import Path
import tempfile
import unittest

from sample_memory_telemetry import atomic_write_window, read_memory_sample
from granite_infer import parse_request


class GraniteTelemetrySamplerTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.root = Path(self.temp.name)
        self.proc = self.root / "proc"
        self.cgroup = self.root / "sys" / "fs" / "cgroup"
        (self.proc / "42").mkdir(parents=True)
        (self.cgroup / "slice" / "moli.service").mkdir(parents=True)
        (self.proc / "meminfo").write_text(
            "MemTotal: 16384 kB\nMemAvailable: 8192 kB\nMemFree: 4096 kB\n"
            "Buffers: 1024 kB\nCached: 2048 kB\n", encoding="ascii")
        (self.proc / "42" / "status").write_text("Name:\tmoli\nVmRSS:\t1024 kB\n", encoding="ascii")
        (self.proc / "42" / "cgroup").write_text("0::/slice/moli.service\n", encoding="ascii")
        (self.cgroup / "memory.max").write_text("max", encoding="ascii")
        (self.cgroup / "memory.current").write_text("0", encoding="ascii")
        (self.cgroup / "slice" / "memory.max").write_text("12582912", encoding="ascii")
        (self.cgroup / "slice" / "memory.current").write_text("4194304", encoding="ascii")
        (self.cgroup / "slice" / "moli.service" / "memory.max").write_text("8388608", encoding="ascii")
        (self.cgroup / "slice" / "moli.service" / "memory.current").write_text("2097152", encoding="ascii")

    def tearDown(self):
        self.temp.cleanup()

    def test_reads_process_and_tightest_cgroup_ancestor_limits(self):
        self.assertEqual(
            read_memory_sample(42, self.proc, self.cgroup),
            [8388608, 6291456, 1048576],
        )

    def test_reads_cgroup_v1_memory_controller(self):
        memory_mount = self.cgroup / "memory"
        (memory_mount / "slice" / "moli.service").mkdir(parents=True)
        (self.proc / "42" / "cgroup").write_text("5:cpu,memory:/slice/moli.service\\n", encoding="ascii")
        (memory_mount / "memory.limit_in_bytes").write_text(str(10 * 1024 * 1024), encoding="ascii")
        (memory_mount / "memory.usage_in_bytes").write_text(str(4 * 1024 * 1024), encoding="ascii")
        (memory_mount / "slice" / "memory.limit_in_bytes").write_text(str(12 * 1024 * 1024), encoding="ascii")
        (memory_mount / "slice" / "memory.usage_in_bytes").write_text(str(5 * 1024 * 1024), encoding="ascii")
        (memory_mount / "slice" / "moli.service" / "memory.limit_in_bytes").write_text(str(10 * 1024 * 1024), encoding="ascii")
        (memory_mount / "slice" / "moli.service" / "memory.usage_in_bytes").write_text(str(4 * 1024 * 1024), encoding="ascii")
        self.assertEqual(
            read_memory_sample(42, self.proc, self.cgroup),
            [10 * 1024 * 1024, 6 * 1024 * 1024, 1024 * 1024],
        )

    def test_rejects_cgroup_path_escape(self):
        (self.proc / "42" / "cgroup").write_text("0::/../../outside\n", encoding="ascii")
        with self.assertRaisesRegex(ValueError, "escapes"):
            read_memory_sample(42, self.proc, self.cgroup)

    def test_writes_private_complete_window_atomically(self):
        output = self.root / "telemetry" / "window.json"
        rows = [[100, 80, 10], [110, 70, 12]]
        atomic_write_window(output, ["total_bytes", "available_bytes", "process_bytes"], rows, 1.0)
        self.assertEqual(output.stat().st_mode & 0o777, 0o600)
        data = json.loads(output.read_text(encoding="utf-8"))
        self.assertEqual(data["past_values"], rows)
        self.assertEqual(data["sampling_interval_seconds"], 1.0)
        contract = {"features": ["total_bytes", "available_bytes", "process_bytes"],
                    "context": 2, "channels": 3, "horizon": 1}
        self.assertEqual(parse_request(output.read_bytes(), contract).shape, (1, 2, 3))
        self.assertFalse(any(p.name.startswith(".granite-window-") for p in output.parent.iterdir()))


if __name__ == "__main__":
    unittest.main()
