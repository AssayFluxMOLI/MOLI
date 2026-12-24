# MOLI Assets

This directory contains first-party assets used by the MOLI media editor and its host
application. Keep source assets organized by purpose and retain provenance and licence
information for every third-party item.

## Layout

- `Branding/` — approved MOLI and AssayFlux marks, lockups and brand exports.
- `Icons/` — application, toolbar, worker and file-type icons.
- `Images/` — interface illustrations, thumbnails and sample stills.
- `Fonts/` — fonts and their licence/redistribution notices.
- `Presets/` — reusable editing, export, color and audio presets.
- `Models/` — versioned machine-learning artifacts and model provenance; see `Models/README.md`.

## Asset rules

1. Prefer editable source files alongside optimized runtime exports.
2. Use descriptive, stable filenames; avoid committing generated caches or build output.
3. Record origin, author, licence, attribution and any modification for externally sourced
   assets in a neighbouring `ASSET_LICENSES.md`.
4. Do not add user media, private project footage, credentials, or copyrighted material
   without documented permission.
5. Keep large media fixtures in test tooling or release storage rather than this directory.
6. Deployable ML models must use the documented ONNX Runtime artifact format and include
   preprocessing metadata, provenance and checksums.
