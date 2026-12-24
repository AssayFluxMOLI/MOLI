# Granite TTM-R2 — ONNX Runtime Asset

MOLI uses IBM Granite Time-Series TinyTimeMixer (TTM-R2) as an **advisory multivariate resource-telemetry forecaster**. It predicts future telemetry; it does not schedule workers or allocate memory.

## Runtime artifact

Place the validated ONNX export at:

`Assets/Models/GraniteTTM/model.onnx`

The upstream IBM checkpoint is published as Safetensors, not ONNX. Do not rename `.safetensors` to `.onnx`: it must be exported to a real ONNX graph first. A third-party Hugging Face file named `granite-timeseries-ttm-r2.onnx` was found at only 655 bytes and is not accepted as a usable model artifact.

- Official IBM model card and checkpoint: https://huggingface.co/ibm-granite/granite-timeseries-ttm-r2
- Official IBM source repository and export tooling: https://github.com/ibm-granite/granite-tsfm
- ONNX export reference project: https://github.com/sktime/tsfm-onnx

## Required artifact metadata

Before committing `model.onnx`, record:
- Exact IBM model revision/branch and source checkpoint SHA-256.
- Exporter and dependency versions, ONNX IR version and opset.
- Input/output tensor names, dtypes and shapes.
- Context length, forecast horizon, sampling interval, feature order, units and normalization.
- ONNX SHA-256 checksum and license notices.

Choose a TTM-R2 configuration appropriate for MOLI's telemetry cadence. Daily-only exports are not suitable for short-interval device memory/CPU telemetry without redesign and validation.

## Safety and activation

- Run ONNX checker and inspect graph inputs/outputs before integration.
- Compare ONNX output against the source model using golden vectors.
- Validate accuracy, latency and peak memory on Android and desktop/Linux.
- Predictions are advisory only. The deterministic C++ controller remains authoritative for memory budgets, admission, worker permissions, queue state, cancellation and recovery.
- Fall back to deterministic scheduling whenever model loading, inference or validation fails.

Do not activate this model until the actual ONNX artifact and all validation evidence are present.
