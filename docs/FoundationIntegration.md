# Foundation Integration Matrix

## Audit status
The target repository was empty at initial inspection. This is an integration plan, not evidence that these dependencies are currently integrated in this repository. The user reports they exist in the wider Director X codebase; exact versions and call sites must be verified against that source.

| Foundation | Intended role | AssayFlux adapter | Required verification |
|---|---|---|---|
| FFmpeg | Probe, demux, decode, filter, encode, render | `IMediaBackend` | Build flags, codecs, LGPL/GPL mode, ABI and runtime tests |
| OpenCV | Image processing, optical flow and tracking utilities | `IVisionPrimitives` | Version, enabled modules, ABI, memory and performance |
| ONNX Runtime | General neural inference | `IInferenceBackend` | Version, execution providers, opset/operator compatibility and ABI |
| whisper.cpp | Offline speech recognition | `ISpeechBackend` | Revision, model-weight provenance, languages, memory and latency |
| MediaPipe | Selected perception graphs/tasks | `IPerceptionBackend` | Task assets, transitive dependencies, notices and Android compatibility |

## Integration rules
- Keep each dependency behind an AssayFlux-owned adapter.
- Do not expose third-party types in public SDK headers.
- Make optional adapters independently switchable.
- Use feature flags and capability registration.
- Use one canonical media timestamp/time-base representation.
- Document pixel format, sample format, stride, ownership and buffer lifetime.
- Use bounded buffer pools and propagate cancellation.
- Model download and model execution are separate capabilities.

## FFmpeg licensing gate
Effective licence depends on build configuration and enabled components. Record whether the build is LGPL-only or GPL-enabled. Codec patent and distribution questions are separate reviews.

## Model gate
A runtime library does not supply model weights. Every model needs origin, version, checksum, licence, intended use, I/O contract, evaluation metrics and supported-device records.
