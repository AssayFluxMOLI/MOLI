# Resource Intelligence Models

MOLI uses compact predictive models to assist its deterministic C++ resource controller and worker scheduler.

## Model roles

| Model | Artifact directory | Intended responsibility |
|---|---|---|
| Granite TTM | `GraniteTTM/` | Multivariate resource-usage forecasting |
| LightGBM | `LightGBM/` | Job resource estimation, worker selection and queue ranking |

## Runtime boundary

Both deployable models must be exported as ONNX and loaded through the existing ONNX Runtime integration. A source checkpoint is not a substitute for its ONNX export.

The models provide predictions or rankings only. The C++ controller remains authoritative for:
- RAM and VRAM safety margins and hard admission limits.
- Worker permissions, executable allowlists and output-root restrictions.
- Queue state, concurrency limits, cancellation and recovery.
- Rejecting malformed, stale, out-of-range or low-confidence predictions.

## Telemetry and feature contract

Use timestamped, locally collected MOLI job telemetry. Keep feature order, units, missing-value handling, scaling and sampling interval versioned with each model. Avoid training on private user media or project contents; collect resource metrics and job metadata only, with appropriate user consent.

## Validation before activation

- Check ONNX model metadata, input/output names, tensor types and dimensions.
- Run golden test vectors and compare ONNX outputs with the source model.
- Measure forecast/estimation error, inference latency and peak resident memory.
- Test Android and desktop/Linux CPU execution.
- Keep deterministic scheduling as the fallback whenever model loading, inference or validation fails.

See the model-specific README files for upload names and provenance requirements.
