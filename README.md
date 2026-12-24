# MOLI — Media Orchestration & Linguistic Intelligence

**An AssayFlux media-intelligence platform.**

MOLI is a native C++20 media orchestration system. Its central engine coordinates specialized tools, carries structured JSON outputs between stages, and stops a workflow safely when a required stage fails.

## Central engine

- `include/moli/engine/engine.hpp` — public job, plan, tool, registry, event, and result interfaces.
- `src/engine.cpp` — plan validation, tool dispatch, sequential execution, retries, cancellation, output hand-off, and failure propagation.
- `tests/engine_tests.cpp` — tests for hand-off, retry, failure stopping, preflight validation, and observer isolation.

### Execution model

1. A caller submits a job and a plan, or supplies a JobPlanner implementation to produce the plan.
2. The engine validates every step and confirms every requested tool is registered before executing anything.
3. The engine invokes each tool in plan order.
4. Successful structured outputs are stored by step ID and made available to every later tool through ToolContext::prior_outputs. Original job inputs remain available through ToolContext::job.
5. Failed steps are retried up to their configured attempt limit. If still unsuccessful, later steps are marked skipped.
6. Cancellation and lifecycle events are exposed to the host application. Observer failures cannot interrupt the pipeline.

The planner interface is replaceable: an AI planner can inspect ToolRegistry::describe() to discover registered tool names, descriptions, and JSON input schemas, then produce a validated plan without coupling model inference to execution. Tool adapters for FFmpeg, vision, speech, model inference, timeline editing, and export can register through ToolRegistry. Tool payloads use the vendored nlohmann/json library so adapters can exchange structured media metadata rather than flat strings.

### Build and test

~~~sh
cmake -S . -B build -DMOLI_BUILD_TESTS=ON
cmake --build build --parallel
ctest --test-dir build --output-on-failure
~~~

## Third-party source catalogue

The 25 mirrored upstream projects are grouped under `third_party/` by their primary engineering responsibility. The catalogue is documented in [third_party/README.md](third_party/README.md).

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

Review applicable upstream terms before distributing binaries or modified source.

## Development

- Work directly on `main`.
- Preserve upstream source contents and notices when maintaining vendored projects.
