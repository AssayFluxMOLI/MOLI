# MOLI — Media Orchestration & Linguistic Intelligence

**An AssayFlux media-intelligence platform.**

MOLI is a native C++20 media orchestration system. Its central engine coordinates specialized tools, carries structured JSON outputs between stages, and stops a workflow safely when a required stage fails.

> **Project status:** MOLI is an actively developed orchestration and media-worker foundation, not yet a production-hardened sandbox or a complete non-linear video editor. Review [SECURITY.md](SECURITY.md) before processing untrusted media or deploying multi-tenant workloads.

## Central engine

- `include/moli/engine/engine.hpp` — public job, plan, tool, registry, event, and result interfaces.
- `src/engine.cpp` — plan validation, tool dispatch, sequential execution, retries, cancellation, output hand-off, and failure propagation.
- `tests/engine_tests.cpp` — tests for hand-off, retry, failure stopping, preflight validation, and observer isolation.

### Execution model

1. A caller submits a job and a plan, or supplies a `JobPlanner` implementation to produce the plan.
2. The engine validates step identity and tool availability before execution and validates step inputs against the registered tool's supported schema subset.
3. The engine invokes each tool in plan order.
4. Successful structured outputs are stored by step ID and made available to later tools through `ToolContext::prior_outputs`. Original job inputs remain available through `ToolContext::job`.
5. Failed steps are retried up to the step's configured attempt limit. If still unsuccessful, later steps are skipped.
6. Cancellation and lifecycle events are exposed to the host application. Observer failures cannot interrupt the pipeline.

The planner interface is replaceable: an AI planner can inspect `ToolRegistry::describe()` to discover registered tool names, descriptions, and JSON input schemas, then produce a plan without coupling model inference to execution. Tool adapters for FFmpeg, vision, speech, model inference, timeline editing, and export can register through `ToolRegistry`. Tool payloads use nlohmann/json so adapters can exchange structured media metadata rather than flat strings.

The optional central bootstrap in `include/moli/workers/backend_workers.hpp` registers 13 core media tools: ORBIT, LENS, WAVE, FORGE, PIXEL, VOX, SCRIBE, VISION, TRACK, FLOW, UPSCALE, CHROMA, and DENOISE. GRANITE is an optional fourteenth worker, registered only when an ONNX model, manifest, Python runtime and telemetry paths are configured. Eight roles use explicitly configured command adapters; their upstream executables and model files are deployment dependencies, not bundled binaries. Each adapter also has configurable input and output artifact size ceilings (defaults: 8 GiB input and 2 GiB output); the output check occurs before publication and does not prevent temporary-disk exhaustion. SCRIBE has a native timestamped-transcript-to-SRT implementation. SAGE is provided separately as a llama.cpp-backed `JobPlanner` and is not a media `Tool`. See [WorkerBackends.md](docs/WorkerBackends.md) for configuration, backend requirements, and security boundaries.

### Granite TTM-R2 telemetry model

The repository includes a pinned IBM Granite TTM-R2 checkpoint and a GitHub Actions workflow (manual or triggered by model-pipeline changes) that exports an ONNX artifact, checks graph validity, runs CPU inference, and compares ONNX output with PyTorch. Its feature contract matches the actual `MemorySnapshot` fields `total_bytes`, `available_bytes`, and `process_bytes`. An optional `GRANITE` command worker invokes the verified Python/ONNX Runtime adapter and publishes a forecast artifact for later workflow steps. A host telemetry sampler (`tools/models/sample_memory_telemetry.py`) supplies the fixed-cadence history window; the worker does not collect it. The result explicitly marks `available: true` or, on model/data/runtime failure, publishes `available: false` when configured for advisory failure handling. Granite is not loaded into the C++ runtime and does not influence admission or scheduling. Forecasts remain advisory; deterministic live memory checks retain authority. See [the Granite inference contract](Assets/Models/GraniteTTM/INFERENCE.md) and [worker setup](docs/WorkerBackends.md).

**Host integration rule:** Populate the registry before starting jobs and treat it as immutable while any engine is executing. The current registry is not synchronized for concurrent mutation.

### Build and test

~~~sh
cmake -S . -B build -DMOLI_BUILD_TESTS=ON
cmake --build build --parallel
ctest --test-dir build --output-on-failure

# Install the library, public headers, and CMake package config
cmake --install build --prefix "$PWD/stage"
~~~ 

Downstream CMake projects can then use `find_package(MOLI CONFIG REQUIRED)` and link `MOLI::Engine` with `-DCMAKE_PREFIX_PATH=/path/to/stage`. CI includes a clean installed-package consumer smoke test; successful execution is still pending restoration of a working GitHub Actions runner.

