# MOLI Editing Engine

MOLI's editing engine is a C++20 orchestration layer. It coordinates registered workers; each worker is a `Tool` implementation with a stable codename.

> **Implementation status:** This is an orchestration and media-worker foundation. It is not yet a complete non-linear editor, and the process runner is not a security sandbox. See the repository-level [security and deployment notes](../SECURITY.md).

## Worker addressing

A job plan may address a worker by its implementation name or codename. Codenames are unique, stable identifiers intended for planner output, logs, UI controls and automation. The canonical catalog is in `include/moli/engine/workers.hpp`.

| Codename | Responsibility | Intended backend |
|---|---|---|
| ORBIT | Timeline and project orchestration | OpenTimelineIO |
| LENS | Media probing and metadata inspection | FFmpeg / FFprobe |
| PIXEL | Image processing and frame transforms | OpenCV |
| WAVE | Audio processing and mixing | FFmpeg |
| VOX | Speech recognition and transcription | whisper.cpp |
| SCRIBE | Subtitle alignment and caption generation | MOLI caption pipeline |
| SAGE | Prompt understanding and semantic planning | llama.cpp |
| VISION | Object and scene understanding | MediaPipe / ONNX Runtime |
| TRACK | Motion and object tracking | OpenCV |
| FLOW | Frame interpolation | RIFE |
| UPSCALE | Super-resolution and restoration | Real-ESRGAN |
| CHROMA | Color correction and grading | OpenCV / FFmpeg |
| DENOISE | Audio and image denoising | RNNoise / OpenCV |
| FORGE | MP4 trim/render and export validation | FFmpeg |
| GRANITE (optional) | Memory telemetry forecasting | IBM Granite TTM-R2 via Python ONNX Runtime |

The registry rejects duplicate implementation names and codenames. A catalog entry is not itself an installed worker; only concrete plugins registered in `ToolRegistry` can run. Register tools before execution and do not mutate the registry concurrently with engine runs: the current registry has no internal synchronization.

## Execution components

