# ADR-003: Unified Cross-Platform Font Stack

- **Status**: Proposed (interface landed, real backend pending)
- **Date**: 2026-12-23

## Context

If Windows uses DirectWrite, macOS uses CoreText, and Linux uses Pango for shaping, the same document
produces different glyph advances and line-break positions on each platform — the classic "12 pages on
Windows, 13 on macOS" failure. For an offline document suite whose core selling point is determinism,
this is a fundamental defect.

## Decision

Use **HarfBuzz (text shaping) + ICU (BiDi / line breaking / word segmentation / formatting) +
FreeType (glyph outlines)** uniformly across all three platforms, wrapped behind
`aster::font::IFontStack` (`src/font`). Direct calls to native platform layout APIs are forbidden on
every platform.

## Rationale

- Identical input yields bit-identical glyph outlines and advances across all three platforms, verifiable by automated assertions
- All three libraries are mature open-source components (MIT / Unicode License / FTL-GPL dual license) with manageable licensing
- Screen, print, and PDF pipelines share one set of metrics

## Rejected Alternatives

| Alternative | Reason for Rejection |
|---|---|
| Native platform layout APIs | Breaks cross-platform determinism and requires maintaining three sets of layout semantics |
| Embedding font files only | Identical fonts do not imply identical shaping engines; line breaks would still diverge |

## Consequences

Font discovery, matching, fallback, and embedding must be managed for each platform (three implementations),
but this is a bounded one-time cost in exchange for global determinism.
