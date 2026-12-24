# MOLI Editing Engine

MOLI's editing engine is a C++20 orchestration layer. The engine coordinates registered
workers; each worker is a `Tool` implementation with a stable codename.

## Worker addressing

A job plan may address a worker by its implementation name or codename. Codenames are
unique, stable identifiers intended for planner output, logs, UI controls and automation.
The canonical catalog is in `include/moli/engine/workers.hpp`.

| Codename | Responsibility | Intended backend |
|---|---|---|
| ORBIT | Timeline and project orchestration | OpenTimelineIO |
| LENS | Media probing, decode and encode | FFmpeg |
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
| FORGE | Final render, mux and export validation | FFmpeg |

These are worker identities and backend assignments, not assertions that all backend
adapters are already implemented or available on the host. A worker becomes callable only
after its concrete plugin is registered in `ToolRegistry`.

## Execution contract

1. The planner creates a sequence of steps addressed by worker codename.
2. The engine validates every step and worker before executing the first step.
3. Each worker receives the job, step inputs, prior step outputs and cancellation token.
4. Outputs are recorded under step ID and become available to subsequent workers.
5. A failed step stops downstream steps; retries are bounded by `max_attempts`.
6. Events are emitted for UI progress. Event-handler exceptions are isolated.

Register a worker with a concrete class implementing `Tool::name()`,
`Tool::codename()` and `Tool::execute()`. The registry rejects
duplicate names and codenames. Do not implement workers by passing arbitrary shell strings;
external-process adapters must use executable allowlists, argument arrays, bounded output,
timeouts, cancellation and validated artifact paths.

## Memory and safety

The memory governor currently provides Linux memory telemetry and a priority queue with
reservation accounting. It is not yet a hard real-time admission gate inside every Engine
step. Production integration must connect scheduling permits to worker invocation, refresh
telemetry during long-running jobs, account for GPU/accelerator memory, and support
cooperative pause/cancel. Memory estimates are advisory unless a worker enforces its own
bounded allocation strategy.

## Current readiness boundary

The orchestration API, codename registry, sequential hand-off, retry/cancel events and
memory-queue primitives are implemented. Real FFmpeg/OpenCV/AI worker plugins, artifact
lifecycle/checksum validation, GPU resource governance and end-to-end editor workflows
remain separate integration work. Do not mark the editor engine production-ready until
those adapters and device-level tests pass.
