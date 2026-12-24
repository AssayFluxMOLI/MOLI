# LightGBM Resource Models

**Role:** compact tabular prediction for job resource estimation and worker scheduling.

**Upstream:** https://github.com/microsoft/LightGBM  
**Documentation:** https://lightgbm.readthedocs.io/  
**License:** LightGBM is MIT-licensed; retain the upstream license and record the training dataset provenance and model-specific terms.

## Upload locations

Deployable ONNX artifacts belong here:

- `resource_estimator.onnx` — estimate peak RAM, CPU demand, duration and temporary storage for a job.
- `worker_selector.onnx` — rank or classify eligible workers for a job.
- `queue_ranker.onnx` — optional queue-priority score.

Only upload the artifacts that have actually been trained and validated. If starting with one multi-output model, document its exact outputs instead of creating empty placeholder models.

Optional native LightGBM source models may be stored under `source/` (for example, `resource_estimator.txt`) for retraining and reproducible export. ONNX Runtime cannot load LightGBM text, pickle or joblib files directly.

## ONNX export requirements

Export using a compatible LightGBM-to-ONNX converter (for example, onnxmltools) and validate converter/operator support against MOLI's ONNX Runtime build. Record converter versions, ONNX opset, input feature names and order, tensor types/shapes, categorical-feature handling, missing-value behavior, output semantics and SHA-256 checksums.

## Safety

The model may estimate or rank only among workers already allowed by deterministic C++ policy. It must never grant permissions, exceed memory budgets, override admission control, or bypass cancellation. Reject invalid outputs and fall back to the deterministic scheduler.
