# Roadmap: Exit-Criteria Driven

> No calendar deadlines, but **exit criteria must be measurable**. A phase is complete when all its
> exit criteria are satisfied — not when time runs out.
> Current status: **First usable Writer version (M1) landed**; Phase 0/1/2 partial. The repository
> has a cloneable, buildable, testable, offline-auditable engineering foundation plus a working
> English (C locale) Qt Writer that opens, displays, edits and saves `.docx` with Preserve Bag
> fidelity. Phase 1's first risk gate ran on **100 structured synthetic docx variants**
> (100/100 byte-identical `document.xml`, `Dropped=0`); real-corpus validation is still open.

---

## Phase 0 · Foundation

| Deliverable | Exit Criteria | Current Status |
|---|---|---|
| Build system (CMake + vcpkg/conan + CI) | Nightly builds pass on all three platforms; all dependencies vendored; CI passes under `unshare -n` | 🟡 CMake + CI in place, dependency vendoring pending |
| Qt 6.12 LTS integration + pluggable UI skeleton | Main window, menu bar, command bus, and multi-document tabs usable | ✅ **M1 Writer landed**: menu bar, toolbar, multi-document tabs, command bus, paper-style document view, caret/selection/IME, undo/redo, open/save, English (C locale) UI ([writer-ui.md](architecture/writer-ui.md)) |
| Unified font stack (HarfBuzz + ICU + FreeType) | For the same document across all three platforms, glyph outlines and advances are **bit-identical** (automated assertion) | 🟡 **Real backend landed**: `FreeTypeFontStack` shapes with HarfBuzz and breaks lines with ICU; cross-platform bit-identical glyph assertion still pending |
| Offline verifier | Symbol scanner + network-namespace CI + runtime assertions all in place | ✅ In place; runtime socket interception to be hardened |
| IPC framework + document worker process | Crash-isolation test: deliberately crash a worker process and verify the main process survives | ⬜ Not started |
| Platform abstraction layer | One implementation each for file / path / clipboard / printing / IME across platforms | ⬜ Not started |

---

## Phase 1 · Format Core

| Deliverable | Exit Criteria |
|---|---|
| OPC container + relationship graph + incremental ZIP writing | 1,000 real docx/xlsx/pptx files unpacked and repacked with 100% OPC validity |
| UDM v1 (paragraphs / inline / styles / sections / tables) | UDM covers 80% of common Word constructs |
| **Preserve Bag mechanism** | Open — unchanged — save `.docx`: **> 95% byte-identical `document.xml`** |
| docx importer | 100% import success on a 500-document corpus, zero crashes |
| docx exporter | Output passes official XSD validation; Word opens with 0 errors and 0 "repair" prompts |
| Layout engine v1 (Measure / Break) | Line-box bbox difference vs. LibreOffice < 2% of lines |

> **Front-load the key risk**: the Preserve Bag byte-equivalence assumption is the lifeline of the
> entire architecture. Before writing the first line of business code, falsify or confirm it with
> 100 real documents — this is the first experiment that must be run.

---

## Phase 2 · Writer Core

> **M1 (first usable version) landed**: real ICU/HarfBuzz/FreeType layout + pagination, paper-style
> Qt view, run-level editing via `WriterSession` → `DocxEditor`, byte-snapshot undo/redo, and
> fidelity-gated open/save/restore. Still below the full Phase 2 exit criteria: table/frame layout,
> style panel, field system, print/PDF parity, and Word page-count agreement.

| Deliverable | Exit Criteria |
|---|---|
| Paginator + table layout + floating frames | Page-count agreement with Word > 90% (excluding the known divergence set) |
| EditEngine (caret / selection / undo / IME) | CJK / Latin input passes on all three platforms; undo/redo 100% reversible |
| Style system + style panel + themes | Style round-trip causes no direct-formatting accumulation (normalisation assertion passes) |
| Field system (TOC / PAGE / SEQ / REF) | Field update results match Word |
| Print pipeline + PDF export | Exported PDF is pixel-identical to screen rendering |
| Revisions and comments | Revisions round-trip (Word ↔ Aster) without loss |

---

## Phase 3 · Calc Core

| Deliverable | Exit Criteria |
|---|---|
| Formula engine + 400 functions | 100% pass on Excel behaviour specification suite; 1M-cell full recalc < 3 s |
| Grid rendering (million-row virtualisation) | 100k-row scrolling ≥ 60 fps |
| Chart engine (15 types) | Charts render identically in Writer / Impress / PDF |
| Conditional formatting / data validation / frozen panes | Round-trip fidelity |
| xlsx import/export | Bidirectional fidelity with real Excel (counts + formula results + styles) |

