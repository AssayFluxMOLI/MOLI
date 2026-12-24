# Development Roadmap

## Development policy

All project implementation and maintenance work is performed directly on `main`. Do not create development branches or routine pull requests.

## Phase 0 — Source and requirements baseline
- [x] Establish the C++-first architecture and dependency roles.
- [x] Vendor the selected upstream source projects under numbered directories `upstream/01`–`upstream/25`.
- [ ] Verify every vendored snapshot against its declared upstream repository and revision.
- [ ] Inventory dependency declarations, native build scripts, nested submodules and model assets.
- [ ] Record Android ABIs, minimum SDK, NDK, CMake and compiler versions.
- [ ] Generate an SBOM and dependency licence inventory.

**Exit gate:** source and dependency inventory verified; no integration inferred from documentation alone.

## Phase 1 — Native platform skeleton
- [ ] C++20/CMake build and reproducible toolchain.
- [ ] Public SDK, versioning, structured errors and logging.
- [ ] Task state, cancellation, progress and resource budgets.
- [ ] Capability registry and backend interfaces.
- [ ] Host unit tests and Android cross-compile targets.

**Exit gate:** dependency-free core builds and tests.

## Phase 2 — Foundation adapters
1. FFmpeg: probe, decode, audio extraction and encode.
2. OpenCV: image operations, tracking and optical-flow utilities.
3. ONNX Runtime: model sessions and tensor execution.
4. whisper.cpp: timestamped speech transcription.
5. MediaPipe: add only selected perception tasks not better served by existing adapters.

Pin exact revisions, audit licences, build each supported ABI, add smoke tests and benchmark real devices.

**Exit gate:** each enabled adapter passes build, runtime and device tests.

## Phase 3 — First offline analysis workflow
- [ ] Media metadata and frame/audio extraction.
- [ ] Scene/shot boundary analysis.
- [ ] Speech transcription and timestamps.
- [ ] Silence/audio-event analysis.
- [ ] Unified observation schema.
- [ ] First highlight-ranking baseline.
- [ ] Read-only analysis report.

**Exit gate:** repeatable offline analysis without modifying project state.

## Phase 4 — Editing Intelligence and AI Director
- [ ] Typed edit-plan schema and validator.
- [ ] Clip selection, cut ranking and sequencing.
- [ ] Duration and pacing constraints.
- [ ] Natural-language intent and task routing.
- [ ] Preview and host execution contract.

**Exit gate:** user request creates a valid previewable plan; no unvalidated timeline mutation.

## Phase 5 — Model Factory and proprietary models
- [ ] Dataset provenance, consent and annotation.
- [ ] Versioned datasets and reproducible training.
- [ ] Held-out evaluation and experiment tracking.
- [ ] Fine-tune one narrow task model.
- [ ] Export, quantize and benchmark on target devices.
- [ ] Model card, licence record and release manifest.

First candidate: scene/shot classifier or cut-point ranking, selected after data feasibility review.

## Phase 6 — Advanced intelligence
- [ ] Subject-aware reframing and segmentation.
- [ ] Music beat alignment.
- [ ] Multimodal highlight ranking.
- [ ] Colour/composition recommendations.
- [ ] User-approved preference learning.
- [ ] Optional generative capabilities after licence, safety and cost review.

## Phase 7 — Hardening and SDK
- [ ] Long-video, low-memory and thermal tests.
- [ ] Model corruption and rollback tests.
- [ ] Security review and SBOM.
- [ ] Performance baselines across supported devices.
- [ ] Stable SDK and compatibility documentation.

**Priority rule:** do not add dependencies until a measured requirement cannot be met by the existing stack.