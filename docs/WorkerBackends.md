# Worker backend integration

MOLI separates worker identities from installed backend programs. Command workers use allowlisted absolute executable paths, no shell, explicit input/output roots, bounded arguments, cancellation and timeouts.

## Registered roles

| Role | Implementation boundary | Backend expectation |
|---|---|---|
| ORBIT | Native C++ worker plus FFmpeg/OTIO integration | Timeline/project orchestration |
| LENS | FFprobe-backed worker | Media metadata inspection |
| WAVE | FFmpeg-backed worker | Audio mixing |
| FORGE | FFmpeg-backed worker | Video trim/render/concat |
| PIXEL | `CommandWorker` | OpenCV image/frame adapter |
| VOX | `CommandWorker` | whisper.cpp adapter |
| SCRIBE | Native C++ worker | Timestamped transcript-to-SRT writer |
| VISION | `CommandWorker` | MediaPipe/ONNX inference adapter |
| TRACK | `CommandWorker` | OpenCV tracking adapter |
| FLOW | `CommandWorker` | RIFE inference adapter |
| UPSCALE | `CommandWorker` | Real-ESRGAN adapter |
| CHROMA | `CommandWorker` | FFmpeg/OpenCV grading adapter |
| DENOISE | `CommandWorker` | FFmpeg/RNNoise/OpenCV denoise adapter |
| GRANITE | Optional `CommandWorker` | IBM Granite TTM-R2 ONNX telemetry forecast; advisory only |
| SAGE | `LlamaPlanner` | llama.cpp `llama-cli` task planner |

The command-backed media roles are executable adapters, not bundled implementations of OpenCV, Whisper, MediaPipe, RIFE, Real-ESRGAN, RNNoise or llama.cpp. The host must install and configure the actual executables and model assets. SAGE is a planner, not a media worker.

## Configuration and registration

1. Add each backend executable to `moli::process::Policy::executables` with a stable command ID and absolute path.
2. Construct each `CommandWorkerSpec` with its command ID, input roots, output root, flags, timeout, memory estimate and option allowlist.
3. Configure `BuiltinWorkerConfig` with FFmpeg, timeline, the eight media backend specs and the SCRIBE output directory.
4. Optionally set `BuiltinWorkerConfig::granite` after the ONNX artifact and minimal Python runtime are installed. The GRANITE worker is registered only when this optional spec is present.
5. Call `register_builtin_workers(registry, runner, config)` once before using the registry.
6. Construct `LlamaPlanner` separately and pass it to `Engine::run(job, planner)`. SAGE sees only tools that have actually been registered.

## Granite forecast worker

The Granite worker reuses the hardened `CommandWorker` boundary. Configure its process command ID to an allowlisted Python interpreter and its fixed arguments to the absolute script, model and manifest paths. It accepts an input JSON file and writes a forecast JSON artifact using a private, no-overwrite output path. Add `--advisory-failure` to the fixed arguments: a model, manifest, telemetry or ONNX Runtime failure then publishes an artifact with `available: false`, `forecast: null`, and reason `forecast_unavailable`, and exits successfully so an optional forecast cannot fail the surrounding job. A successful result contains `available: true`, the exact feature order and the forecast matrix. A process launch or output-publication failure still fails the worker.

The input file must contain the exact ordered features `total_bytes,available_bytes,process_bytes` and exactly the context length declared by `model.onnx.manifest.json`. Each row contains finite byte-count values, oldest first. The host application or telemetry sampler must create this rolling window at a fixed cadence; the worker does not collect history itself.

A Linux sampler is provided at `tools/models/sample_memory_telemetry.py`. It reads the target MOLI process's `/proc/<pid>/status`, host memory metrics and cgroup v1/v2 limits/usage, retaining a rolling history at the requested interval. Example (replace the service unit and paths):

```sh
MOLI_PID="$(systemctl show -p MainPID --value moli-worker.service)"
python3 tools/models/sample_memory_telemetry.py \
  --pid "$MOLI_PID" \
  --manifest /opt/moli/Assets/Models/GraniteTTM/model.onnx.manifest.json \
  --output /var/lib/moli/telemetry/window.json \
  --interval 1
```

It writes the window only after enough samples have accumulated and then atomically refreshes it as new samples arrive. Run it under the same service identity or a dedicated read-only observer identity with permission to inspect the MOLI process and write only to the telemetry input directory. The sampling cadence and process PID must remain stable for each window.

Example configuration (adapt paths and resource estimates to the deployment):

```cpp
policy.executables.emplace("granite-python", "/usr/bin/python3");

moli::workers::CommandWorkerSpec granite;
granite.name = "telemetry.granite.forecast";
granite.codename = "GRANITE";
granite.description = "Advisory IBM Granite TTM-R2 memory telemetry forecast.";
granite.command_id = "granite-python";
granite.fixed_arguments = {
    "/opt/moli/tools/models/granite_infer.py",
    "--model", "/opt/moli/Assets/Models/GraniteTTM/model.onnx",
    "--manifest", "/opt/moli/Assets/Models/GraniteTTM/model.onnx.manifest.json",
    "--advisory-failure"
};
granite.input_flag = "--input";
granite.output_flag = "--output";
granite.input_roots = {"/var/lib/moli/telemetry"};
granite.output_root = "/var/lib/moli/forecasts";
granite.timeout = std::chrono::minutes(2);
granite.estimated_memory_bytes = 512ULL * 1024ULL * 1024ULL;
granite.maximum_input_bytes = 16ULL * 1024ULL * 1024ULL;
granite.maximum_output_bytes = 4ULL * 1024ULL * 1024ULL;

builtin.granite = granite; // omit until model and runtime are installed
```

Install only the runtime dependencies for inference:

```sh
python3 -m pip install -r tools/models/requirements-granite-runtime.txt
```

The export environment is separate and uses `tools/models/requirements-granite-onnx.txt` plus the pinned CPU PyTorch build. Export and validate the ONNX artifact with the Granite Actions workflow or run `bash tools/models/export_granite_ttm.sh` locally before configuring this worker.

Granite predictions are recommendations only. They must never increase memory budgets, approve work, alter worker permissions or bypass live admission checks. When configured with `--advisory-failure`, model/data/inference failures become an explicit unavailable artifact and do not block the rest of the job. Missing executable permissions or inability to publish the artifact remain genuine worker failures.

## SAGE and command workers

SAGE asks the configured llama.cpp process for JSON steps and propagates the engine cancellation token into that process. The planner rejects malformed plans, duplicate step IDs, unknown tools, empty plans and retry counts outside 1–3. Engine-side input schema validation remains authoritative; a language model cannot bypass it.

## Security and deployment

`CommandWorker` accepts `input_path`, `output_path` and optional allowlisted `options`. Input files must be regular files under configured input roots. Output files must be new files under an existing configured output root. Each invocation receives a unique private staging directory; only a verified non-empty regular artifact is hard-linked into the final destination. Input and output byte limits are enforced, but the output ceiling is checked after backend execution and is not a temporary-disk quota.

The process runner's timeout and captured-output bounds are not hard CPU/RAM quotas. Apply OS-level cgroup CPU, memory, process and descriptor limits, read-only filesystem policy, and quota-controlled staging/output volumes. The systemd profile at `deploy/systemd/moli-worker-hardening.conf` is a starting point, not an active sandbox until installed and verified on the deployment host. See [Deployment isolation](DeploymentIsolation.md).
