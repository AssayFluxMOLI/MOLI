# MOLI — Media Orchestration & Linguistic Intelligence

**MOLI** is AssayFlux's C++-first media intelligence platform: a foundation for understanding, orchestrating, transforming, and creating across video, audio, imagery, and language.

Its name expresses the platform's central ambition:

- **Media** — video, audio, images, timelines, and the creative assets that connect them.
- **Orchestration** — coordinated media pipelines, models, tools, and editing workflows.
- **Linguistic Intelligence** — speech, text, captions, transcription, semantic understanding, and language-aware creative assistance.

MOLI is designed as a reusable intelligence layer for AssayFlux creative products. Director X is its first host application.

> **One intelligent foundation. Every medium. More possibilities for creation.**

## Project principles

- **Native C++ foundation:** C++20 and CMake are the core implementation baseline.
- **AssayFlux-owned intelligence:** AI Core, orchestration, model lifecycle, and proprietary intelligence are developed as platform capabilities.
- **Progressive model ownership:** begin with appropriately licensed pretrained foundations, then fine-tune and develop original models as capabilities mature.
- **Offline-first direction:** prioritize local processing and dependable core workflows without requiring a network connection.
- **Structured execution:** use typed, validated edit plans; the host application remains responsible for executing timeline and rendering operations.
- **Responsible dependencies:** review source-code, model-weight, dataset, and asset provenance and licences independently.

## Development policy

- Work directly on `main`.
- Do not create development branches.
- Do not create pull requests for routine project changes.
- Keep active implementation and release history on `main`.

## Vendored foundation projects

The repository contains 25 numbered vendored source trees under `upstream/01` through `upstream/25`. Key planned foundations include:

| Project | Directory | Intended responsibility |
|---|---:|---|
| FFmpeg | `03` | Media probing, demuxing, decoding, filtering, encoding, and rendering |
| MediaPipe | `08` | Selected perception graphs and vision tasks |
| ONNX Runtime | `09` | General neural-network inference |
| OpenCV | `11` | Image processing, classical vision, tracking, and motion utilities |
| whisper.cpp | `25` | Offline speech recognition |

Other vendored projects provide supporting inference, media, data, concurrency, testing, and utility capabilities.

These directories are vendored source snapshots. Their presence does **not** mean they are already linked, built, or integrated into MOLI's runtime. Preserve upstream notices, licences, build files, tests, and required assets when maintaining them.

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

The repository currently contains the platform blueprint, a minimal C++20/CMake interface foundation, and 25 vendored upstream source trees. Production inference code, completed AssayFlux-owned AI modules, trained proprietary models, verified dependency adapters, and working Android host integration remain to be implemented and tested.

MOLI's architecture and roadmap describe intended direction; they should not be interpreted as claims that planned capabilities are already production-ready.

---

**MOLI — Media Orchestration & Linguistic Intelligence**  
An AssayFlux platform.
