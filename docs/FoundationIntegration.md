# Foundation Integration Matrix

## Repository status

The repository currently vendors 25 upstream source trees under `upstream/01`–`upstream/25`. These are source snapshots, not proof of working integration. The root CMake project currently exposes only a minimal interface target; it does not build or link these projects into runtime adapters.

| Foundation | Directory | Intended role | AssayFlux adapter | Current status |
|---|---:|---|---|---|
| FFmpeg | `03` | Probe, demux, decode, filter, encode and render | `IMediaBackend` | Vendored; adapter not implemented |
| MediaPipe | `08` | Selected perception graphs/tasks | `IPerceptionBackend` | Vendored; adapter not implemented |
| ONNX Runtime | `09` | General neural inference | `IInferenceBackend` | Vendored; adapter not implemented; nested Git submodules require checkout configuration |
| OpenCV | `11` | Image processing, optical flow and tracking utilities | `IVisionPrimitives` | Vendored; adapter not implemented |
| whisper.cpp | `25` | Offline speech recognition | `ISpeechBackend` | Vendored; adapter not implemented |

Other numbered upstream projects are supporting dependencies and utilities. Their roles, exact revisions, build requirements and dependency relationships must be recorded in the repository's dependency inventory before integration.

## Integration rules

- Keep each dependency behind an AssayFlux-owned adapter.
- Do not expose third-party types in public SDK headers.
- Make optional adapters independently switchable.
- Use feature flags and capability registration.
- Use one canonical media timestamp/time-base representation.
- Document pixel format, sample format, stride, ownership and buffer lifetime.
- Use bounded buffer pools and propagate cancellation.
- Model download and model execution are separate capabilities.
- Pin exact upstream revisions and record local modifications.
- Verify all required submodules and generated source inputs are available in a clean checkout.

## FFmpeg licensing gate

Effective licence depends on build configuration and enabled components. Record whether the build is LGPL-only or GPL-enabled. Codec patent and distribution questions are separate reviews.

## Model gate

A runtime library does not supply model weights. Every model needs origin, version, checksum, licence, intended use, I/O contract, evaluation metrics and supported-device records.