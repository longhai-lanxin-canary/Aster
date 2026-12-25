# ADR-010: Layered Open-Source Licensing Strategy

- **Status**: Proposed (landed with repository initialisation)
- **Date**: 2026-12-23

## Context

The project follows an "open-source core + value-added services" route and must satisfy three goals
simultaneously: improvements flow back to the community, legitimate embedding in commercial products
is allowed, and a single license does not block ecosystem partnerships.

## Decision

| Component | License | Rationale |
|---|---|---|
| Core library `libaster` and format adaptation layer | **MPL-2.0** | File-level copyleft: improvements must flow back without infecting users' closed-source products; simpler than LGPL and easier to commercialise than GPL |
| Application layer (Shell / Writer / Calc / Impress UI) | **Apache-2.0** | Maximises integration and redistribution |
| Documentation / Fidelity Matrix | **CC-BY-4.0** | Corpus and matrix can be used by anyone for verification |
| Test data / corpus | **MIT** | Easy for third parties to reuse directly |

## Rejected Alternatives

| Alternative | Reason for Rejection |
|---|---|
| GPLv3 / AGPLv3 | Too viral, obstructs embeddability (P3) and commercial integration |
| All MIT | Allows improvements to be closed, conflicting with the long-term open-core goal |
| Dual-track (open source + commercial licence) | High governance and legal cost with unclear early-stage benefit |

## Compliance Notes

- Every third-party dependency must be checked individually; avoid commercial libraries such as
  Aspose / Spire and components with license-change risk (e.g. HyperFormula 4.0.0 turned proprietary)
- Entry into domestic-government / enterprise procurement lists additionally requires domestic OS
  compatibility certification — an ecosystem task rather than a licensing issue