- **Engine:** validates plan step identity and tool availability before execution, validates worker inputs against the supported schema subset, dispatches workers by name/codename, propagates cancellation, retries failed steps up to each step's configured attempt limit, emits events and passes prior outputs to subsequent steps.
- **Memory admission:** each worker attempt obtains a RAM permit before execution. A shared `MemoryAdmissionController` tracks active reservations across Engine instances when the same controller is supplied through `EngineOptions`. Missing/invalid telemetry fails closed. Default estimates are 64 MiB; LENS requests 128 MiB and FORGE requests 512 MiB. These are estimates, not hard per-process memory limits; GPU/VRAM is not accounted for.
- **Process runner:** uses absolute executable paths from a command-ID allowlist and `posix_spawn` argument arrays; it does not invoke a shell. It applies a fixed minimal environment, execution timeout, cancellation, and bounded combined stdout/stderr capture. Captured output limits do not cap media file size, temporary disk use, CPU, memory, or descriptor count.
- **ORBIT:** probes and validates an ordered list of source video clips and an optional sequential audio lane (up to 32 clips). It verifies source ranges, rejects overlapping audio clips on the same lane, inserts explicit OTIO gaps for audio placement, and emits an OpenTimelineIO-compatible `Timeline.1` document with video and audio tracks.
- **WAVE:** trims, gain-adjusts, delays and mixes up to 32 audio sources into a validated AAC/M4A artifact. The resulting audio can be passed into FORGE as a separate job step.
- **LENS:** runs FFprobe against an input file under configured input roots and returns parsed stream/container metadata.
- **FORGE:** accepts either a bounded single-source trim or an ordered clip list (including ORBIT's previous-step output), writes a private temporary concat manifest, renders MP4 with fixed encoding options into a configured output root, then probes the output and checks that it is a non-empty video artifact. Existing output files are not overwritten.

## Validation and resource budgets

The engine supports a deliberately limited JSON Schema subset for tool input preflight: type checks, required properties, object properties, array item/count constraints, string length constraints, numeric bounds, enums, and `anyOf`. It is not a full JSON Schema validator. Unsupported schema keywords must not be relied upon for enforcement; workers need their own semantic and domain-specific validation.

The engine enforces configurable admission limits before dispatch: maximum plan steps, attempts per step, aggregate attempts, serialized job and step input bytes, per-step output bytes, and aggregate retained output bytes. Defaults are 128 steps, 3 attempts per step, 256 total attempts, 4 MiB job input, 4 MiB per-step input, 16 MiB per-step output, and 64 MiB aggregate output. Configure them through `EngineOptions::limits`. These are serialized-payload limits, not hard process-memory quotas; worker allocations and native media artifacts still require OS/container limits.

Memory admission is based on estimates and available telemetry. It is a scheduling/admission mechanism, not a containment mechanism. In particular, a worker can exceed its estimate. Multiple Engine instances should share one `MemoryAdmissionController` through `EngineOptions` to avoid independent admission budgets, but even a shared controller does not impose OS-level limits.

## Filesystem and subprocess trust

- FORGE and WAVE render into private staging directories on the destination filesystem, validate staged outputs, and publish without replacing an existing destination.
- Input path validation and the later FFmpeg/FFprobe open are separate pathname operations. If an untrusted actor can modify an input root, a replacement between validation and use may be possible. Keep input roots non-writable by untrusted users; descriptor-based race-resistant input opening remains future hardening.
- The process runner's bounded stdout/stderr capture is not a disk quota. It does not provide CPU, address-space, file-size, file-descriptor, or temporary-storage quotas.
- A strict close-all-except-allowlisted file-descriptor policy and bounded handling of descendants that retain output pipes remain hardening items. Do not treat process execution as a descriptor or filesystem sandbox.
- For hostile media, run MOLI in a dedicated low-privilege service/container with externally enforced CPU, memory, process-count, file-size, descriptor, and disk limits. Restrict filesystem mounts and network access independently of MOLI.

## Platform and packaging status

The current implementation depends on POSIX process and filesystem APIs. Linux is the primary supported runtime; CMake deliberately rejects Windows because a Windows process/filesystem backend is not implemented. Non-Linux memory telemetry is not implemented.

The top-level CMake configuration provides install targets, exported `MOLI::Engine`, package/version configuration, and vendored nlohmann/json headers when the bundled dependency is selected. CI includes a downstream `find_package(MOLI)` consumer smoke test. Treat package distribution as provisional until that consumer build passes on a functioning CI runner.

## Additional worker backends and bootstrap

The optional bootstrap in `include/moli/workers/backend_workers.hpp` registers 13 core media tools in one call: ORBIT, LENS, WAVE, FORGE, PIXEL, VOX, SCRIBE, VISION, TRACK, FLOW, UPSCALE, CHROMA and DENOISE. It requires explicit FFmpeg/FFprobe configuration, timeline settings, eight command-worker specs, and a SCRIBE output directory. GRANITE is an optional fourteenth command worker, registered only when `BuiltinWorkerConfig::granite` is configured with an allowlisted Python executable, the `granite_infer.py` script, a validated ONNX model/manifest, and dedicated telemetry input and forecast output roots. Register once before engine execution; do not call it on a registry that already contains these workers.

PIXEL, VOX, VISION, TRACK, FLOW, UPSCALE, CHROMA and DENOISE now have concrete `CommandWorker` adapters. They resolve only configured command IDs from the process allowlist, accept input/output paths constrained to configured roots, forward only configured option keys, apply a timeout, enforce configurable input and output artifact byte ceilings before publication, and require the backend to produce a non-empty output artifact. The output ceiling is a publication guard, not a hard temporary-disk quota. The adapters do not bundle or implement the upstream algorithms themselves. Deployments must install the matching backend and model assets; backends with incompatible native CLI conventions need a narrow wrapper executable. These eight roles are therefore integration-ready extension points, not turnkey AI features.

SCRIBE is a native timestamped-transcript-to-SRT writer. It validates ordered segment timestamps, bounds segment count/text size, stages output with exclusive file creation, and publishes without replacing an existing file.

SAGE is implemented as `LlamaPlanner`, a separate `JobPlanner` backed by an allowlisted llama.cpp command. It supplies registered tool descriptions/schemas to the model and rejects malformed plans, duplicate step IDs, unknown tools, empty/oversized plans and invalid retry counts. Engine preflight remains authoritative for tool schemas. The host must supply a compatible llama.cpp executable and model file. When GRANITE is configured, SAGE may plan it as a normal registered worker. GRANITE forecasts the supplied fixed-cadence memory history and publishes a JSON artifact; it does not collect history or affect the engine's deterministic admission decisions.

## Editing features and limitations

ORBIT, LENS, WAVE and the bounded MP4 FORGE workflow remain the concrete native media workers. ORBIT emits one sequential video track and can describe one sequential audio lane with explicit gaps in its OTIO-compatible document. FORGE does not yet render ORBIT's audio lane directly; audio must still be mixed through WAVE and supplied as a separate artifact.

Transitions, overlapping video layers, multiple independently editable audio lanes, effects, keyframes, project persistence and native OTIO library round-tripping are not yet implemented. WAVE currently creates a separate mixed audio artifact; it is not a full timeline-native audio editor. FORGE supports ordered clip concatenation and re-encoding; mixed-format edge cases and broader media compatibility still need fixture coverage.

GPU acceleration, artifact checksums, crash recovery, a production AI planner policy, and editor UI integration remain pending. The configured command adapters do not themselves prove model quality, GPU compatibility, or backend availability. This is not yet a production-ready full video editor engine.

## Engine execution budgets

The engine applies the configurable defaults described above before dispatch and before retaining successful outputs. Keep deployment-specific limits aligned with expected media metadata sizes. These limits do not replace OS/container controls for native allocations, CPU time, disk usage, or media artifact size.

