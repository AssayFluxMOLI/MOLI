# Repository automation

MOLI keeps build validation, model export, security analysis, and release packaging as separate workflows. This avoids running expensive or privileged release tasks as part of ordinary pull-request validation.

## Workflows

| Workflow | Trigger | Purpose |
| --- | --- | --- |
| moli-engine-ci.yml | Push to main for engine/model paths; pull requests targeting main; weekly schedule; manual dispatch | Granite Python contract tests, C++ Release build and CTest, installed-package consumer smoke test, ASan/UBSan, and read-only upstream structure audit. |
| granite-ttm-onnx-export.yml | Relevant pushes to main; manual dispatch | Export the pinned Granite TTM-R2 checkpoint, validate the ONNX package, and upload the model, manifest, and checksums as an artifact. |
| security.yml | Push to main, pull requests targeting main, weekly schedule, manual dispatch | CodeQL static analysis for C++ and Python. |
| release.yml | Version tags matching v*; manual dispatch | Build and test a Linux x86_64 package, create a tarball and SHA-256 checksum, and publish a GitHub Release for version-tag events. |
| dependabot.yml | Weekly | Propose updates for GitHub Actions and Python dependencies under tools/models. |

## Runner policy

- Pull-request CI uses GitHub-hosted ubuntu-latest runners, even when MOLI_RUNNER is set. This avoids executing untrusted pull-request code on a persistent self-hosted machine.
- Push and scheduled engine CI may use the repository variable MOLI_RUNNER; leave it unset to use ubuntu-latest.
- CodeQL and release packaging use GitHub-hosted ubuntu-latest runners.
- A self-hosted runner must be registered, online, and have the configured labels before setting MOLI_RUNNER.

## Release procedure

1. Confirm the main branch has passing engine and security checks.
2. Create and push a version tag such as v0.1.0.
3. The release workflow builds and tests the Linux package, publishes the archive and SHA256SUMS to a GitHub Release.
4. Review the release assets and verify the checksum before distribution.

A manual release-workflow dispatch builds an artifact only; it does not publish a release unless the run is triggered by a version tag.

## Security and scope

- Workflows use minimal job permissions and pin third-party actions to full commit SHAs.
- Release publication requires contents: write; ordinary CI uses contents: read.
- Granite ONNX export is intentionally not run for every pull request.
- No deployment workflow is configured because the repository currently has no declared deployment host, environment, or deployment credentials. Add deployment only after those targets and approvals are defined.
- CodeQL results require GitHub code-scanning support for the repository/account. A queued job is not evidence that analysis completed.
