# MOLI Model Assets

This directory contains deployable machine-learning artifacts. MOLI performs inference through its existing ONNX Runtime integration.

## Selected model

- `GraniteTTM/model.onnx` — IBM Granite Time-Series TTM-R2 export for multivariate resource-telemetry forecasting.

## Compatibility and safety

1. Runtime artifacts must be genuine ONNX files; Safetensors, PyTorch, GGUF, pickle and joblib files are not ONNX Runtime substitutes.
2. Document ONNX opset, tensor names/shapes/types, feature order, units, normalization, context and forecast horizon.
3. Include upstream provenance, license notices and SHA-256 checksums.
4. Validate loading and inference on Android and desktop/Linux with golden test vectors.
5. Keep deterministic C++ resource limits, memory admission, permission checks, cancellation and recovery authoritative. Model predictions must never grant permissions or override hard limits.
6. Do not enable the model until representative MOLI telemetry tests establish acceptable error, latency and memory overhead.

Training/export tools are development-time dependencies, not runtime dependencies.
