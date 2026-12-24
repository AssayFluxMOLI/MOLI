#!/usr/bin/env python3
"""Export the uploaded IBM Granite TTM-R2 Safetensors checkpoint to ONNX.

Development-time tool only. MOLI production inference remains C++/ONNX Runtime.
The source checkpoint is never modified.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import tempfile
from pathlib import Path

import numpy as np
import onnx
import onnxruntime as ort
import torch
from safetensors.torch import load_file
from tsfm_public import TinyTimeMixerForPrediction

MODEL_ID = "ibm-granite/granite-timeseries-ttm-r2"
CHECKPOINT_REVISION = "5b53f7d55d58e6af41957533437d6a1c86c59b61"


def sha256_file(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


class ForecastOnly(torch.nn.Module):
    def __init__(self, model: TinyTimeMixerForPrediction) -> None:
        super().__init__()
        self.model = model

    def forward(self, past_values: torch.Tensor) -> torch.Tensor:
        result = self.model(
            past_values=past_values,
            output_hidden_states=False,
            return_loss=False,
            return_dict=True,
        )
        return result.prediction_outputs


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--checkpoint", type=Path,
                        default=Path("Assets/Models/GraniteTTM/model.safetensors"))
    parser.add_argument("--output", type=Path,
                        default=Path("Assets/Models/GraniteTTM/model.onnx"))
    parser.add_argument("--model-id", default=MODEL_ID)
    parser.add_argument("--revision", default=CHECKPOINT_REVISION)
    parser.add_argument("--feature-names", required=True,
                        help="Comma-separated telemetry channels in exact inference order.")
    parser.add_argument("--expected-checkpoint-sha256",
                        help="Optional SHA-256 pin for the uploaded Safetensors file.")
    parser.add_argument("--opset", type=int, default=17)
    parser.add_argument("--atol", type=float, default=1e-4)
    parser.add_argument("--rtol", type=float, default=1e-3)
    return parser.parse_args()


def main() -> None:
    args = parse_args()
    checkpoint = args.checkpoint.resolve()
    output = args.output.resolve()
    features = [v.strip() for v in args.feature_names.split(",") if v.strip()]
    if not checkpoint.is_file():
        raise SystemExit(f"Checkpoint not found: {checkpoint}")
    if not features or len(set(features)) != len(features):
        raise SystemExit("--feature-names must contain unique, non-empty channel names.")

    checkpoint_sha = sha256_file(checkpoint)
    if args.expected_checkpoint_sha256 and checkpoint_sha.lower() != args.expected_checkpoint_sha256.lower():
        raise SystemExit("Checkpoint SHA-256 mismatch; refusing to export.")

    # Use the pinned upstream revision for architecture/configuration, but use
    # the actual Safetensors file uploaded to this repository for model weights.
    state_dict = load_file(str(checkpoint), device="cpu")
    model, info = TinyTimeMixerForPrediction.from_pretrained(
        args.model_id,
        revision=args.revision,
        state_dict=state_dict,
        num_input_channels=len(features),
        output_loading_info=True,
    )
    problems = {
        key: info.get(key, [])
        for key in ("missing_keys", "unexpected_keys", "mismatched_keys", "error_msgs")
        if info.get(key)
    }
    if problems:
        raise SystemExit(f"Checkpoint/config mismatch; refusing export: {problems}")

    config = model.config
    if getattr(config, "freq_prefix_tuning", False):
        raise SystemExit(
            "This checkpoint uses frequency-prefix tuning. Export is stopped rather than "
            "silently omitting the frequency token. Add a named frequency-token input and "
            "bind it to MOLI's measured telemetry cadence before exporting."
        )

    context = int(config.context_length)
    horizon = int(config.prediction_length)
    if context <= 0 or horizon <= 0:
        raise SystemExit("Invalid context_length or prediction_length in upstream config.")

    model.eval().cpu()
    wrapper = ForecastOnly(model).eval()
    example = torch.zeros((1, context, len(features)), dtype=torch.float32)

    output.parent.mkdir(parents=True, exist_ok=True)
    fd, temp_name = tempfile.mkstemp(prefix="moli-ttm-", suffix=".onnx", dir=str(output.parent))
    os.close(fd)
    temp_path = Path(temp_name)
    try:
        with torch.inference_mode():
            reference = wrapper(example).cpu().numpy()

        torch.onnx.export(
            wrapper, (example,), str(temp_path),
            export_params=True,
            opset_version=args.opset,
            do_constant_folding=True,
            input_names=["past_values"],
            output_names=["forecast"],
            dynamic_axes={
                "past_values": {0: "batch_size"},
                "forecast": {0: "batch_size"},
            },
            dynamo=False,
        )

        graph = onnx.load(str(temp_path))
        onnx.checker.check_model(graph, full_check=True)
        if len(graph.graph.input) != 1 or len(graph.graph.output) != 1:
            raise RuntimeError("Expected exactly one ONNX input and one output.")

        session = ort.InferenceSession(str(temp_path), providers=["CPUExecutionProvider"])
        if session.get_inputs()[0].name != "past_values" or session.get_outputs()[0].name != "forecast":
            raise RuntimeError("Unexpected ONNX tensor names.")
        actual = session.run(["forecast"], {"past_values": example.numpy()})[0]
        if actual.shape != reference.shape or not np.isfinite(actual).all():
            raise RuntimeError(f"Invalid ONNX Runtime output: shape={actual.shape}")
        np.testing.assert_allclose(actual, reference, rtol=args.rtol, atol=args.atol)

        # Verify the exported dynamic batch axis with a second independent sample.
        batch_two = torch.zeros((2, context, len(features)), dtype=torch.float32)
        with torch.inference_mode():
            reference_two = wrapper(batch_two).cpu().numpy()
        actual_two = session.run(["forecast"], {"past_values": batch_two.numpy()})[0]
        if actual_two.shape != reference_two.shape or not np.isfinite(actual_two).all():
            raise RuntimeError(f"Invalid batch-2 ONNX Runtime output: shape={actual_two.shape}")
        np.testing.assert_allclose(actual_two, reference_two, rtol=args.rtol, atol=args.atol)
        os.replace(temp_path, output)
    finally:
        if temp_path.exists():
            temp_path.unlink()

    onnx_sha = sha256_file(output)
    metadata = {
        "model": "IBM Granite Time-Series TTM-R2",
        "model_id": args.model_id,
        "upstream_revision": args.revision,
        "checkpoint_file": checkpoint.name,
        "checkpoint_sha256": checkpoint_sha,
        "onnx_file": output.name,
        "onnx_sha256": onnx_sha,
        "opset": args.opset,
        "input": {
            "name": "past_values", "dtype": "float32",
            "shape": ["batch_size", context, len(features)], "features": features,
        },
        "output": {
            "name": "forecast", "dtype": "float32",
            "shape": ["batch_size", horizon, len(features)],
        },
        "normalization": "Model-configured internal scaler; input values are in raw feature units.",
        "validation": {
            "onnx_checker": "passed",
            "onnxruntime_cpu_inference": "passed",
            "pytorch_parity_batch_1": "passed",
            "pytorch_parity_batch_2": "passed",
            "rtol": args.rtol,
            "atol": args.atol,
        },
        "runtime_policy": "Advisory only; deterministic C++ resource controls remain authoritative.",
    }
    metadata_path = output.with_name(output.name + ".manifest.json")
    metadata_path.write_text(json.dumps(metadata, indent=2) + "\n", encoding="utf-8")
    print(json.dumps({
        "status": "validated",
        "onnx": str(output),
        "metadata": str(metadata_path),
        "checkpoint_sha256": checkpoint_sha,
        "onnx_sha256": onnx_sha,
        "input_shape": metadata["input"]["shape"],
        "output_shape": metadata["output"]["shape"],
    }, indent=2))


if __name__ == "__main__":
    main()
