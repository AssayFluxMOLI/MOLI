# Third-party dependency catalogue

This directory contains mirrored upstream source trees, grouped by their primary engineering responsibility. These are source mirrors, not a claim that every project is compiled, linked, packaged, or active at runtime. Production integration is controlled by MOLI's CMake targets and platform build configuration.

## Categories

| Directory | Projects | Primary responsibility |
|---|---|---|
| `AI/Compute` | GGML | Tensor and low-level AI compute |
| `AI/Inference` | llama.cpp, ONNXRuntime | Local language-model and ONNX inference runtimes |
| `AI/Language` | SentencePiece | Text tokenization |
| `AI/Pipelines` | MediaPipe | Composable multimedia and ML pipelines |
| `AI/Search` | FAISS | Vector similarity search |
| `AI/Speech` | whisper.cpp | Speech recognition |
| `AI/Workers` | RealESRGAN, RIFE, SAM2 | Optional enhancement, interpolation, and segmentation workers |
| `Audio/Processing` | RNNoise | Audio denoising |
| `Core/Diagnostics` | spdlog | Logging |
| `Core/Serialization` | FlatBuffers, nlohmann-json | Data serialization and JSON |
| `Core/Utilities` | fmt | Formatting utilities |
| `Developer/Benchmarking` | GoogleBenchmark | Development-time performance measurement |
| `Developer/CLI` | CLI11 | Command-line argument parsing |
| `Developer/Testing` | GoogleTest | Development-time unit testing |
| `Execution` | Taskflow | Task graphs and parallel execution |
| `Media/Codecs` | FFmpeg | Media decode, encode, filtering, and muxing |
| `Media/GPUProcessing` | libplacebo | GPU-oriented video processing and color/shader operations |
| `Performance/CPUAcceleration` | XNNPACK | Optimized neural-network CPU kernels |
| `Timeline` | OpenTimelineIO | Timeline representation and interchange |
| `Vision/3D` | Open3D | 3D data processing |
| `Vision/ComputerVision` | OpenCV | Image processing and computer vision |

## Integration rules

- Keep development-only projects out of production application packages unless a specific runtime feature requires them.
- Build native libraries separately for each supported target ABI and platform; source code alone is not an Android runtime binary.
- Keep model weights and model assets under `Assets/Models`, not in this source dependency catalogue.
- Preserve each upstream project's own license and notices. Review transitive licenses before shipping.
- Do not infer runtime availability from the presence of a mirrored source tree.

## Upstream audit scope

The repository CI structural audit checks that the expected catalogue project directories exist and emits a machine-readable report. The default CI invocation is report-only so an incomplete source mirror is recorded without being confused with a C++ build failure; release qualification should invoke `python3 tools/audit_upstream.py --root third_party --output upstream-audit.json --strict`. A successful strict result such as 25/25 directories present is a catalogue-integrity check only. It is **not** a source-level security audit, vulnerability scan, provenance verification, build test, ABI compatibility test, or licence-compliance opinion.

Before enabling or shipping an upstream project:

1. Identify the exact upstream repository, pinned revision, and local modifications.
2. Review its build scripts and transitive dependencies in the intended build environment.
3. Check current advisories and supported release status for the pinned revision.
4. Review licence obligations for static/dynamic linking, redistribution, patents, and bundled assets.
5. Build and test only the components actually enabled by the product configuration.
6. Record the review date, revision, patches, test evidence, and approval for the release.

Do not interpret the catalogue's 25 project entries as 25 active runtime dependencies.
