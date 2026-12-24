import unittest

from granite_contract import parse_feature_names


class GraniteFeatureContractTests(unittest.TestCase):
    def test_preserves_order_and_trims_outer_whitespace(self):
        self.assertEqual(
            parse_feature_names(" memory_used_bytes, cpu.utilization,queue-depth "),
            ["memory_used_bytes", "cpu.utilization", "queue-depth"],
        )

    def test_rejects_empty_input_and_empty_channels(self):
        for value in ("", "cpu,", ",memory", "cpu,,memory", "   "):
            with self.subTest(value=value), self.assertRaises(ValueError):
                parse_feature_names(value)

    def test_rejects_duplicate_channels(self):
        with self.assertRaisesRegex(ValueError, "unique"):
            parse_feature_names("cpu,cpu")

    def test_rejects_invalid_identifiers(self):
        for value in ("cpu utilization", "1cpu", "cpu;memory", "cpu\\n"):
            with self.subTest(value=value), self.assertRaises(ValueError):
                parse_feature_names(value)

    def test_rejects_more_than_64_channels(self):
        with self.assertRaisesRegex(ValueError, "at most 64"):
            parse_feature_names(",".join(f"channel_{i}" for i in range(65)))

    def test_requires_exact_moli_memory_feature_contract(self):
        from granite_contract import parse_moli_memory_features
        self.assertEqual(
            parse_moli_memory_features("total_bytes,available_bytes,process_bytes"),
            ["total_bytes", "available_bytes", "process_bytes"],
        )
        with self.assertRaisesRegex(ValueError, "MemorySnapshot feature order"):
            parse_moli_memory_features("cpu_percent,memory_percent,queue_depth")

    def test_rejects_oversized_input(self):
        with self.assertRaisesRegex(ValueError, "4096"):
            parse_feature_names("a" * 4097)


if __name__ == "__main__":
    unittest.main()
