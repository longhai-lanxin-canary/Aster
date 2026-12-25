# Architecture Decision Records (ADRs)

Each ADR captures one architecture-shaping decision: **Context → Decision → Rationale → Rejected Alternatives → Consequences**.
Accepted decisions are not overturned casually; changing one requires a new ADR marked `supersedes`.

## Proposed Core ADRs

| ID | Topic | Status | Document |
|---|---|---|---|
| ADR-001 | Qt 6.12 LTS, Widgets-first with Quick as needed | Proposed | See main plan §5.1 *(Chinese archive)* |
| ADR-002 | Unified Document Model (UDM) and the boundary of app-specific specialisations | Proposed | See main plan §3 *(Chinese archive)* |
| ADR-003 | Cross-platform unified font stack (HarfBuzz + ICU + FreeType) | Proposed | [ADR-003](ADR-003-unified-font-stack.md) |
| ADR-004 | Three-stage layout engine and incremental invalidation strategy | Proposed | See main plan §4 *(Chinese archive)* |
| ADR-005 | Preserve Bag tri-state fidelity mechanism | Proposed | [ADR-005](ADR-005-preserve-bag.md) |
| ADR-006 | Native `.kdoc` format using ZIP + CBOR binary | Proposed | See main plan §3.6 *(Chinese archive)* |
| ADR-007 | Formula engine follows Excel behaviour rather than mathematical semantics | Proposed | [ADR-007](ADR-007-excel-semantics.md) |
| ADR-008 | Multi-process (document worker) isolation model and IPC protocol | Proposed | See main plan §5.4 *(Chinese archive)* |
| ADR-009 | Build-time and runtime enforcement of offline guarantees | Proposed | [ADR-009](ADR-009-offline-by-construction.md) |
| ADR-010 | Open-source licensing: MPL-2.0 for core libraries (file-level copyleft) | Proposed | [ADR-010](ADR-010-licensing.md) |
| ADR-011 | Independent referees and ratchet thresholds for compatibility validation | Proposed | See main plan §6 *(Chinese archive)* |
| ADR-012 | Scripting engine selection (Lua 5.4 vs QuickJS) | Pending | See Q1 below |

## Open Decisions (Need an ADR)

| # | Topic | Options | Recommendation |
|---|---|---|---|
| Q1 | Scripting engine | Lua 5.4 / QuickJS / both | **Lua 5.4 first** (small footprint, stable C API, easy embedding) |
| Q2 | Chart engine | Qt Graphs / custom QPainter | **Custom** (must render identically in Writer / Impress / PDF) |
| Q3 | PDF import backend | Qt PDF / PDFium | **PDFium** (BSD, more accurate text layer), LGPL compatibility to be assessed; Qt PDF (LGPL) is the safer fallback |
| Q4 | Native format encoding | CBOR / Protobuf / custom binary | **CBOR** (self-describing, easy to debug, cross-language friendly) |
| Q5 | Collaboration approach | Custom CRDT / Yjs-compatible format | **Yjs-compatible format** (reuse a mature implementation) |
| Q6 | Legacy format converter | Bundle LibreOffice / detect system install / drop | **Optional detection + guided install**, no bundling |
| Q7 | Graphics context | QPainter / Skia / custom | **QPainter** (deep Qt UI integration, shared by PDF and screen) |
| Q8 | Field evaluation timing | On open / on demand / before print | **On demand + forced refresh before print** (matches Word behaviour) |

Full rationale in the [main plan](../architecture/aster-architecture-plan.md) *(Chinese archive)* and
[tech-stack workload comparison](../decisions/tech-stack-workload-comparison.md) *(Chinese archive)*.