---

## Phase 4 · Impress Core

| Deliverable | Exit Criteria |
|---|---|
| Slide model + masters / layouts | Correct master inheritance chain; pptx round-trip fidelity |
| Shape and text-box editing | Alignment / snapping / distribution; in-text-box layout |
| Presentation mode (Qt Quick) | 60 fps; correct animation timeline; video/audio playback |
| Presenter view + notes | Working across displays |
| PDF / image export | Consistent with screen rendering |

---

## Phase 5 · Ecosystem and Polish

| Deliverable | Exit Criteria |
|---|---|
| PDF module (read / annotate / forms / conversion) | 1,000 PDFs imported without crash; faithful export |
| Plugin API + scripting layer | Third-party "hello world" plugin tutorial completable in < 30 minutes |
| Local AI (optional) | Summarisation / rewriting / translation / table Q&A, fully offline, bounded footprint |
| Optional LAN collaboration (CRDT) | Two clients editing concurrently 1,000 times with zero divergence |
| Internationalisation (12 languages) | UI + spelling dictionaries + date/number formatting localised |
| Accessibility (WCAG 2.1 AA target) | Screen reader can complete all core flows |
| Performance targets | All performance baselines met and guarded by CI ratchet regression |

---

## Phase 6 · Local P2P Sync (Proposed)

