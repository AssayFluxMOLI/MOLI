# Module Catalogue

This catalogue describes target capabilities, not implemented features.

## AI Core
Capability Registry, Model Registry, Model Manager, Task Scheduler, Resource Manager, Cancellation, Event System, Cache Manager, Hardware Discovery and Integrity Validator.

## Media foundation
Media Probe, Frame Decoder, Audio Decoder, Frame Processor, Media Encoder and Render Pipeline. FFmpeg is the primary media candidate; OpenCV supports selected image operations.

## Vision Intelligence
Scene/shot detection, object/person detection, face landmarks, pose, semantic/instance segmentation, OCR, visual embeddings, composition, blur/exposure analysis, similarity search and visual quality.

OpenCV supports classical operations; neural capabilities need separately selected and evaluated models.

## Motion Intelligence
Object/point tracking, optical flow, camera-motion estimation, stabilization analysis, smart reframing, motion-vector analysis, action recognition and temporal consistency.

## Audio Intelligence
Speech transcription, language identification, voice activity, silence/filler detection, diarization, sound events, beat/tempo, audio quality, denoising, separation and loudness analysis.

whisper.cpp provides speech recognition only; other functions need dedicated DSP algorithms or models.

## Editing Intelligence
Highlight ranking, cut-point prediction, clip selection, shot sequencing, pacing, beat sync, continuity checks, storyboard, timeline planning and edit-quality evaluation.

## Creative Intelligence
Colour analysis/grading recommendations, LUT recommendation, enhancement, denoising, super-resolution, inpainting, style analysis and optional generative tools.

## AI Director
Intent parsing, context, task decomposition, tool selection, workflow coordination, edit-plan generation, plan validation, explanation and user preference management.

## Model Factory
Dataset provenance, annotation, cleaning, deduplication, augmentation, training, fine-tuning, experiment tracking, checkpoints, evaluation, quantization, conversion, packaging and release approval.