The current CI exercises a Linux Release build, CTest, and an AddressSanitizer/UndefinedBehaviorSanitizer configuration. A green CI run establishes that those jobs passed for the tested commit; it does not establish security under hostile inputs, resource exhaustion, all supported distributions, or production deployment conditions.

## Security and resource boundaries

MOLI uses defense-in-depth checks, but its process runner is **not an operating-system sandbox**.

- **Schema preflight:** Worker inputs are checked against the supported JSON Schema subset declared by each tool: types, required fields, properties, array item/count bounds, string length bounds, numeric bounds, enums, and `anyOf`. This is not a complete JSON Schema implementation; worker implementations must continue domain-specific validation.
- **Memory admission:** On Linux, admission uses `/proc/meminfo` and attempts to account for finite cgroup v1/v2 limits and usage, including ancestor limits. Admission reservations are estimates, not hard process limits. GPU/VRAM is not accounted for. Non-Linux memory telemetry is not implemented and fails closed.
- **Output publication:** FORGE and WAVE use private staging on the destination filesystem, validate staged artifacts, and publish without replacing an existing destination. This protects the final output name against common pre-planted symlink and overwrite races; it does not make arbitrary input paths race-free.
- **Process execution:** The runner uses allowlisted executable paths, argument arrays without a shell, a minimal environment, timeout/cancellation handling, and bounded captured stdout/stderr. Captured-output limits do not limit media artifact size or temporary disk usage.
- **Missing hard quotas:** The runner does not itself impose per-process CPU, address-space/memory, file-size, file-descriptor, or disk quotas. Enforce these outside MOLI with an OS/container boundary before accepting hostile workloads.
- **Engine payload budgets:** The engine enforces configurable defaults for plan steps, per-step and aggregate attempts, serialized job/step inputs, and per-step/aggregate serialized outputs. These are admission and retained-payload limits, not hard RSS or native allocation quotas. Configure them through `EngineOptions::limits` and retain external OS/container limits.
- **Filesystem trust:** Input path validation and later subprocess opening are separate operations. Do not allow untrusted actors to mutate configured input roots. Descriptor-based, race-resistant input opening remains a hardening item.
- **Descriptor isolation:** Do not assume subprocesses are a complete descriptor sandbox. A stricter inherited-file-descriptor policy remains a hardening item.
- **Platform:** POSIX APIs are required. Linux is the primary supported runtime. Windows is explicitly rejected by CMake until a dedicated backend exists.

See [SECURITY.md](SECURITY.md) for the threat model, operational requirements, known gaps, and prioritized remediation checklist.

## Third-party source catalogue

The mirrored upstream projects are grouped under `third_party/` by their primary engineering responsibility. The catalogue is documented in [third_party/README.md](third_party/README.md).

| Category | Projects |
|---|---|
| AI compute | GGML |
| AI inference | llama.cpp, ONNX Runtime |
| AI language | SentencePiece |
| AI pipelines | MediaPipe |
| AI search | FAISS |
| AI speech | whisper.cpp |
| AI workers | Real-ESRGAN, RIFE, SAM2 |
| Audio processing | RNNoise |
| Core diagnostics | spdlog |
| Core serialization | FlatBuffers, nlohmann-json |
| Core utilities | fmt |
| Developer CLI | CLI11 |
| Developer testing | GoogleTest |
| Developer benchmarking | Google Benchmark |
| Execution | Taskflow |
| Media codecs | FFmpeg |
| Media GPU processing | libplacebo |
| CPU acceleration | XNNPACK |
| Timeline | OpenTimelineIO |
| Vision 3D | Open3D |
| Computer vision | OpenCV |

These directories are source mirrors. Their presence does not mean a project is currently compiled, linked, packaged, or active at runtime. Production integration is controlled by MOLI's CMake targets and platform build configuration. Native dependencies must be built for each supported platform and Android ABI as applicable.

## Upstream licensing

MOLI does not relicense upstream projects under one common licence. Each project retains its original licence, copyright notices, attribution requirements, and applicable third-party terms.

- Individual licence materials: corresponding per-project subdirectories under `LICENSES/`.
- Consolidated upstream licence texts and notices: `LICENSES/UPSTREAM_LICENSES.md`.

Review applicable upstream terms and transitive dependencies before distributing binaries or modified source. The presence of a licence file is not a substitute for a distribution-specific compliance review.

## Development

- The active development branch is `main`.
- Preserve upstream source contents and notices when maintaining vendored projects.
- Keep security limitations and implementation status synchronized with code changes. Do not describe planned controls as implemented controls.
