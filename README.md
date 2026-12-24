# Director-X Vision

**Director-X Vision** is the independent, C++-first video-AI platform for AssayFlux Director X. Director X is its first host application; the platform is intended to be reusable by other AssayFlux products.

## Development policy

- Develop directly on `main`.
- Do not create development branches.
- Do not create pull requests for routine project changes.
- Keep the repository's active implementation and release history on `main`.

## Principles

- Native C++ production runtime and SDK.
- AssayFlux-owned AI Core, orchestration, model lifecycle and proprietary intelligence.
- Progressive model ownership: approved pretrained foundations, fine-tuning, then original models.
- Offline-first core functionality.
- Typed, validated edit plans; the host editor executes timeline/render operations.
- Separate provenance and licence reviews for source code, model weights, datasets and assets.

## Vendored foundation projects

The repository contains 25 numbered vendored source trees under `upstream/01` through `upstream/25`. The primary planned video-AI foundations include:

| Project | Directory | Intended responsibility |
|---|---:|---|
| FFmpeg | `03` | Media probing, demuxing, decoding, filtering, encoding and rendering |
| MediaPipe | `08` | Selected perception graphs and vision tasks |
| ONNX Runtime | `09` | General neural-network inference |
| OpenCV | `11` | Image processing, classical vision, tracking and motion utilities |
| whisper.cpp | `25` | Offline speech recognition |

Other vendored projects provide supporting inference, media, data, concurrency, testing and utility capabilities. The numbered directories are vendored source snapshots; their presence does **not** mean that they are already linked, built, or integrated into the Director-X Vision runtime. Preserve upstream notices, licences, build files, tests and required assets when maintaining these trees.

## Documentation

- [Architecture](docs/Architecture.md)
- [Development roadmap](docs/DevelopmentRoadmap.md)
- [Foundation integration matrix](docs/FoundationIntegration.md)
- [Module catalogue](docs/ModuleCatalogue.md)
- [Native interfaces](docs/NativeInterfaces.md)
- [Model lifecycle](docs/ModelLifecycle.md)
- [Security and licensing](docs/SecurityAndLicensing.md)
- [Acceptance criteria](docs/AcceptanceCriteria.md)

## Current status

The repository contains the platform blueprint, a minimal C++20/CMake interface foundation, and 25 vendored upstream source trees. Production inference code, completed AssayFlux-owned AI modules, trained proprietary models, verified dependency adapters, and working Android integration remain to be implemented and tested.