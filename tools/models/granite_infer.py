#!/usr/bin/env python3
"""Verified CPU inference entry point for MOLI's Granite TTM-R2 asset."""
from __future__ import annotations
import argparse, hashlib, json, math, os, sys
from pathlib import Path
import numpy as np
from granite_contract import MOLI_MEMORY_FEATURES, parse_feature_names

MAX_REQUEST_BYTES = 16 * 1024 * 1024
PINNED_MODEL_REVISION = "5b53f7d55d58e6af41957533437d6a1c86c59b61"
PINNED_CHECKPOINT_SHA256 = "a706726a7eb01bbcb42994b7dcb3c06ea9557898dbae8d480eb04fe8ccb89710"

def sha256_file(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()

def load_contract(manifest_path: Path, model_path: Path) -> dict:
    try:
        manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    except (OSError, UnicodeError, json.JSONDecodeError) as error:
        raise ValueError(f"Unable to read model manifest: {error}") from error
    if not isinstance(manifest, dict):
        raise ValueError("Model manifest must be a JSON object")
    if manifest.get("model") != "IBM Granite Time-Series TTM-R2":
        raise ValueError("Manifest does not identify the pinned IBM Granite TTM-R2 model")
    if manifest.get("source_revision") != PINNED_MODEL_REVISION:
        raise ValueError("Manifest source revision does not match the pinned IBM checkpoint")
    if manifest.get("checkpoint_sha256") != PINNED_CHECKPOINT_SHA256:
        raise ValueError("Manifest checkpoint SHA-256 does not match the pinned IBM artifact")
    input_spec, output_spec = manifest.get("input"), manifest.get("output")
    validation = manifest.get("validation")
    if not isinstance(input_spec, dict) or not isinstance(output_spec, dict):
        raise ValueError("Model manifest is missing input/output contracts")
    if not isinstance(validation, dict) or any(validation.get(key) != "passed" for key in ("onnx_checker", "onnxruntime_cpu", "pytorch_parity")):
        raise ValueError("Model manifest does not record all required export validations")
    features = input_spec.get("features")
    if not isinstance(features, list) or not features or not all(isinstance(x, str) for x in features):
        raise ValueError("Manifest features must be a non-empty string array")
    parsed = parse_feature_names(",".join(features))
    if parsed != MOLI_MEMORY_FEATURES:
        raise ValueError(f"Manifest features must exactly match MOLI MemorySnapshot order: {MOLI_MEMORY_FEATURES}")
    context, channels, horizon = input_spec.get("context_length"), input_spec.get("channels"), output_spec.get("forecast_horizon")
    if not all(isinstance(x, int) and not isinstance(x, bool) and 0 < x <= 4096 for x in (context, channels, horizon)):
        raise ValueError("Manifest dimensions are invalid")
    if channels != len(parsed):
        raise ValueError("Manifest channel count does not match feature names")
    if input_spec.get("name") != "past_values" or output_spec.get("name") != "prediction_outputs":
        raise ValueError("Manifest tensor names are incompatible")
    expected_hash = manifest.get("onnx_sha256")
    if not isinstance(expected_hash, str) or len(expected_hash) != 64:
        raise ValueError("Manifest is missing a valid ONNX SHA-256")
    if not model_path.is_file() or sha256_file(model_path) != expected_hash:
        raise ValueError("ONNX model is missing or its SHA-256 does not match the manifest")
    return {"features": parsed, "context": context, "channels": channels, "horizon": horizon}

def parse_request(raw: bytes, contract: dict) -> np.ndarray:
    if len(raw) > MAX_REQUEST_BYTES:
        raise ValueError(f"Telemetry request exceeds {MAX_REQUEST_BYTES} bytes")
    try:
        request = json.loads(raw)
    except (UnicodeError, json.JSONDecodeError) as error:
        raise ValueError(f"Telemetry request is not valid JSON: {error}") from error
    if not isinstance(request, dict) or request.get("features") != contract["features"]:
        raise ValueError("Telemetry feature order must exactly match the ONNX manifest")
    rows = request.get("past_values")
    if not isinstance(rows, list) or len(rows) != contract["context"]:
        raise ValueError(f"past_values must contain exactly {contract['context']} time steps")
    if any(not isinstance(row, list) or len(row) != contract["channels"] for row in rows):
        raise ValueError("Every telemetry time step must contain exactly one value per feature")
    float32_limit = float(np.finfo(np.float32).max)
    for row in rows:
        for value in row:
            if isinstance(value, bool) or not isinstance(value, (int, float)):
                raise ValueError("Telemetry values must be finite JSON numbers")
            try:
                numeric = float(value)
            except (OverflowError, ValueError):
                raise ValueError("Telemetry values exceed the finite float32 range") from None
            if not math.isfinite(numeric) or abs(numeric) > float32_limit:
                raise ValueError("Telemetry values exceed the finite float32 range")
    values = np.asarray(rows, dtype=np.float32)
    return values[np.newaxis, :, :]

def advisory_unavailable_response() -> dict:
    return {
        "available": False,
        "features": MOLI_MEMORY_FEATURES,
        "forecast": None,
        "reason": "forecast_unavailable",
    }


def write_output(path: Path, response: dict) -> None:
    """Create a private result file without following or replacing a path."""
    payload = (json.dumps(response, allow_nan=False) + "\n").encode("utf-8")
    flags = os.O_WRONLY | os.O_CREAT | os.O_EXCL
    if hasattr(os, "O_NOFOLLOW"):
        flags |= os.O_NOFOLLOW
    descriptor = os.open(path, flags, 0o600)
    try:
        with os.fdopen(descriptor, "wb", closefd=True) as stream:
            descriptor = -1
            stream.write(payload)
            stream.flush()
            os.fsync(stream.fileno())
    except BaseException:
        try:
            path.unlink()
        except OSError:
            pass
        raise
    finally:
        if descriptor >= 0:
            os.close(descriptor)


def run_inference(model_path: Path, values: np.ndarray, contract: dict) -> list:
    try:
        import onnxruntime as ort
    except ImportError as error:
        raise RuntimeError("onnxruntime is required for Granite CPU inference") from error
    options = ort.SessionOptions()
    options.intra_op_num_threads = 1
    options.inter_op_num_threads = 1
    session = ort.InferenceSession(str(model_path), sess_options=options, providers=["CPUExecutionProvider"])
    inputs, outputs = session.get_inputs(), session.get_outputs()
    if len(inputs) != 1 or inputs[0].name != "past_values" or len(outputs) != 1 or outputs[0].name != "prediction_outputs":
        raise RuntimeError("ONNX graph tensor interface does not match the manifest contract")
    result = session.run(["prediction_outputs"], {"past_values": values})[0]
    expected = (1, contract["horizon"], contract["channels"])
    if tuple(result.shape) != expected or not np.isfinite(result).all():
        raise RuntimeError(f"ONNX returned invalid forecast; expected {expected}, got {tuple(result.shape)}")
    return result[0].astype(np.float64).tolist()

def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--manifest", type=Path, default=Path("Assets/Models/GraniteTTM/model.onnx.manifest.json"))
    parser.add_argument("--model", type=Path, default=Path("Assets/Models/GraniteTTM/model.onnx"))
    parser.add_argument("--input", type=Path, required=True, help="JSON telemetry window")
    parser.add_argument("--output", type=Path, help="Optional result JSON file; created without overwriting")
    parser.add_argument("--advisory-failure", action="store_true",
                        help="Publish an unavailable marker and exit successfully if inference fails")
    args = parser.parse_args()
    try:
        contract = load_contract(args.manifest, args.model)
        with args.input.open("rb") as stream:
            raw = stream.read(MAX_REQUEST_BYTES + 1)
        values = parse_request(raw, contract)
        forecast = run_inference(args.model, values, contract)
        response = {"available": True, "features": contract["features"], "forecast": forecast}
        if args.output:
            write_output(args.output, response)
        else:
            print(json.dumps(response, allow_nan=False))
        return 0
    except Exception as error:
        print(f"granite-infer: {error}", file=sys.stderr)
        if args.output and args.advisory_failure:
            try:
                write_output(args.output, advisory_unavailable_response())
                return 0
            except OSError as output_error:
                print(f"granite-infer: unable to publish unavailable marker: {output_error}", file=sys.stderr)
        return 2

if __name__ == "__main__":
    raise SystemExit(main())
