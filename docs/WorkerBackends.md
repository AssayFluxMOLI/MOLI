# Worker backend integration

MOLI keeps worker identities separate from installed backends. The eight command-backed roles are configured with an allowlisted command ID in `moli::process::Policy`, explicit input/output roots, and backend-specific flags. The command runner does not invoke a shell.

## Roles added

| Role | Implementation boundary | Backend expectation |
|---|---|---|
| PIXEL | `CommandWorker` | OpenCV-based image/frame CLI or a small adapter executable |
| VOX | `CommandWorker` | whisper.cpp CLI adapter |
| VISION | `CommandWorker` | MediaPipe/ONNX inference adapter |
| TRACK | `CommandWorker` | OpenCV tracking adapter |
| FLOW | `CommandWorker` | RIFE inference adapter |
| UPSCALE | `CommandWorker` | Real-ESRGAN adapter |
| CHROMA | `CommandWorker` | FFmpeg/OpenCV grading adapter |
| DENOISE | `CommandWorker` | FFmpeg/RNNoise/OpenCV denoise adapter |
| SCRIBE | Native `ScribeWorker` | Built-in timestamped transcript-to-SRT writer |\n| GRANITE | Optional `CommandWorker` | IBM Granite TTM-R2 ONNX memory-telemetry forecast; advisory only |
| SAGE | `LlamaPlanner` | llama.cpp `llama-cli` model runner |

The command-backed workers are executable adapters, not bundled implementations of OpenCV, Whisper, MediaPipe, RIFE, Real-ESRGAN, RNNoise, or llama.cpp. GRANITE is optional and is registered only when `BuiltinWorkerConfig::granite` is set; it is not available to SAGE otherwise. The host must install and configure the actual backend and model assets. For backends whose native CLI uses a different output convention, configure a narrow adapter executable that accepts MOLI's configured input/output flags and writes the requested output file.

## Configuration and registration

1. Add each backend executable to `process::Policy::executables` using a stable command ID and an absolute executable path.
2. Construct each `CommandWorkerSpec` with its name, stable codename, command ID, input roots, output root, flags, timeout, memory estimate, and an allowlist of option-name-to-flag mappings.
3. Create `BuiltinWorkerConfig`, including `ffmpeg`, `timeline`, the eight backend specs, and the SCRIBE output directory.
4. Call `register_builtin_workers(registry, runner, config)` once before the registry is used. It registers ORBIT, LENS, WAVE, FORGE, PIXEL, VOX, SCRIBE, VISION, TRACK, FLOW, UPSCALE, CHROMA, and DENOISE.
5. Construct `LlamaPlanner` separately and pass it to `Engine::run(job, planner)`. SAGE is a planner, not a media tool.

`CommandWorker` accepts `input_path`, `output_path`, and an optional `options` object. Only option keys declared in the worker's configuration are forwarded. Input files must be regular files under configured input roots. Output files must be new files under an existing configured output root; the worker refuses overwrite and verifies that the backend actually produced a non-empty regular file. Each invocation receives a unique private `0700` staging directory created atomically with `mkdtemp`; only a verified artifact is hard-linked into the final destination.

SCRIBE accepts ordered `segments` with `start_seconds`, `end_seconds`, and `text`, plus a simple `.srt` `output_name`. It writes a private staging file and publishes without replacing an existing output.

SAGE asks the configured llama.cpp process for JSON steps and propagates the engine's cancellation token into that process. Cancellation is checked before launch and enforced by the process runner during inference. The planner rejects malformed plans, duplicate step IDs, unknown tools, empty plans, and retry counts outside 1–3. Engine-side tool schema validation remains authoritative; a language model is never trusted to bypass it.

## Example process policy

```cpp
moli::process::Policy policy;
policy.executables = {
    {"ffmpeg", "/usr/bin/ffmpeg"},
    {"ffprobe", "/usr/bin/ffprobe"},
    {"whisper-adapter", "/opt/moli/bin/whisper-adapter"},
    {"vision-adapter", "/opt/moli/bin/vision-adapter"},
    {"rife-adapter", "/opt/moli/bin/rife-adapter"},
    {"upscale-adapter", "/opt/moli/bin/upscale-adapter"},
    {"granite-python", "/usr/bin/python3"},
    {"llama-cli", "/opt/llama.cpp/build/bin/llama-cli"}
};
moli::process::Runner runner(policy);
```

The adapter paths above are examples only; they are not installed by this repository. For Granite, install the minimal CPU dependencies from `tools/models/requirements-granite-runtime.txt` (not the heavier export toolchain), export the ONNX artifact, and provide a telemetry JSON file with a complete manifest-sized history window. `CommandWorker` publishes the forecast JSON as a normal artifact; it does not itself sample or retain telemetry. A host sampler must populate the input window at a fixed cadence. Production deployments must also apply OS-level CPU, memory, disk, descriptor, and filesystem isolation. The process runner's timeout and captured-output bounds are not hard CPU/RAM quotas.

See [Deployment isolation](DeploymentIsolation.md) and the systemd starting profile at `deploy/systemd/moli-worker-hardening.conf`. It applies cgroup CPU/memory/process/descriptor limits and filesystem/network hardening to the service and its child workers. Persistent output and staging volumes still require host filesystem quotas; the drop-in is not active until installed and tested on the deployment host.
