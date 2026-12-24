# MOLI — Media Orchestration & Linguistic Intelligence

**An AssayFlux media-intelligence platform.**

MOLI is being developed as a native C++20 media orchestration system. Its central engine coordinates specialized tools, carries verified outputs between stages, and stops a workflow safely when a required stage fails.

## Central engine

- include/moli/engine/engine.hpp — public job, plan, tool, registry, event, and result interfaces.
- src/engine.cpp — plan validation, tool dispatch, sequential execution, retries, cancellation, output hand-off, and failure propagation.
- tests/engine_tests.cpp — tests for hand-off, failure stopping, and preflight validation.

### Execution model

1. A caller submits a job and a plan, or supplies a JobPlanner implementation to produce the plan.
2. The engine validates every step and confirms every requested tool is registered before executing anything.
3. The engine invokes each tool in plan order.
4. Successful outputs are stored by step ID and made available to all later tools through ToolContext::prior_outputs.
5. Failed steps are retried up to their configured attempt limit. If still unsuccessful, later steps are marked skipped.
6. Cancellation and lifecycle events are exposed to the host application.

The planner interface is replaceable: an AI planner can be connected later without coupling model inference to the execution engine. Tool adapters for FFmpeg, vision, speech, model inference, timeline editing, and export can register through ToolRegistry.

### Build and test

~~~sh
cmake -S . -B build -DMOLI_BUILD_TESTS=ON
cmake --build build --parallel
ctest --test-dir build --output-on-failure
~~~

## Upstream projects

The following 25 projects are vendored under upstream/, in alphabetical order. Each directory follows the MOLI NN - PROJECT NAME naming convention.

| Number | Project |
|---:|---|
| 01 | CLI11 |
| 02 | FAISS |
| 03 | FFMPEG |
| 04 | FLATBUFFERS |
| 05 | FMT |
| 06 | GGML |
| 07 | GOOGLE BENCHMARK |
| 08 | GOOGLETEST |
| 09 | LIBPLACEBO |
| 10 | LLAMA.CPP |
| 11 | MEDIAPIPE |
| 12 | NLOHMANN-JSON |
| 13 | ONNX RUNTIME |
| 14 | OPEN3D |
| 15 | OPENCV |
| 16 | OPENTIMELINEIO |
| 17 | REAL-ESRGAN |
| 18 | RIFE |
| 19 | RNNOISE |
| 20 | SAM2 |
| 21 | SENTENCEPIECE |
| 22 | SPDLOG |
| 23 | TASKFLOW |
| 24 | WHISPER.CPP |
| 25 | XNNPACK |

## Upstream licensing

MOLI does not relicense upstream projects under one common licence. Each project retains its original licence, copyright notices, attribution requirements, and applicable third-party terms.

- Individual licence materials: corresponding per-project subdirectories under LICENSES/.
- Consolidated upstream licence texts and notices: LICENSES/UPSTREAM_LICENSES.md

Review applicable upstream terms before distributing binaries or modified source.

## Development

- Work directly on main.
- Preserve upstream source contents and notices when maintaining vendored projects.
