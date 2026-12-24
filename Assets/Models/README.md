# MOLI Model Assets

This directory contains deployable machine-learning artifacts. MOLI performs production inference through its existing C++ ONNX Runtime integration.

## Selected model

- `GraniteTTM/model.safetensors` — pinned IBM Granite Time-Series TTM-R2 source checkpoint.
- `GraniteTTM/model.onnx` — generated export; add only after the repository's ONNX export workflow passes validation.
- `GraniteTTM/model.onnx.manifest.json` — source revision, checksums, tensor interface and validation evidence.

## Export

Use **Actions → Granite TTM-R2 ONNX Export → Run workflow** on `main`. The successful run publishes a `granite-ttm-r2-onnx` artifact containing the ONNX graph, manifest and checksum file. See `GraniteTTM/README.md` for installation and placement instructions.

## Compatibility and safety

1. Runtime artifacts must be genuine ONNX files; Safetensors, PyTorch, GGUF, pickle and joblib files are not ONNX Runtime substitutes.
2. Treat the exported tensor interface and feature contract in the manifest as authoritative. Do not assume arbitrary channel counts, units or sampling intervals.
3. Preserve upstream provenance, license notices and SHA-256 checksums.
4. Validate loading and inference on Android and desktop/Linux with golden test vectors and representative telemetry.
5. Keep deterministic C++ resource limits, memory admission, permission checks, cancellation and recovery authoritative. Model predictions must never grant permissions or override hard limits.
6. Do not enable the model until representative MOLI telemetry tests establish acceptable error, latency and memory overhead.

Training/export tools are development-time dependencies, not runtime dependencies.
