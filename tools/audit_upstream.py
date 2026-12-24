#!/usr/bin/env python3
"""Read-only structural audit for MOLI's 25 vendored upstream projects.

This deliberately does not execute upstream build scripts. Upstream projects are
heterogeneous and may contain arbitrary build-time code; compilation is handled
only by explicitly configured, reviewed CI jobs.
"""
from __future__ import annotations

import argparse
import json
import os
from pathlib import Path

PROJECTS = [
    "AI/Compute/GGML",
    "AI/Inference/ONNXRuntime", "AI/Inference/llama.cpp",
    "AI/Language/SentencePiece", "AI/Pipelines/MediaPipe",
    "AI/Search/FAISS", "AI/Speech/whisper.cpp",
    "AI/Workers/RealESRGAN", "AI/Workers/RIFE", "AI/Workers/SAM2",
    "Audio/Processing/RNNoise",
    "Core/Diagnostics/spdlog",
    "Core/Serialization/FlatBuffers", "Core/Serialization/nlohmann-json",
    "Core/Utilities/fmt",
    "Developer/Benchmarking/GoogleBenchmark",
    "Developer/CLI/CLI11", "Developer/Testing/GoogleTest",
    "Execution/Taskflow",
    "Media/Codecs/FFmpeg", "Media/GPUProcessing/libplacebo",
    "Performance/CPUAcceleration/XNNPACK",
    "Timeline/OpenTimelineIO",
    "Vision/3D/Open3D", "Vision/ComputerVision/OpenCV",
]
BUILD_MARKERS = {
    "CMakeLists.txt", "Makefile", "meson.build", "BUILD", "BUILD.bazel",
    "WORKSPACE", "configure", "Cargo.toml", "package.json", "pyproject.toml",
    "setup.py", "build.gradle", "pom.xml",
}
SOURCE_SUFFIXES = {
    ".c", ".cc", ".cpp", ".cxx", ".h", ".hh", ".hpp", ".hxx",
    ".cu", ".cuh", ".m", ".mm", ".rs", ".py", ".java", ".kt",
}
TEXT_SUFFIXES = SOURCE_SUFFIXES | {
    ".cmake", ".txt", ".md", ".json", ".yml", ".yaml", ".toml",
    ".sh", ".bat", ".ps1", ".xml", ".gradle", ".bazel",
}
CONFLICT_START = b"<<<<<<< "
CONFLICT_END = b">>>>>>> "


def audit_project(root: Path, name: str) -> dict:
    directory = root / name
    result = {
        "project": name, "exists": directory.is_dir(), "file_count": 0,
        "source_file_count": 0, "build_markers": [], "warnings": [],
        "conflict_markers": [], "private_key_files": [],
    }
    if not directory.is_dir():
        result["warnings"].append("Project directory is missing")
        return result

    for current, dirs, files in os.walk(directory):
        dirs[:] = [d for d in dirs if d not in {".git", ".cache", "__pycache__"}]
        for filename in files:
            path = Path(current) / filename
            rel = path.relative_to(directory).as_posix()
            result["file_count"] += 1
            if filename in BUILD_MARKERS:
                result["build_markers"].append(rel)
            if path.suffix.lower() in SOURCE_SUFFIXES:
                result["source_file_count"] += 1
            try:
                if path.stat().st_size > 2_000_000 or path.suffix.lower() not in TEXT_SUFFIXES:
                    continue
                data = path.read_bytes()
            except (OSError, PermissionError):
                result["warnings"].append(f"Unreadable file: {rel}")
                continue
            if CONFLICT_START in data or CONFLICT_END in data:
                result["conflict_markers"].append(rel)
            if b"-----BEGIN PRIVATE KEY-----" in data or b"-----BEGIN RSA PRIVATE KEY-----" in data:
                result["private_key_files"].append(rel)

    if result["file_count"] == 0:
        result["warnings"].append("Project directory contains no files")
    if result["source_file_count"] == 0:
        result["warnings"].append("No recognized source files found")
    if not result["build_markers"]:
        result["warnings"].append("No recognized build-system entrypoint found")
    if result["conflict_markers"]:
        result["warnings"].append("Possible unresolved merge-conflict markers")
    if result["private_key_files"]:
        result["warnings"].append("Private-key material pattern detected; inspect immediately")
    result["build_markers"].sort()
    result["conflict_markers"].sort()
    result["private_key_files"].sort()
    return result


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--root", type=Path, default=Path("third_party"))
    parser.add_argument("--output", type=Path, default=Path("upstream-audit.json"))
    parser.add_argument(
        "--strict", action="store_true",
        help="Return a failing exit code when any catalogued upstream project is missing.",
    )
    args = parser.parse_args()

    reports = [audit_project(args.root, name) for name in PROJECTS]
    missing = [r["project"] for r in reports if not r["exists"]]
    warnings = sum(len(r["warnings"]) for r in reports)
    report = {
        "schema_version": 1,
        "audit_type": "read-only-structural",
        "project_count": len(reports),
        "present_count": len(reports) - len(missing),
        "missing_projects": missing,
        "warning_count": warnings,
        "projects": reports,
        "limitations": [
            "This scan does not prove source correctness or security.",
            "It does not execute untrusted upstream build scripts.",
            "Each upstream project needs its own reviewed build and test configuration.",
        ],
    }
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(f"Upstream structural audit: {report['present_count']}/{len(reports)} project directories present")
    print(f"Warnings: {warnings}; missing projects: {len(missing)}")
    print(f"Detailed report: {args.output}")
    # Missing upstream mirrors are important audit findings, but they should not
    # masquerade as engine build/test failures in the default CI report job. Release
    # qualification can opt into a hard gate with --strict.
    return 1 if args.strict and missing else 0


if __name__ == "__main__":
    raise SystemExit(main())
