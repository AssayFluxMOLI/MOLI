# Granite TTM-R2 inference contract

## Feature order

The only supported MOLI memory feature order is:

1. `total_bytes`
2. `available_bytes`
3. `process_bytes`

These are the exact members of `moli::memory::MemorySnapshot`. The model manifest must repeat these names in the same order. A reordered or differently named feature list is rejected.

## Request shape

Create a UTF-8 JSON file with exactly the number of context rows declared by the exported manifest. Each row contains three finite numeric values, oldest first:

```json
{
  "features": ["total_bytes", "available_bytes", "process_bytes"],
  "past_values": [
    [17179869184, 12884901888, 536870912]
  ]
}
```

The example shows one row only; the actual file must contain the full context length. The exporter obtains that length and the forecast horizon from the pinned checkpoint configuration. If GitHub-hosted Actions is unavailable, create the export locally with `bash tools/models/export_granite_ttm.sh` on Linux; it installs the pinned CPU export dependencies and runs the contract tests before exporting. Do not assume either dimension from this abbreviated example; inspect `model.onnx.manifest.json`.

## Live telemetry sampling

For a Linux deployment, `tools/models/sample_memory_telemetry.py` can maintain the rolling input window from a MOLI process PID. It reads host memory and the process RSS, applies cgroup v1/v2 memory limits, and atomically refreshes the output file after the first complete context window:

```sh
python3 tools/models/sample_memory_telemetry.py \
  --pid "$(systemctl show -p MainPID --value moli-worker.service)" \
  --manifest Assets/Models/GraniteTTM/model.onnx.manifest.json \
  --output /var/lib/moli/telemetry/window.json \
  --interval 1
```

Replace the example service name and paths. The sampler must be able to read the target process's proc entries and write to the configured telemetry input directory. Keep the sampling cadence fixed.

## Run

Install the lightweight runtime dependencies from `tools/models/requirements-granite-runtime.txt` in the Python environment used for inference, then run:

```sh
python tools/models/granite_infer.py --input telemetry-window.json --output forecast.json --advisory-failure
```

The default model and manifest paths are under `Assets/Models/GraniteTTM`; override them with `--model` and `--manifest` when the exported artifact is stored elsewhere. A successful result has `available: true` and a forecast matrix. With `--advisory-failure`, model, manifest, telemetry or runtime failures produce a valid artifact with `available: false`, `forecast: null`, and `reason: forecast_unavailable`; this allows a larger job to continue without relying on the prediction. Failure to launch the Python process or publish the output artifact remains a worker error.

## Operational rules

- Sample at a fixed cadence and document how missing/invalid samples are handled.
- Keep timestamps/order outside the tensor contract so the request cannot silently reorder history.
- Validate forecast quality, latency and peak resident memory on the actual deployment host before enabling advisory notifications.
- Do not use forecasts to increase memory limits, approve work, change worker permissions or bypass live admission checks.
- If the model or inference process fails, treat the forecast as unavailable and continue deterministic operation.