> **Hard constraint**: **all three desktop platforms must be unified** (U1–U4 in the design doc) —
> one protocol, one UI flow, one baseline transport pair, and one exit-criteria matrix across all six
> platform pairs (Win↔Win, Win↔macOS, Win↔Linux, mac↔mac, mac↔Linux, Linux↔Linux).
>
> **Design**: [Offline P2P Sync Architecture](architecture/offline-p2p-sync-design.md) and
> [ADR-013..016](adr/README.md), inspired by [LocalSend Protocol v2.2](https://github.com/localsend/protocol).
> Scope: synchronise documents and personal preferences between paired devices over local Wi-Fi (LAN)
> and Bluetooth — **no internet, no cloud, no relay, no account**. The unified data baseline is a
> LocalSend-style LAN REST/mTLS protocol; Bluetooth Classic is an out-of-band fingerprint bootstrap
> and small-preference channel (not bulk transfer). Wi-Fi Direct is an optional non-unifying
> accelerator (S6), excluded from the release gate. Distinct from the optional LAN CRDT
> collaboration in Phase 5 (concurrent real-time editing); this phase preserves byte-level fidelity
> by syncing original OPC bytes as CAS chunks. All four ADRs remain **proposals**; the S0–S1 data
> layers, the transport-independent CAS payload layer and an **opt-in S3 LAN bearer** (real local
> sockets confined to `aster-sync`) are landed, including manifest transfer, idempotent chunk
> resume and a receiver-side fidelity closed loop over the real link; **S4** adds the interface
> whitelist (VPN / container-bridge / public refused), real interface enumeration, `/info`-probe
> discovery (explicit IP or `/24`-bounded scan), metadata-only `POST /register` and identical
> hotspot guidance, bounded UDP multicast discovery and a persistent `trust.db`. **ADR-017 native
> mTLS is implemented for Linux** (`system-openssl` + `0600` file keystore, TLS 1.3 mutual auth,
> SPKI SHA-256 TOFU / pinned verification, `pin-mismatch` rejection, no plaintext fallback,
> `tls-contract` vector pinned by digest). **Bluetooth Classic RFCOMM OOB is implemented for Linux**:
> CORE-safe two-phase offer / 6-digit confirm bound to both peers' SPKI pins, `oob-contract` vector
> pinned by digest, BlueZ RFCOMM adapter and `oob-check` loopback verification. Windows Schannel /
> macOS Security.framework backends, Windows / macOS RFCOMM adapters and the six-pair hardware
> matrix are still open; see
> [LAN Transport Bearer notes](architecture/lan-transport-skeleton.md).

| Deliverable | Exit Criteria (identical on all six platform pairs) | Current Status |
|---|---|---|
| S0 · Scoped offline gates (`aster-sync` isolated process) | Document binaries keep 0 network symbols and unchanged `unshare -n` CI; new egress-denial test proves `aster-sync` cannot reach a globally routable address | ✅ Landed: separate `aster-sync` target, CORE/SYNC classification, `egress-check`, deterministic `protocol-vector`, protocol/CAS/vector/prefs data layer, 999 assertions at S0 (2047 at S1/S2/S4/ADR-014/ADR-017); the S3 socket bearer is isolated in the SYNC process and CORE targets still have zero network symbols and zero TLS symbols |
| S1 · Identity, LAN discovery, mTLS pinning + Bluetooth OOB | All six pairs: ECDSA self-signed cert in OS keystore; LocalSend-style multicast + subnet scan + manual IP; mutual TLS pinning; Bluetooth OOB fingerprint + 6-digit comparison + PIN; MITM / changed fingerprint / wrong PIN rejected | 🟡 **S1 data layer landed**: `TrustStore` (TOFU pinning / one-time invitation / PIN / mutual confirmation / revocation / nonce LRU), deterministic `SyncSession` (409 single-session, chunk tokens, resume), LocalSend-style HTTP/REST parse + routing, `InfoResponse` DTO, extended `protocol-vector` — the data layer itself is socket-free (the S3/S4 bearer lives only in `aster-sync`). Discovery data/CLI path also landed (S1/S4): `lan-discover` probes `GET /info` on explicit targets or a `/24`-bounded subnet of a whitelisted interface, and `POST /register` accepts metadata-only announcements. **Persistent identity + trust ledger landed**: `TrustDatabase` (`trust.db`, deterministic JSON + atomic replace) persists the local device identity, TOFU-pinned peers, revocations and unfinished invitations with **PIN / PSK stored only as SHA-256 hashes**; pairing state survives process restarts and the hotspot wait, verified by mutual two-device CLI pairing in CI. **Q9 decided (2026-12-29, [ADR-017](adr/ADR-017-platform-native-tls-and-keystore.md))**: owner selected **platform-native TLS + OS keystore** (Schannel/CNG, Security.framework/Keychain, system OpenSSL + libsecret); U1 is now one application-level mTLS contract + one conformance suite. **Linux native TLS backend landed (ADR-017)**: `aster-sync` links the system OpenSSL 3.x (SYNC class only) and stores the ECDSA P-256 key in a `0600` file keystore (libsecret fallback path not yet wired); `tls-contract` publishes a deterministic mTLS contract vector pinned by digest in CI; `lan-serve-tls` / `lan-send-tls` run the complete CAS sync over TLS 1.3 mutual auth with TOFU first contact, strict SPKI pinning, `pin-mismatch` rejection and no plaintext fallback (CI-verified, CORE audited for zero TLS symbols). `trust.db` now binds the real certificate fingerprint and SPKI SHA-256 (`keySource=tls-spki`), persists TOFU pins on both sides across restarts, and rejects identity drift, unknown keys and revoked keys (CI-verified). **Bluetooth OOB landed on Linux (ADR-014)**: `aster::sync::oob_pairing` (CORE-safe) implements symmetric 6-digit derivation from both ECDSA SPKI pins + a 128-bit nonce, two-phase `offer` / `confirm` frames, constant-time comparison and `oob-conformance-vector` (digest pinned in CI); `bluetooth_oob_linux` drives BlueZ Classic RFCOMM via `AF_BLUETOOTH` without bluez dev headers, `oob-check` verifies mutual 6-digit binding and `trust.db` pin persistence on both sides without hardware, and `bt-oob-serve` / `bt-oob-connect` require the 6-digit comparison before trusting a peer. Remaining: Windows Schannel/CNG and macOS Security.framework/Keychain backends, libsecret wiring, Windows / macOS RFCOMM adapters, and six-pair hardware matrix |
| S2 · Preferences sync (`prefs.db`, HLC field-level LWW) | Concurrent offline edits converge deterministically; `device`-scoped settings (absolute paths, printers) never leave the machine; 30-day rollback verified | 🟡 **Data layer + mTLS bearer landed**: `PrefsDatabase` persists `prefs.db` (deterministic JSON, atomic replace), field-level HLC LWW with tombstone propagation, deterministic user-scope bundle export/import (device scope never exported or merged; bundles disguised as `device` scope are rejected), auto-snapshot before every change, 30-day snapshot pruning and rollback with fresh clocks; malformed bundles rejected atomically. `PrefsSyncExchange` (CORE, socket-free) handles `POST /api/aster/v1/prefs-sync` in one bidirectional round trip; `prefs-sync-tls` and the optional `prefs.db` argument of `lan-serve-tls` carry it over the ADR-017 TLS 1.3 mTLS + `trust.db` SPKI pinning channel (TOFU, strict pinning, pin-mismatch and revocation rejection verified in CI). Pending: rollback UI, six-pair matrix |
| S3 · CAS document sync over LAN REST (`prepare-sync` / `chunk` / `cancel`) | All six pairs: 100 synthetic + real docx transferred; receiver passes `opc-roundtrip` + `docx-import` (`Dropped=0`, 100% package coverage); 1-paragraph edit on 10 MiB docx transfers < 5% of bytes; single-session 409 + nonce LRU | 🟡 **Payload layer + LAN bearer landed**: `create_bundle` / `read_bundle` / `apply_bundle` / `repack_bundle` / `missing_bundle_chunks` (`docx → .asterpack → docx`), chunk-hash + part-hash verification, delta of **1 chunk** after a one-paragraph edit, fidelity gates pass on the applied package. S3 adds a real opt-in local TCP bearer inside `aster-sync` only (`ILinkTransport` implementation, `info` / `prepare-sync` / `chunk` / `cancel`, deterministic chunk tokens, SHA-256 per chunk, egress gate before `connect()`, peer policy check, bounded listener, byte-identical receiver check in CI); zero new dependency, CORE still zero network symbols. Later S3 work added manifest-as-CAS-block transfer, idempotent session resume (grantedHashes = missing chunks) and a receiver-side closed loop (`lan-repack` → `bundle-apply` → `docx-import` / `docx-roundtrip` → `library-apply`) that restores a byte-identical docx and passes the fidelity gate in CI. mTLS is now enforced by the ADR-017 TLS bearer (`lan-serve-tls` / `lan-send-tls`); plaintext `lan-serve` remains a transport skeleton. Pending: six-pair matrix |
| S4 · Unified routerless guide + interface whitelist | All six pairs reach full bulk sync with no router via one identical hotspot flow on Win / macOS / Linux; pairing state survives the wait; no exposure over VPN / Docker bridge interfaces | 🟡 **Interface whitelist + discovery landed**: pure `interface_policy` classifies each IPv4 interface by name (tun/tap/wg/utun/ppp/tailscale → `vpn`; docker/veth/virbr/vmnet/bridge/vEthernet/br- → `container-bridge`) before address range, allows only loopback/private-LAN/link-local, and `bind_address_allowed` is enforced on every `listen`; real enumeration via `getifaddrs` (POSIX) / `GetAdaptersAddresses` (Windows) behind `lan-interfaces`. One identical `lan-guide` hotspot text for Win/macOS/Linux/phone; `lan-discover` (explicit + `/24`-bounded scan on whitelisted subnet) and metadata-only `POST /register`; CI proves docker0-style binds, public binds and off-interface scans are refused. **Bounded UDP multicast discovery landed**: `lan-announce` (TTL=1, ≤10 datagrams, whitelisted interface via `IP_MULTICAST_IF`) and `lan-listen` (≤30 s discovery window, `IP_ADD_MEMBERSHIP` on that interface only, `SO_RCVTIMEO`, peer egress re-check) using `ASTER/1` + existing `DeviceInfo` DTO — no persistent listener, no ambient discovery, `protocol-vector` unchanged; `lan-check` + 3 unit cases + best-effort loopback e2e in CI. Pairing state persistence across the wait landed via `trust.db` (S1); pending: hotspot UI flow, six-pair matrix |
| S5 · Version vectors, conflict copies, chunk resume | All six pairs: divergent edits preserve both versions with zero silent overwrite; mid-transfer disconnect resumes with exact byte equality | 🟡 **Receiving library landed**: `SyncLibrary` with deterministic `.aster-sync/state.json`, version-vector decisions (adopt / keep-local / no-change), conflict copies (never overwrite, same-second suffixing), delete-vs-modify favours modification, 90-day tombstone purge, fidelity gate before atomic temp+rename promotion; invalid names / tampered payloads / corrupt state rejected. Network chunk resume now landed in the S3 bearer (idempotent `prepare-sync` returns only missing chunks; CI proves byte-identical docx after a simulated disconnect). **mTLS receiver auto-promotion landed**: `lan-serve-tls` accepts an optional trailing `[library-root] [doc-name]`; on session completion it reassembles and verifies the CAS bundle, runs the fidelity gate, and applies `SyncLibrary::apply_bundle` automatically — concurrent divergent edits produce a `<stem>.aster-conflict-...` copy without touching the local file, while a dominating version is promoted atomically. `bundle-create` accepts `[device-id] [dev:count[,dev2:count]]` to construct deterministic version vectors for conflict tests. Pending: six-pair matrix |
| S6 · *Optional* Wi-Fi Direct accelerator (Linux D-Bus, Windows WinRT) | Uses identical `ILinkTransport` contract and REST/mTLS/CAS protocol; transparent fallback to S3 baseline; no new UI state; **excluded from unified release gate** | ⬜ Optional, not gated |
