# Architecture Documentation

| Document | Contents |
|---|---|
| [aster-architecture-plan.md](aster-architecture-plan.md) *(Chinese archive)* | Full architecture plan (14 chapters + 12 ADRs + source tree), the main design-review document |
| [../roadmap.md](../roadmap.md) | Six-phase exit-criteria roadmap |
| [../fidelity-matrix.md](../fidelity-matrix.md) | Format fidelity matrix and tri-state conventions |
| [../performance-baselines.md](../performance-baselines.md) | Performance baselines (target values, not yet measured) and ratchet mechanism |
| [../adr/README.md](../adr/README.md) | Architecture Decision Record (ADR) index |
| [lan-transport-skeleton.md](lan-transport-skeleton.md) | S3 LAN transport bearer implementation notes and open items |
| [../decisions/tech-stack-workload-comparison.md](../decisions/tech-stack-workload-comparison.md) *(Chinese archive)* | Workload comparison across six language stacks and partial-replacement analysis |

## Architecture in One Sentence

**Six layers with strictly downward dependencies plus a format adaptation layer spanning the bottom**,
centred on the Unified Document Model (UDM), with Preserve Bag tri-state fidelity as the lifeline of
compatibility and "offline by construction" as a hard constraint across the entire pipeline.

## Mapping This Repository to the Full Plan

**Phase 0 · Foundation** in the main plan corresponds to the current repository state. Delivered:

