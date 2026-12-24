"""Input contract for Granite TTM-R2 telemetry channel names."""
from __future__ import annotations

import re

_FEATURE = re.compile(r"[A-Za-z][A-Za-z0-9_.-]{0,63}\Z")
_MAX_FEATURES = 64
_MAX_INPUT_BYTES = 4096
MOLI_MEMORY_FEATURES = ["total_bytes", "available_bytes", "process_bytes"]


def parse_feature_names(raw: str) -> list[str]:
    """Parse stable channel identifiers; reject ambiguous or unsafe names."""
    if not isinstance(raw, str) or not raw or len(raw.encode("utf-8")) > _MAX_INPUT_BYTES:
        raise ValueError("--feature-names must be a non-empty string of at most 4096 UTF-8 bytes")
    features = [part.strip() for part in raw.split(",")]
    if not features or any(not item for item in features):
        raise ValueError("--feature-names contains an empty channel")
    if len(features) > _MAX_FEATURES:
        raise ValueError(f"Granite TTM-R2 supports at most {_MAX_FEATURES} configured channels")
    if len(set(features)) != len(features):
        raise ValueError("--feature-names must contain unique channel names")
    invalid = [item for item in features if _FEATURE.fullmatch(item) is None]
    if invalid:
        raise ValueError(
            "channel names must start with a letter and contain only letters, digits, '.', '_' or '-' "
            "(maximum 64 characters)"
        )
    return features


def parse_moli_memory_features(raw: str) -> list[str]:
    """Require the exact ordered telemetry fields exposed by MemorySnapshot."""
    features = parse_feature_names(raw)
    if features != MOLI_MEMORY_FEATURES:
        raise ValueError(
            "MOLI Granite requires the exact MemorySnapshot feature order: "
            + ",".join(MOLI_MEMORY_FEATURES)
        )
    return features
