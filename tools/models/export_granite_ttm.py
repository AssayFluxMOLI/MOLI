#!/usr/bin/env python3
"""Export the pinned IBM Granite TTM-R2 checkpoint to a validated ONNX graph.

This is development-time tooling. The C++ runtime adapter is not yet integrated;
the exported model remains advisory and never controls hard resource limits.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import shutil
import sys
import tempfile
from pathlib import Path

from granite_contract import parse_feature_names

import numpy as np
import onnx
import onnxruntime as ort
import torch
from huggingface_hub import hf_hub_download
from tsfm_public.models.tinytimemixer import TinyTimeMixerForPrediction

MODEL_REPO = "ibm-granite/granite-timeseries-ttm-r2"
MODEL_REVISION = "5b53f7d55d58e6af41957533437d6a1c86c59b61"
EXPECTED_CHECKPOINT_SHA256 = "a706726a7eb01bbcb42994b7dcb3c06ea9557898dbae8d480eb04fe8ccb89710"
DEFAULT_CHECKPOINT = Path("Assets/Models/GraniteTTM/model.safetensors")
DEFAULT_OUTPUT = Path("Assets/Models/GraniteTTM/model.onnx")
MOLI_MEMORY_FEATURES = ["total_bytes", "available_bytes", "process_bytes"]
OPSET = 17


class ForecastWrapper(torch.nn.Module):
    def __init__(self, model: torch.nn.Module) -> None:
        super().__init__()
        self.model = model

    def forward(self, past_values: torch.Tensor) -> torch.Tensor:
        result = self.model(past_values=past_values, return_loss=False)
        return result.prediction_outputs


def sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--checkpoint", type=Path, default=DEFAULT_CHECKPOINT)
    parser.add_argument("--output", type=Path, default=DEFAULT_OUTPUT)
    parser.add_argument("--manifest", type=Path, default=None)
    parser.add_argument(
        "--feature-names",
        required=True,
        help="Comma-separated telemetry channels in exact input order.",
    )
    args = parser.parse_args()

    try:
        features = parse_feature_names(args.feature_names)
    except ValueError as error:
        raise SystemExit(str(error)) from error
    if features != MOLI_MEMORY_FEATURES:
        raise SystemExit(
            "MOLI Granite export requires the exact MemorySnapshot feature order: "
            + ",".join(MOLI_MEMORY_FEATURES)
        )

    checkpoint = args.checkpoint.resolve()
    output = args.output.resolve()
    manifest = (args.manifest or output.with_name(output.name + ".manifest.json")).resolve()
    if not checkpoint.is_file():
        raise SystemExit(f"Checkpoint not found: {checkpoint}")

    checkpoint_hash = sha256(checkpoint)
    if checkpoint_hash != EXPECTED_CHECKPOINT_SHA256:
        raise SystemExit(
            "Checkpoint SHA-256 does not match the pinned IBM TTM-R2 revision. "
            f"Expected {EXPECTED_CHECKPOINT_SHA256}, got {checkpoint_hash}. "
            "Refusing to export an unverified or substituted checkpoint."
        )

    output.parent.mkdir(parents=True, exist_ok=True)
    manifest.parent.mkdir(parents=True, exist_ok=True)
    torch.manual_seed(20261224)
    torch.set_num_threads(1)

    with tempfile.TemporaryDirectory(prefix="moli-ttm-export-") as temp_name:
        staging = Path(temp_name)
        config_path = hf_hub_download(
            repo_id=MODEL_REPO,
            filename="config.json",
            revision=MODEL_REVISION,
        )
        shutil.copy2(config_path, staging / "config.json")
        shutil.copy2(checkpoint, staging / "model.safetensors")

        model = TinyTimeMixerForPrediction.from_pretrained(
            str(staging),
            local_files_only=True,
            use_safetensors=True,
            num_input_channels=len(features),
        ).cpu().eval()

        context = int(model.config.context_length)
        horizon = int(model.config.prediction_length)
        channels = len(features)
        if context <= 0 or horizon <= 0 or channels <= 0:
            raise RuntimeError(
                f"Invalid model dimensions: context={context}, "
                f"horizon={horizon}, channels={channels}"
            )

        wrapper = ForecastWrapper(model).eval()
        example = torch.zeros((1, context, channels), dtype=torch.float32)
        with torch.inference_mode():
            reference = wrapper(example)
        expected_shape = (1, horizon, channels)
        if tuple(reference.shape) != expected_shape:
            raise RuntimeError(
                f"Unexpected PyTorch output shape {tuple(reference.shape)}; "
                f"expected {expected_shape}"
            )

        torch.onnx.export(
            wrapper,
            (example,),
            str(output),
            export_params=True,
            opset_version=OPSET,
            do_constant_folding=True,
            input_names=["past_values"],
            output_names=["prediction_outputs"],
            dynamic_axes={
                "past_values": {0: "batch"},
                "prediction_outputs": {0: "batch"},
            },
            dynamo=False,
        )

    graph = onnx.load(str(output), load_external_data=True)
    onnx.checker.check_model(graph, full_check=True)

    session = ort.InferenceSession(
        str(output),
        providers=["CPUExecutionProvider"],
    )
    input_meta = session.get_inputs()
    output_meta = session.get_outputs()
    if len(input_meta) != 1 or input_meta[0].name != "past_values":
        raise RuntimeError(f"Unexpected ONNX inputs: {[item.name for item in input_meta]}")
    if len(output_meta) != 1 or output_meta[0].name != "prediction_outputs":
        raise RuntimeError(f"Unexpected ONNX outputs: {[item.name for item in output_meta]}")

    max_abs_error = 0.0
    for batch in (1, 2):
        sample = torch.randn((batch, context, channels), dtype=torch.float32)
        with torch.inference_mode():
            expected = wrapper(sample).cpu().numpy()
        actual = session.run(
            ["prediction_outputs"],
            {"past_values": sample.cpu().numpy()},
        )[0]
        if actual.shape != (batch, horizon, channels):
            raise RuntimeError(f"ONNX output shape mismatch: {actual.shape}")
        np.testing.assert_allclose(actual, expected, rtol=1e-3, atol=1e-4)
        max_abs_error = max(
            max_abs_error,
            float(np.max(np.abs(actual - expected))),
        )

    metadata = {
        "model": "IBM Granite Time-Series TTM-R2",
        "source_repository": MODEL_REPO,
        "source_revision": MODEL_REVISION,
        "checkpoint_file": "model.safetensors",
        "checkpoint_sha256": checkpoint_hash,
        "onnx_file": output.name,
        "onnx_sha256": sha256(output),
        "opset": OPSET,
        "onnx_ir_version": graph.ir_version,
        "input": {
            "name": "past_values",
            "dtype": "float32",
            "shape": ["batch", context, channels],
            "context_length": context,
            "channels": channels,
            "features": features,
            "channel_mode": "shared per-channel forecasting; cross-channel mixing is not enabled in this pretrained configuration",
        },
        "output": {
            "name": "prediction_outputs",
            "dtype": "float32",
            "shape": ["batch", horizon, channels],
            "forecast_horizon": horizon,
        },
        "validation": {
            "onnx_checker": "passed",
            "onnxruntime_cpu": "passed",
            "batch_sizes": [1, 2],
            "pytorch_parity": "passed",
            "max_absolute_error": max_abs_error,
        },
        "runtime_policy": (
            "Advisory forecasts only. Deterministic C++ resource admission, "
            "hard limits, worker permissions, queueing, cancellation and "
            "recovery remain authoritative."
        ),
        "versions": {
            "python": sys.version.split()[0],
            "torch": torch.__version__,
            "onnx": onnx.__version__,
            "onnxruntime": ort.__version__,
        },
    }
    manifest.write_text(json.dumps(metadata, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(metadata, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
