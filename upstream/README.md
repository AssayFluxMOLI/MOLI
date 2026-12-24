# Director-X Vision

**Director-X Vision** is the independent, C++-first video-AI platform development line for AssayFlux Director X. Director X is its first host application; the platform is intended to be reusable by other AssayFlux products.

## Branch isolation

- Active development branch: `Director-X-Vision`.
- Do not create pull requests from this branch.
- Do not merge this branch into `main`.
- Keep all Vision work and release history on this branch.

This branch shares its initial bootstrap commit with `main`; it is policy-isolated, not an orphan branch. GitHub may technically permit merging it. The no-merge requirement is a project rule.

## Principles

- Native C++ production runtime and SDK.
- AssayFlux-owned AI Core, orchestration, model lifecycle and proprietary intelligence.
- Progressive model ownership: approved pretrained foundations, fine-tuning, then original models.
- Offline-first core functionality.
- Typed, validated edit plans; the host editor executes timeline/render operations.
- Separate provenance and licence reviews for source code, model weights, datasets and assets.

## Foundation technologies

| Technology | Intended responsibility |
|---|---|
| FFmpeg | Media probe, demux, decode, filtering, encode and render |
| OpenCV | Image processing, classical vision, tracking and motion utilities |
| ONNX Runtime | General neural-network inference |
| whisper.cpp | Offline speech recognition |
| MediaPipe | Optional perception graphs and selected vision tasks |

These are planned adapters, not verified integrations in this repository. The target repository was empty when inspected. Exact versions, build targets, model assets, licences and runtime reachability must be verified before activation.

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

Architecture and implementation blueprint only. No production inference code, trained proprietary models, vendored foundation libraries or working Android integration have been added yet.
