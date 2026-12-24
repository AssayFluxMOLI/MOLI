# Acceptance Criteria

## Core build
- Reproducible build with pinned compiler/toolchain.
- Dependency-free core builds without optional third-party libraries.
- Unit tests run on development host.
- Android cross-compilation tested for every declared ABI.
- Public headers do not expose third-party types.

## Runtime adapters
For each enabled adapter: exact version/build flags recorded; licence reviewed; initialization/shutdown, malformed input, error and cancellation paths tested; memory measured; ABI packaging verified; real-device smoke test recorded.

## Analysis
- Audio/video timestamps remain aligned.
- Results reference stable source asset IDs.
- Model observations identify producer/version.
- Confidence semantics are documented.
- Analysis does not modify original media or project state.

## AI Director
- Plans validate against versioned schema.
- Clip references exist and ranges fit source duration.
- Track/transition constraints are checked.
- Unsupported operations are rejected.
- Destructive actions require host approval.
- Arbitrary shell/native code is never accepted as an edit instruction.

## Mobile performance
Measure peak memory, cold/warm model load, per-task latency, CPU/GPU/NPU usage where available, battery/thermal behaviour, long-video stability and fallback behaviour.

## Model release
Record provenance/licence, verify checksum, evaluate on held-out data, meet quality/performance thresholds, publish model card/limitations and test rollback.

## Current status
All criteria are pending implementation. Documentation and repository bootstrap are not evidence of a passing implementation.
