# Director-X Vision Architecture

## Mission
Build an AssayFlux-owned, C++-first video-AI platform that analyses audiovisual media, produces explainable editing decisions and supplies validated edit plans to Director X.

## Rules
- Production inference and media orchestration are native C++.
- Python is permitted in offline research/training, not required in the Android production process.
- Third-party libraries sit behind AssayFlux-owned adapters; their types do not leak into public SDK headers.
- AI analysis never directly mutates a user's project.
- Every edit is a typed, versioned and validated command.
- Tasks are cancellable and resource-aware.
- Models are separate, versioned assets; declaring a capability does not mean its model is installed.
- Core workflows should operate offline where practical.

## Logical architecture
```text
Director X / AssayFlux hosts
          |
     Public C++ SDK
          |
       AI Director
          |
     Task Orchestrator
     /      |       \
  Vision   Audio   Motion
     \      |       /
   Editing Intelligence
          |
  Creative Intelligence
          |
        AI Core
   /       |        \
Registry Scheduler Resource Manager
          |
    Runtime Adapters
 /       |       |       |        \
FFmpeg OpenCV ONNXRT whisper.cpp MediaPipe
          |
    OS / Hardware APIs
```

## Subsystems
- **AI Core:** lifecycle, configuration, capability discovery, task state, cancellation, events and recovery.
- **Vision:** scene/shot understanding, objects, people, segmentation, OCR, composition and visual embeddings.
- **Audio:** transcription, voice activity, silence, sound events, audio quality and music analysis.
- **Motion:** tracking, optical flow, camera motion, stabilization analysis and reframing.
- **Editing:** highlight ranking, cut prediction, shot sequencing, pacing, beat alignment and continuity.
- **Creative:** colour recommendations, enhancement and style analysis.
- **AI Director:** intent interpretation, task decomposition, tool selection and edit-plan generation.
- **Model Factory:** dataset governance, training, fine-tuning, evaluation, export and release.

## Trust boundaries
1. Treat imported media and downloaded models as untrusted.
2. Verify model manifests and hashes before loading.
3. Bound input dimensions, duration, memory and task concurrency.
4. Validate AI plans against project assets, timestamps and allowed operations.
5. Require host approval for destructive operations.
6. Never interpret model output as shell commands, native code or arbitrary filesystem instructions.

## Data flow
Import media -> extract timestamped video/audio -> generate observations with provenance -> rank candidate edits -> generate versioned edit plan -> validate -> preview -> host executes approved operations.