- ✅ CMake layered project skeleton (10 module targets + optional Qt6 shell)
- ✅ Interfaces and minimal compilable implementations for `aster_base` / `aster_model` / `aster_format` / `aster_formula` / `aster_layout` / `aster_render` / `aster_edit` / `aster_font` / `aster_platform`
- ✅ Preserve Bag tri-state fidelity carrier and read-only enforcement for `Preserved` nodes
- ✅ Minimal Excel 1900 date system (including the 1900-02-29 compatibility bug), 15 significant digits, and error propagation
- ✅ Headless CLI `asterc` (`opc-inspect` / `opc-roundtrip` / `docx-import` / `docx-roundtrip` / `docx-set-text` / `docx-insert-run` / `docx-erase-run` / `docx-set-run-style` / `docx-insert-paragraph` / `docx-erase-paragraph` / `docx-table-edit`), 899 unit-test assertions, offline symbol audit, and `unshare -n` CI
- ✅ Vendored miniz 2.2.0 (MIT), real C++ OPC/ZIP unpack and repack, and the `tools/compatcheck` round-trip fidelity framework
- ✅ XML byte-span scanner and UDM v1 conservative docx importer: whitelisted paragraphs/runs and table trees (`Table → TableRow → TableCell → Paragraph`) are `Modelled`; unknown elements demote the entire top-level element to read-only `Preserved` with original bytes in the Preserve Bag; spans cover 100% of original bytes and `Dropped` is always 0
- ✅ Incremental re-serializer `DocxEditor`: using `(xml:para-index, xml:run-index)` composite anchors, every change regenerates the complete patch list from original bytes and the current UDM subtree — text replacement, Run style property updates, and Run insertion/deletion — marking only the target span dirty and writing all other bytes and OPC parts back verbatim; unsupported operations and Preserved edits are explicitly rejected and rolled back
- ✅ `w:sectPr` section properties modelled as `Section` nodes (page size / margins / columns / header-footer references), with references resolved to real OPC part names via `.rels`
- ✅ **Multi-part span anchoring**: referenced parts with `w:hdr` / `w:ftr` root containers produce `HeaderFooter` subtrees and independent spans, editable individually; all other parts are registered as `<name>#whole` opaque anchors, giving Preserve Bag coverage of 100% of decompressed package bytes
- ✅ **Paragraph-level structural editing**: insertion uses a zero-length synthetic span (`begin == end`, bytes from `patched_bytes`), deletion writes an empty patch on the original span; inserted paragraphs remain editable and removable, with top-level-only scope enforced
- ✅ Third-party dependency manifest in [docs/dependencies.md](../dependencies.md)
- ✅ **Phase 6 / S0 sync foundation**: separate `aster-sync` process (opt-in, still zero sockets), `aster_sync_core` pure-data layer with LocalSend-style protocol DTOs, deterministic JSON codec, SHA-256 (`libaster_base`), 128 KiB CAS chunk index over `OpcPackage`, version vectors / conflict decisions, HLC field-level preference LWW with `device`-scope privacy, `ILinkTransport` + mock, and a scoped egress policy (public DENY / local ALLOW)
- ✅ CORE / SYNC target classification (`build/offline-targets.json`), `egress-check` CI gate, and a deterministic `protocol-vector` with SHA-256 verified against `hashlib` — enforces U1 wire-protocol uniformity across platforms
- ✅ **S1 data layer (zero sockets)**: `TrustStore` with TOFU public-key pinning, one-time 120 s invitations, PIN attempts, mutual confirmation, revocation and a 200-entry nonce LRU; deterministic `SyncSession` (single-session 409, `sha256(session:hash)` chunk tokens, checksum rejection, resume); LocalSend-style HTTP request/response parsing, five REST routes and error responses; `InfoResponse` DTO. CLI adds `trust-check` / `session-check` / `http-check`; `protocol-vector` extended with trust policy, routes and token vector
- ✅ **Transport-independent CAS payload layer**: `aster::sync::bundle` packs an OPC package into a deterministic manifest (`parts[]`, ZIP metadata, per-part chunk hashes, version vector) plus `chunks/<sha256>` entries; `apply_bundle` verifies every chunk and part hash before rebuilding the package. `aster-sync bundle-create` / `bundle-inspect` / `bundle-apply` / `bundle-diff` close the `docx → .asterpack → docx` loop; a one-paragraph edit requires fetching **1 chunk**; no new dependency, no socket
- ✅ **Receiving sync library (S5 data layer)**: `SyncLibrary` persists `.aster-sync/state.json` deterministically, decides adopt / keep-local / conflict-copy / no-change from version vectors, writes `<stem>.aster-conflict-<UTC>-<device>.<ext>` copies without ever overwriting the local file, resolves delete-vs-modify in favour of modification, keeps tombstones for 90 days, and runs the `docx-import` fidelity gate (`Dropped=0`, whole-package coverage) before an atomic temp+rename promotion. CLI: `library-apply` / `library-state` / `library-delete`
- ✅ **Preferences database (S2 data layer)**: `PrefsDatabase` persists `prefs.db` deterministically, applies field-level HLC LWW with tombstone propagation through a deterministic user-scope interchange bundle, never exports or merges `device`-scoped entries, auto-snapshots before each change, prunes snapshots after 30 days and rolls back with fresh `(now, device)` clocks. CLI: `prefs-set` / `prefs-remove` / `prefs-show` / `prefs-export` / `prefs-import` / `prefs-rollback`
- ✅ **S3 LAN bearer (SYNC process only)**: `LanLinkTransport` (first real `ILinkTransport`) and a bounded opt-in receiver drive `info` / `prepare-sync` / `chunk` / `cancel` over local TCP; egress checked before `connect()`, peers checked on `accept()`, deterministic chunk tokens and SHA-256 per chunk. `manifest.json` travels as a CAS block, repeated `prepare-sync` grants only missing chunks (idempotent resume), and `lan-repack` → `bundle-apply` → `docx-import` → `library-apply` closes the fidelity loop in CI with a byte-identical docx. No new dependency; CORE targets keep zero network symbols. Details: [lan-transport-skeleton.md](lan-transport-skeleton.md)
- ✅ **S4 interface whitelist + discovery (SYNC process only)**: `aster::sync::interface_policy` classifies interfaces by name (VPN / container bridge / macOS bridge first) then address range, permits only loopback / private-LAN / link-local, and gates every `listen` through enumeration (`getifaddrs` / `GetAdaptersAddresses`). `lan-interfaces` prints the classification and preferred advertise address; `lan-discover` probes `GET /info` on explicit targets or a `/24`-bounded subnet restricted to a whitelisted interface; `POST /register` accepts metadata-only announcements; `lan-guide` prints the identical routerless hotspot text on all three desktops
- ✅ **Persistent device identity and trust ledger (S1 / S4)**: `TrustDatabase` persists `trust.db` with deterministic JSON + atomic replace; `Invitation` now stores only SHA-256 hashes of PIN / PSK (no plaintext secrets on disk), while the nonce LRU remains volatile. Pairing state (TOFU-pinned peers, revocations, pending invitations) survives process restarts and the hotspot wait; CLI `trust-init` / `trust-show` / `trust-invite` / `trust-pin` / `trust-confirm` / `trust-activate` / `trust-revoke` close the two-device pairing flow
- ✅ **Q9 resolved (ADR-017)**: owner selected platform-native TLS + OS keystore for `aster-sync` (Schannel/CNG on Windows, Security.framework/Keychain on macOS, system OpenSSL + libsecret on Linux); U1 refined to one application-level mTLS contract + one cross-platform conformance suite; CORE keeps zero network and zero TLS symbols
- ✅ **ADR-017 native TLS backend (Linux, SYNC process only)**: `tls_policy` holds the CORE-safe mTLS contract (pin verdicts, limits, deterministic conformance vector); `platform_tls_openssl` implements `ITlsBackend` on system OpenSSL 3.x with a `0600` file keystore, ECDSA P-256 self-signed identities, TLS 1.3 mutual auth, SPKI SHA-256 pinning (TOFU / pinned / revoked / malformed), bounded length-checked reads and no plaintext fallback. `tls-contract` / `tls-identity` / `lan-serve-tls` / `lan-send-tls` close the loop; CORE targets are audited for zero TLS symbols as well as zero network symbols. `trust.db` binds the real certificate fingerprint and SPKI pin (`keySource=tls-spki`, legacy placeholder databases remain readable), persists TOFU peers and revocations across restarts, drives `TlsPeerPolicy` trusted/revoked pin sets, and rejects identity drift, unknown keys and revoked keys; Windows Schannel and macOS Security.framework backends still pending
- ✅ 1918 unit-test assertions (80 new TLS contract / trust-ledger assertions), CORE strict symbol audit plus SYNC local-link/TLS allowlist, and `unshare -n` CI unchanged for document binaries

Not yet delivered (Phase 1+):

- ⬜ Qt 6.12 LTS and the pluggable UI skeleton (Qt window skeleton in place; command bus pending)
- ⬜ Real HarfBuzz + ICU + FreeType backend for the unified font stack
- ⬜ IPC framework and crash isolation for document worker processes
- ✅ **Table-level structural editing**: `(xml:row-index, xml:cell-index)` anchors on `TableRow` / `TableCell` allow row/cell insertion/deletion and `w:tcPr` property updates (`w:gridSpan`, `w:vMerge`, `w:tcW`); structural patches and Run content patches are merged in one original-byte coordinate system
- ✅ **In-cell paragraph structural editing**: `xml:para-index` anchors allow paragraph insertion/deletion inside table cells, with a guard that always retains at least one paragraph per cell
- ⬜ Full OOXML codecs (revisions, comments, nested tables, complex headers/footers) and 100-document real-corpus round-trip validation
