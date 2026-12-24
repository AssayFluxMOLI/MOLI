# Security and Licensing Policy

## Dependency governance
Maintain a version-pinned SBOM for every release. Record upstream URL, exact version/commit, SPDX licence, local modifications, build flags, transitive dependencies, notices and redistribution/patent terms.

## Foundation-specific gates
- **FFmpeg:** determine effective LGPL/GPL configuration; review enabled codecs, external libraries, patents and distribution separately.
- **OpenCV:** verify version, enabled modules, bundled third-party code and notices.
- **ONNX Runtime:** verify version, execution providers, custom operators, third-party components and Android packaging.
- **whisper.cpp:** review source licence and every downloaded Whisper weight/model's separate terms.
- **MediaPipe:** review source, transitive dependencies, graph/task assets and model-weight terms.

## Model and dataset licensing
Never infer model-weight rights from source-code licensing. Track code, architecture, weights, datasets, tokenizer/vocabulary/voice assets, fonts, LUTs and sample media separately.

## Security controls
- Verify model hashes; use signed manifests for production releases.
- Reject malformed manifests and unsupported tensor shapes.
- Bound media dimensions, duration, frame rate and memory.
- Treat media and model files as untrusted input.
- Separate model execution from arbitrary command execution.
- Never expose shell/filesystem tools to model outputs.
- Validate edit plans against project assets and allowed operations.
- Require confirmation for destructive actions.
- Make cloud inference opt-in and disclose data transfer.

## Release gate
No release without SBOM, notices, model cards, security checks, device tests and documented limitations.
