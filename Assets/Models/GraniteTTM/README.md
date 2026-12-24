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

Run **Actions → Granite TTM-R2 ONNX Export** on `main`. The workflow now defaults to this exact telemetry feature order:

```text
memory_total_bytes,memory_available_bytes,process_memory_bytes
```

These correspond to total, available, and process memory in `moli::memory::MemorySnapshot`. The sample cadence and missing-value policy must remain stable. The model predicts each channel independently; it does not learn cross-channel relationships.

After the export, download the `granite-ttm-r2-onnx` artifact and place `model.onnx`, `model.onnx.manifest.json` and `SHA256SUMS` in this directory. The exporter downloads only the pinned upstream `config.json`; it uses the checkpoint already committed in this repository and rejects a checkpoint whose SHA-256 differs from the expected IBM artifact.

## Inference

The validated CPU inference entry point is `tools/models/granite_infer.py`. It checks the export validation markers, manifest dimensions, exact feature order, finite telemetry values, and ONNX SHA-256 before loading ONNX Runtime. It accepts exactly 512 chronological samples per feature and returns the 96-step forecast as JSON. See `INFERENCE.md` for the input contract and command.

The workflow's export checks include ONNX graph validation, ONNX Runtime CPU loading/inference, batch-size 1 and 2, PyTorch numerical parity, and manifest/checksum generation. The inference adapter itself has unit tests for manifest tampering, feature mismatch, malformed windows, and invalid numeric input.

## Safety and activation boundary

Predictions are advisory only. The deterministic C++ controller remains authoritative for memory budgets, admission, worker permissions, queue state, cancellation and recovery. Never use a forecast to increase hard limits or bypass a live memory check. Fall back to deterministic scheduling whenever model loading, inference or validation fails.

The ONNX artifact is not committed and must be produced by the export workflow. The Python inference adapter is a validated integration boundary, **not yet called by the C++ engine's scheduler**. Operational activation still requires exporting the artifact, collecting a stable 512-sample telemetry window, evaluating forecast error/latency/peak memory on target devices, and wiring the advisory result into monitoring without changing deterministic admission.
