# Golden Files

This directory holds page-by-page pixel baselines, line-box bboxes, and pagination results generated
by comparison against real Word / LibreOffice. They are not tracked by Git (large binaries, managed
separately).

## Comparison Rules

- **Real Word (COM automation)**: identical page count, per-page pixel diff < 0.05%
- **LibreOffice as independent referee**: per-line bbox difference < 2%; the pixel ratchet only tightens, never loosens
- Any divergence must be attributed to a specific entry in the [Fidelity Matrix](../../docs/fidelity-matrix.md)

## Commands

The baseline generation and diff tooling (`tools/compatcheck`) will land in Phase 1 alongside the
format core.
