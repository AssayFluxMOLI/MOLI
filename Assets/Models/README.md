# MOLI Model Assets

This directory contains versioned machine-learning artifacts used by MOLI. Runtime inference is performed through the repository's ONNX Runtime integration.

## Layout

- `ResourceIntelligence/` — models used for resource forecasting and worker scheduling.
- Keep model cards, licenses, preprocessing contracts, feature schemas and checksums beside each model.
- Store deployable inference artifacts as ONNX files (`.onnx`). Do not assume a training checkpoint such as `.safetensors`, `.txt`, `.pkl` or `.joblib` can be loaded directly by ONNX Runtime.

## Compatibility requirements

1. Export each model to ONNX with a documented opset supported by the ONNX Runtime version used by MOLI.
2. Validate model loading and inference on both Android and desktop/Linux builds.
3. Document exact input tensor names, shapes, types, feature order, normalization, output names and units.
4. Include SHA-256 checksums and upstream model/license attribution.
5. Never let model output bypass deterministic C++ resource limits, memory admission, permission checks or cancellation.
6. Do not enable a model in production until representative MOLI telemetry tests establish acceptable error and latency.

ONNX Runtime is the inference backend. Training/export tools are development-time dependencies and must not become runtime dependencies unless explicitly justified.
