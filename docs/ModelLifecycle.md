# Model Lifecycle and Training

## Ownership strategy
1. Integrate legally reusable pretrained models behind adapters.
2. Establish datasets and evaluation baselines.
3. Fine-tune selected models for editing tasks.
4. Train original specialised models where data and evaluation justify them.
5. Replace external models only after objective acceptance tests.

Source-code, architecture, pretrained weights, datasets, tokenizer/voice assets and other bundled resources can have different licences.

## Model manifest
Each model must record:
- unique ID, semantic version and capabilities
- architecture, format and input/output tensor schema
- upstream source and exact revision, if applicable
- weight origin and licence identifier
- dataset provenance and restrictions
- SHA-256 checksum
- runtime/operator requirements and memory profile
- supported OS, ABI and device profiles
- quantization details
- evaluation dataset/version and metrics
- limitations and release approval status

## Lifecycle
```text
Provenance review -> intake -> integrity/licence checks
 -> compatibility -> benchmark/evaluation
 -> approval and signed manifest -> install/load/execute
 -> monitor -> rollback or retire
```

## Training
Python/PyTorch may be used offline for research and training. Production mobile inference remains native.

Pipeline: rights review, annotation, quality control, deduplication, split management, reproducible experiments, checkpoint retention, held-out evaluation, conversion, quantization, device profiling and release approval.

## First proprietary model candidates
1. Scene/shot classification.
2. Cut-point suitability ranking.
3. Highlight candidate ranking.
4. Smart crop trajectory prediction.

Select the first model only after confirming lawful data availability and a measurable benchmark.

## Privacy
Do not use users' footage, transcripts, faces, voices or project metadata for training by default. Training contribution requires clear consent, documented purpose, retention rules and deletion handling.
