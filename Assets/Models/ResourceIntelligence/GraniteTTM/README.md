# IBM Granite Time-Series TTM

**Role:** multivariate time-series forecasting for resource telemetry.

**Upstream:** IBM Granite TTM R2 model family  
**Model card:** https://huggingface.co/ibm-granite/granite-timeseries-ttm-r2  
**License:** verify and retain the exact license and notices supplied by the selected upstream checkpoint before redistribution.

## Upload locations

- Required runtime artifact: `model.onnx`
- Optional upstream/source checkpoint: `source/model.safetensors`
- Required provenance: this README plus the upstream model card/license notices.

Upload the ONNX export as `Assets/Models/ResourceIntelligence/GraniteTTM/model.onnx`. The original Safetensors checkpoint is not directly loadable by ONNX Runtime; keep it only if needed for reproducible export or fine-tuning.

## Export and runtime contract

Record the exact upstream revision, model configuration, ONNX opset, exporter versions, input/output tensor names and shapes, context length, forecast horizon, sampling interval, feature order, units, normalization and SHA-256 checksum here when the artifact is uploaded.

The model forecasts time-series values; it does not itself choose workers, allocate memory or enforce resource limits. MOLI must validate the forecast against actual device telemetry and pass it to the C++ policy layer as advisory data.

Do not activate until ONNX Runtime loads it and golden-vector tests pass on Android and desktop/Linux.
