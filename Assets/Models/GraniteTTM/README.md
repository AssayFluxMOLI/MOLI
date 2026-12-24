# Granite TTM-R2 — ONNX Runtime Asset

MOLI uses IBM Granite Time-Series TinyTimeMixer (TTM-R2) as an **advisory resource-telemetry forecaster**. It predicts future telemetry; it does not schedule workers or allocate memory.

## Source checkpoint

The original IBM checkpoint is stored at:

`Assets/Models/GraniteTTM/model.safetensors`

It is a Safetensors checkpoint, not an ONNX graph. Do not rename the extension. The exporter verifies its SHA-256 against the pinned IBM checkpoint revision before loading it.

- Official model card: https://huggingface.co/ibm-granite/granite-timeseries-ttm-r2
- Official source repository: https://github.com/ibm-granite/granite-tsfm
- Pinned model revision: `5b53f7d55d58e6af41957533437d6a1c86c59b61`

## Reproducible ONNX export

The development-time exporter is `tools/models/export_granite_ttm.py`. Its dependencies are pinned in `tools/models/requirements-granite-onnx.txt`.

Run the GitHub Actions workflow:

1. Open **Actions → Granite TTM-R2 ONNX Export**.
2. Select **Run workflow** on `main`.
3. Wait for the export, ONNX checker, ONNX Runtime CPU inference and PyTorch-parity checks to pass.
4. Download the `granite-ttm-r2-onnx` artifact from the successful run.
5. Place `model.onnx`, `model.onnx.manifest.json` and `SHA256SUMS` in this directory.

The exporter downloads only the pinned upstream `config.json`; it uses the checkpoint already committed in this repository. It rejects a checkpoint whose SHA-256 differs from the expected IBM artifact.

## Model interface and limitations

The exporter reads the context length, forecast horizon and channel count from the checkpoint configuration and records them in the manifest. The exported graph has a dynamic batch dimension and fixed context/channel dimensions. Do not assume that arbitrary telemetry features, units or sampling intervals are interchangeable. Establish a stable feature order, units, cadence and missing-value policy before feeding telemetry. The present checkpoint must be evaluated on representative MOLI device telemetry before operational use; retraining or fine-tuning may be needed for a genuinely multivariate resource model.

## Required validation and activation

The export is accepted only after:

- ONNX graph structural validation.
- ONNX Runtime CPU loading and inference.
- Batch-size 1 and 2 inference.
- Numerical parity against the source PyTorch model.
- SHA-256 manifest generation.

Before production activation, also validate latency, peak memory and forecast error on Android and desktop/Linux using representative telemetry and golden vectors. The exporter does not establish operational forecasting accuracy.

Predictions are advisory only. The deterministic C++ controller remains authoritative for memory budgets, admission, worker permissions, queue state, cancellation and recovery. Fall back to deterministic scheduling whenever model loading, inference or validation fails.

The export dependencies are development-time only; MOLI's production inference remains C++ with ONNX Runtime.
