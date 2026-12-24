# MOLI Editing Engine

MOLI's editing engine is a C++20 orchestration layer. It coordinates registered workers;
each worker is a `Tool` implementation with a stable codename.

## Worker addressing

A job plan may address a worker by its implementation name or codename. Codenames are
unique, stable identifiers intended for planner output, logs, UI controls and automation.
The canonical catalog is in `include/moli/engine/workers.hpp`.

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

The registry rejects duplicate implementation names and codenames. A catalog entry is not
itself an installed worker; only concrete plugins registered in `ToolRegistry` can run.

## Implemented execution components

- **Engine:** validates plans before execution, dispatches workers by name/codename,
  propagates cancellation, retries bounded failures, emits events and passes both all
  prior outputs and the immediately preceding step output in execution order.
- **Memory admission:** each worker attempt obtains a RAM permit before execution.
  A shared `MemoryAdmissionController` tracks active reservations across Engine instances
  when the same controller is supplied through `EngineOptions`. Missing telemetry fails
  closed. Default estimates are 64 MiB; LENS requests 128 MiB and FORGE requests 512 MiB.
- **Process runner:** uses absolute executable paths from a command-ID allowlist and
  `posix_spawn` argument arrays; it does not invoke a shell. It applies a fixed minimal
  environment, execution timeout, cancellation, and bounded combined stdout/stderr capture.
- **ORBIT:** probes and validates an ordered list of source video clips and an optional
  sequential audio lane (up to 32 clips). It verifies source ranges, rejects overlapping
  audio clips on the same lane, inserts explicit OTIO gaps for audio placement, and emits
  an OpenTimelineIO-compatible `Timeline.1` document with video and audio tracks.
- **WAVE:** trims, gain-adjusts, delays and mixes up to 32 audio sources into a validated
  AAC/M4A artifact. The resulting audio can be passed into FORGE as a separate job step.
- **LENS:** runs FFprobe against an input file under configured input roots and returns
  parsed stream/container metadata.
- **FORGE:** accepts either a bounded single-source trim or an ordered clip list (including
  ORBIT's previous-step output), writes a private temporary concat manifest, renders MP4
  with fixed encoding options into a configured output root, then probes the output and
  checks that it is a non-empty video artifact. Existing output files are not overwritten.

## Important limitations

The process runner is not an OS security sandbox. It does not yet provide seccomp,
namespace isolation, filesystem syscall confinement, CPU/memory cgroups, or a hardened
untrusted-code execution environment. Media parsing still invokes native third-party
binaries and should be isolated further before processing hostile files in a high-assurance
environment.

Memory permits are estimates based on host RAM telemetry. They do not measure GPU/VRAM,
do not enforce hard per-process memory limits, and do not dynamically resize reservations
during a render. Applications running multiple Engine instances should share one
`MemoryAdmissionController` through `EngineOptions` to avoid independent admission
budgets. Device-specific profiling and stress tests remain necessary.

ORBIT, LENS, WAVE and the bounded MP4 FORGE workflow are concrete media workers today. ORBIT
emits one sequential video track and can describe one sequential audio lane with explicit
gaps in its OTIO-compatible document. FORGE does not yet render ORBIT's audio lane directly;
audio must still be mixed through WAVE and supplied as a separate artifact. Transitions,
overlapping video layers, multiple independently editable audio lanes, effects, keyframes,
project persistence and native OTIO library round-tripping are not yet implemented. WAVE
currently creates a separate mixed audio artifact; it is not a full timeline-native audio editor. FORGE supports ordered clip concatenation and re-encoding; mixed-format edge
cases and broader media compatibility still need fixture coverage. PIXEL, VOX, SCRIBE, SAGE, VISION, TRACK, FLOW, UPSCALE, CHROMA and DENOISE remain
catalogued roles awaiting their own adapters. GPU acceleration, artifact checksums, crash recovery and
editor UI integration remain pending. This is not yet a production-ready full video editor engine.
