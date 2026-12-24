# Worker process isolation

MOLI's process runner provides allowlisted absolute executables, no shell, a minimal environment, cancellation, timeout, and bounded captured stdout/stderr. Those controls do not impose hard CPU, RAM, swap, process-count, file-descriptor, or persistent-disk quotas. Apply host-level isolation to the MOLI service so limits are inherited by every worker child process.

## GitHub Actions runner selection

The CI workflows use the repository variable `MOLI_RUNNER` when it is set and otherwise fall back to `ubuntu-latest`. If GitHub-hosted jobs continue to fail before runner assignment, register a dedicated Linux x64 self-hosted runner in the repository and set **Settings → Secrets and variables → Actions → Variables → New repository variable** to `MOLI_RUNNER=self-hosted`. The runner must have CMake, a C++20 compiler, FFmpeg, Python 3.11, network access for dependency installation, and enough disk for the PyTorch/ONNX export toolchain.

Use an isolated, preferably ephemeral runner dedicated to this repository. Do not run untrusted pull-request code on a persistent host with production credentials or broad filesystem access. A repository variable only selects a runner; it does not provision or register one. The hosted-runner failures observed in this project have `runner_id=0`, no steps and no logs, so code changes cannot repair that account/repository runner availability issue.

## systemd deployment

The file deploy/systemd/moli-worker-hardening.conf is a starting-point drop-in. Install it under the actual worker unit's .service.d directory, then run systemctl daemon-reload and restart the service. Adjust CPU and memory values to the host and model footprint; do not use the sample 4 GiB memory limit blindly.

The drop-in applies a per-process file-size ceiling (`LimitFSIZE=2G`) in addition to cgroup CPU/RAM/process/descriptor controls. This is a single-file limit, not a total disk quota. It intentionally does not impose a service lifetime cutoff; per-job deadlines remain the process runner's timeout and the host job supervisor's responsibility.\n\nThe drop-in restricts network address families to Unix sockets. If a configured worker genuinely needs network access, explicitly add only the required address families and enforce outbound destinations separately. Configure the actual state, model, input and output paths in the service unit with narrowly scoped ReadWritePaths; keep the rest of the filesystem read-only.

For persistent output directories, enforce a filesystem/project quota on the host volume. A process-level output-file size check is only a publication guard and cannot prevent a backend from exhausting temporary or persistent disk while it is running. Put temporary/staging directories on a size-limited filesystem or quota-controlled volume. Monitor free space and fail admission before starting jobs when the volume is below its reserved free-space threshold.

## Runtime requirements

- Run MOLI under a dedicated unprivileged service account.
- Keep the model directory read-only; allow writes only to explicit staging and artifact roots.
- Use a dedicated quota-controlled filesystem for staging and outputs.
- Keep CPU, memory, swap, process, descriptor, and wall-clock limits enabled.
- Keep network disabled for local media/forecast workers unless a documented backend needs it.
- Treat cgroup limits as the final enforcement boundary; engine memory estimates are admission hints only.
- Validate limits on the deployment host by running a deliberately over-budget test worker and confirming the kernel/systemd cgroup constrains it.

This is an operator deployment profile, not an automatically active sandbox. MOLI cannot claim these limits until the service is installed with the drop-in and the host has been tested.
