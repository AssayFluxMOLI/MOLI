#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)"
cd "$ROOT"
PYTHON="${PYTHON:-python3}"

"$PYTHON" - <<'PY'
import sys
if sys.version_info < (3, 11):
    raise SystemExit("Granite export requires Python 3.11 or newer")
PY

"$PYTHON" -m pip install --upgrade pip
"$PYTHON" -m pip install torch==2.10.0 --index-url https://download.pytorch.org/whl/cpu
"$PYTHON" -m pip install -r tools/models/requirements-granite-onnx.txt
"$PYTHON" -m unittest discover -s tools/models -p 'test_*.py' -v
"$PYTHON" tools/models/export_granite_ttm.py \
  --feature-names "total_bytes,available_bytes,process_bytes"
sha256sum \
  Assets/Models/GraniteTTM/model.onnx \
  Assets/Models/GraniteTTM/model.onnx.manifest.json \
  > Assets/Models/GraniteTTM/SHA256SUMS
echo "Granite TTM-R2 ONNX export and validation completed."
