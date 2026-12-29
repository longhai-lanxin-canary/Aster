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
| ADR-013 | Scoped offline guarantee for local-only sync (narrows ADR-009) | Proposed | [ADR-013](ADR-013-offline-scope.md) |
| ADR-014 | LocalSend-style LAN mTLS protocol baseline + Bluetooth OOB bootstrap (Wi-Fi Direct optional) | Proposed | [ADR-014](ADR-014-local-transport-ladder.md) |
| ADR-015 | Content-addressed, fidelity-preserving document sync | Proposed | [ADR-015](ADR-015-content-addressed-sync.md) |
| ADR-016 | Device pairing, identity, and preference conflict resolution | Proposed | [ADR-016](ADR-016-pairing-and-conflicts.md) |
| ADR-017 | Platform-native TLS and OS keystore for the SYNC process (closes Q9, amends ADR-014 U1) | Accepted | [ADR-017](ADR-017-platform-native-tls-and-keystore.md) |

## Design Documents

- [Offline P2P Sync Architecture](../architecture/offline-p2p-sync-design.md) — full design for **cross-platform unified** cross-device document and preference sync, inspired by [LocalSend Protocol v2.2](https://github.com/localsend/protocol); defines the uniformity contract U1–U4, a LocalSend-style LAN REST/mTLS baseline with Bluetooth OOB bootstrap, CAS chunk-level delta, and the six-pair acceptance matrix. The four ADRs above are the decision records for that design. **All four are still proposals awaiting approval**, but the implementation has progressed: the S1 trust/session data layer, S2 preferences database, CAS payload layer, receiving sync library, S3 LAN bearer (manifest transfer + resume + fidelity closed loop) and S4 interface whitelist / discovery / bounded UDP multicast have all landed in `aster-sync` (SYNC class), while CORE targets keep zero network symbols. Certificates / mTLS and Bluetooth OOB are the remaining gates — see [Q9](#open-decisions-need-an-adr) and the [LAN bearer notes](../architecture/lan-transport-skeleton.md).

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
| Q9 | S1 certificate / keystore dependency for mTLS (blocks ADR-014/016 approval) | Vendored OpenSSL 3.x (Apache-2.0) / platform TLS + OS keystore per OS / in-tree minimal ECDSA P-256 + TLS 1.3 profile | **No decision yet — owner sign-off required**: affects the "all dependencies vendored" exit criterion ([dependencies.md](../dependencies.md)), ADR-010 licensing, the U1 "one mTLS profile" contract and the current placeholder identity in `trust.db` |

Full rationale in the [main plan](../architecture/aster-architecture-plan.md) *(Chinese archive)* and
[tech-stack workload comparison](../decisions/tech-stack-workload-comparison.md) *(Chinese archive)*.
