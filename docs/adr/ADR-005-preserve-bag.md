# ADR-005: Preserve Bag Tri-State Fidelity Mechanism

- **Status**: Proposed (first hypothesis to falsify in Phase 1)
- **Date**: 2026-12-23
- **Related**: ADR-002 (UDM), ADR-011 (compatibility validation)

## Context

Office formats are far more complex than any team can fully model. OOXML contains a vast number of
valid but rare constructs, vendor extensions, custom XML, and legacy compatibility attributes. If a
parser keeps only what it understands, a user opening — without editing — and saving a Word document
silently loses content, which is unacceptable for an offline office suite.

## Decision

Introduce the **Preserve Bag** and a tri-state node model:

1. **Modelled**: constructs accurately representable in the UDM → structured parse, editable, structured write
2. **Preserved**: constructs that cannot be modelled → original bytes plus their anchor in the UDM tree,
   read-only, written back verbatim
3. **Dropped**: confirmed safe to discard → must be explicitly registered in the Fidelity Matrix;
   silent drops are forbidden in code

Code-level enforcement: calling `set_property()` on a `NodeState::Preserved` node returns
`ErrorCode::PreservedOnly` (`src/model`).

## Rationale

- Converts "compatibility" from "enumerate every format feature" into a **measurable byte-fidelity rate**
- Makes the capability boundary fully transparent to users and reviewers (public Fidelity Matrix)
- Unmodelled constructs do not block release: preserve first, then promote to Modelled incrementally

## Rejected Alternatives

| Alternative | Reason for Rejection |
|---|---|
| Model all of OOXML | Unbounded engineering effort; third-party extensions cannot be enumerated |
| Keep only modellable parts | Silent data loss, violating the trust baseline of an offline document tool |
| Store the entire original file plus a delta | Deltas cannot be reliably replayed after editing, and cross-application collaboration breaks |

## Consequences and Risks

**Biggest risk**: this is the most critical unverified technical assumption in the whole project. If
open — unchanged — save cannot achieve > 95% byte-identical `document.xml`, the entire architecture
must be redrawn.

**Mitigation**: before writing the first line of business code, run round-trip experiments on 100 real
documents to falsify or confirm the assumption. See [docs/roadmap.md](../roadmap.md), Phase 1.
