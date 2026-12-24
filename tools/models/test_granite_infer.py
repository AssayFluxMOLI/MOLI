import hashlib
import json
import tempfile
import unittest
from unittest.mock import patch
from pathlib import Path

from granite_infer import advisory_unavailable_response, load_contract, parse_request, write_output


class GraniteInferenceContractTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.root = Path(self.temp.name)
        self.model = self.root / "model.onnx"
        self.model.write_bytes(b"test-model")
        self.features = ["total_bytes", "available_bytes", "process_bytes"]
        self.manifest = self.root / "manifest.json"
        self.write_manifest()

    def tearDown(self):
        self.temp.cleanup()

    def write_manifest(self, **overrides):
        data = {
            "model": "IBM Granite Time-Series TTM-R2",
            "source_revision": "5b53f7d55d58e6af41957533437d6a1c86c59b61",
            "checkpoint_sha256": "a706726a7eb01bbcb42994b7dcb3c06ea9557898dbae8d480eb04fe8ccb89710",
            "onnx_sha256": hashlib.sha256(self.model.read_bytes()).hexdigest(),
            "input": {"name": "past_values", "features": self.features, "context_length": 512, "channels": 3},
            "output": {"name": "prediction_outputs", "forecast_horizon": 96},
            "validation": {"onnx_checker": "passed", "onnxruntime_cpu": "passed", "pytorch_parity": "passed"},
        }
        data.update(overrides)
        self.manifest.write_text(json.dumps(data), encoding="utf-8")

    def test_loads_valid_contract_and_verifies_model_hash(self):
        self.assertEqual(
            load_contract(self.manifest, self.model),
            {"features": self.features, "context": 512, "channels": 3, "horizon": 96},
        )

    def test_rejects_model_hash_mismatch(self):
        self.model.write_bytes(b"changed")
        with self.assertRaisesRegex(ValueError, "SHA-256"):
            load_contract(self.manifest, self.model)

    def test_rejects_manifest_with_non_moli_channels(self):
        self.write_manifest(input={"name": "past_values", "features": ["cpu_percent", "memory_percent", "queue_depth"], "context_length": 512, "channels": 3})
        with self.assertRaisesRegex(ValueError, "MemorySnapshot order"):
            load_contract(self.manifest, self.model)

    def test_rejects_unpinned_checkpoint_provenance(self):
        self.write_manifest(source_revision="untrusted-revision")
        with self.assertRaisesRegex(ValueError, "source revision"):
            load_contract(self.manifest, self.model)

    def test_rejects_unvalidated_manifest(self):
        self.write_manifest(validation={"onnx_checker": "passed"})
        with self.assertRaisesRegex(ValueError, "validations"):
            load_contract(self.manifest, self.model)

    def test_rejects_feature_count_mismatch(self):
        self.write_manifest(input={"name": "past_values", "features": self.features, "context_length": 512, "channels": 2})
        with self.assertRaisesRegex(ValueError, "channel count"):
            load_contract(self.manifest, self.model)

    def test_request_requires_exact_feature_order_and_shape(self):
        contract = load_contract(self.manifest, self.model)
        request = {"features": self.features, "past_values": [[1, 2, 3]] * 512}
        self.assertEqual(parse_request(json.dumps(request).encode(), contract).shape, (1, 512, 3))
        request["features"] = list(reversed(self.features))
        with self.assertRaisesRegex(ValueError, "feature order"):
            parse_request(json.dumps(request).encode(), contract)

    def test_rejects_nonfinite_boolean_and_out_of_range_values(self):
        import numpy as np
        contract = load_contract(self.manifest, self.model)
        for bad in (float("nan"), True, "42", float(np.finfo(np.float32).max) * 2):
            request = {"features": self.features, "past_values": [[1, 2, 3]] * 512}
            request["past_values"][0][0] = bad
            with self.subTest(value=bad), self.assertRaises(ValueError):
                parse_request(json.dumps(request).encode(), contract)

    def test_advisory_failure_is_a_non_blocking_unavailable_result(self):
        response = advisory_unavailable_response()
        self.assertIs(response["available"], False)
        self.assertIsNone(response["forecast"])
        self.assertEqual(response["reason"], "forecast_unavailable")
        self.assertEqual(response["features"], self.features)

    def test_output_file_is_private_and_never_overwritten(self):
        destination = self.root / "forecast.json"
        write_output(destination, {"features": self.features, "forecast": [[1.0, 2.0, 3.0]]})
        self.assertEqual(destination.stat().st_mode & 0o777, 0o600)
        self.assertEqual(json.loads(destination.read_text(encoding="utf-8"))["forecast"], [[1.0, 2.0, 3.0]])
        with self.assertRaises(FileExistsError):
            write_output(destination, {"forecast": []})

    def test_failed_output_flush_removes_partial_artifact(self):
        destination = self.root / "partial.json"
        with patch("granite_infer.os.fsync", side_effect=OSError("simulated fsync failure")):
            with self.assertRaisesRegex(OSError, "simulated fsync failure"):
                write_output(destination, {"forecast": []})
        self.assertFalse(destination.exists())

    def test_rejects_wrong_context_length(self):
        contract = load_contract(self.manifest, self.model)
        with self.assertRaisesRegex(ValueError, "exactly 512"):
            parse_request(json.dumps({"features": self.features, "past_values": [[1, 2, 3]] * 511}).encode(), contract)


if __name__ == "__main__":
    unittest.main()
