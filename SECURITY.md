# Security, threat model, and deployment guidance

**Status:** Engineering guidance for the current MOLI implementation. This document records implemented controls and known gaps; it is not a security certification or guarantee.

## Scope and intended use

MOLI is a C++20 orchestration engine with media workers that invoke native tools such as FFmpeg and FFprobe. The current implementation is intended for controlled development and trusted-input workflows. It should not be exposed as a multi-tenant service processing arbitrary user-supplied media without additional isolation.

The principal threat is resource and filesystem abuse through malformed or adversarial job plans, JSON payloads, media files, and concurrent filesystem activity. Native media parsers increase the impact of memory-safety vulnerabilities in third-party components.

## Existing controls

The current codebase includes:

- Worker registration and plan preflight checks, including tool existence, step identity, and a supported JSON Schema subset.
- Memory admission reservations with Linux host and cgroup memory telemetry where available.
- An executable allowlist, absolute executable paths, argument arrays without shell invocation, a minimal child environment, timeout/cancellation handling, and bounded captured stdout/stderr.
- Process-group termination on timeout/cancellation.
- Private same-filesystem staging and no-replace publication for FORGE/WAVE artifacts.
- Regression tests for selected validation, process, memory, worker, and output-symlink cases.
- Linux Release and ASan/UBSan CI configurations.

These controls reduce risk but do not provide complete isolation.

## Known gaps and required mitigations

| Priority | Gap | Required mitigation before hostile/multi-tenant workloads |
|---|---|---|
| High | No global engine limits for plan steps, aggregate retries, serialized input/output size, retained output memory, or total job duration | Add engine-enforced budgets and reject over-budget plans before execution. |
| High | Process runner does not impose CPU, address-space/memory, file-size, descriptor, or disk quotas | Run each worker in an OS/container boundary with enforced limits and bounded scratch storage. |
| High | Cgroup telemetry may not reliably resolve every mount/layout or distinguish unavailable telemetry from unconstrained host memory | Resolve cgroup mounts from mountinfo; expose explicit telemetry states; fail closed when a constrained environment's effective limit is unknown. |
| Medium–High | Input validation and subprocess pathname opening are separate operations | Keep input roots non-writable by untrusted users; implement descriptor-based race-resistant opening. |
| Medium–High | No strict close-all-except-allowlisted inherited descriptor policy | Close unrelated descriptors in children and explicitly define stdin/stdout/stderr inheritance. |
| Medium | Child wait/pipe collection error paths need stronger guarantees | Never synthesize success from unavailable wait status; test wait failures and descendants retaining pipes. |
| Medium | ToolRegistry is not synchronized for concurrent mutation | Register all tools before jobs start; freeze registry during execution or add synchronization. |
| Medium | JSON Schema implementation is a subset, not the full standard | Document supported keywords, reject unsupported enforcement assumptions, and retain worker-level semantic validation. |
| Medium | CMake does not yet install/export a complete downstream package | Add install/export targets and test a clean downstream consumer. |
| Medium | GitHub Actions references use version tags rather than immutable commit pins | Pin third-party actions to verified full commit SHAs and automate updates. |
| Medium | Upstream audit is structural, not source-level | Add revision/provenance, vulnerability, build, and licence review for dependencies actually shipped. |
| Medium | Windows and non-Linux telemetry backends are absent | Keep platform support explicit; implement and test dedicated backends before claiming support. |

## Operational requirements

Until the engine and runner enforce the missing limits, deployments that process untrusted inputs should:

1. Run as a dedicated unprivileged OS user with no access to application secrets or unrelated user data.
2. Use a container, systemd scope, or equivalent isolation boundary with hard CPU, memory, process-count, file-size, open-file, and storage quotas.
3. Mount only required input and output directories; make input roots read-only to the worker wherever possible.
4. Use a bounded scratch directory with a quota and cleanup policy.
5. Disable network access for media workers unless a documented feature requires it.
6. Restrict executable paths and ensure the executable and its parent directories are not writable by untrusted users.
7. Set job-level admission limits at the service boundary: maximum steps, retries, input bytes, output bytes, media duration, resolution, and wall-clock deadline.
8. Keep the registry immutable while jobs are running and share a memory admission controller across engine instances.
9. Keep FFmpeg/FFprobe and upstream libraries patched; record the exact versions used in production.
10. Treat worker output as untrusted data and validate it before passing it to other tools or exposing it to clients.

## Validation expectations

A release intended for hostile-input processing should add and pass tests for:

- Huge plans, excessive retry counts, deeply nested/large JSON, and oversized worker outputs.
- Cgroup v1/v2, nested cgroups, mount roots, unreadable telemetry, and constrained-container fallback behavior.
- Input symlink and concurrent replacement attacks.
- Child descriptor inheritance, wait errors, output-pipe descendants, cancellation, and process-group cleanup.
- CPU, memory, file-size, descriptor, and scratch-disk exhaustion under the actual deployment boundary.
- Concurrent registry access or enforced registry immutability.
- Fuzzing of schema validation, media metadata parsing, and worker input parsing.
- ThreadSanitizer where supported, in addition to ASan/UBSan.
- Clean install and downstream CMake package consumption once packaging is implemented.

## CI interpretation

A passing build and test workflow establishes that the configured jobs passed on that commit and runner image. It does not establish that all upstream mirrors are secure, that resource limits are enforced, that all filesystem races are closed, or that production isolation is correct.

The upstream structural audit checks catalogue directory presence. It must not be represented as a vulnerability scan, provenance audit, source review, or licence approval.

## Review and change control

Update this document whenever a security control changes. For each gap marked as resolved, link the implementation and regression test, and verify the fix in CI. Do not remove a limitation merely because it has been planned or partially implemented. Record the platform, configuration, and test evidence supporting any new security claim.
