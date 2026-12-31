# Aster Office

**A fully offline, open-source, cross-platform office suite** — comparable to WPS / Microsoft Office, with zero networking code.

Aster is built on a custom C++20 document engine with a Qt 6.12 LTS desktop shell, sharing one layout engine and document model across Windows, macOS, and Linux. The goal: **the same document renders with the same page count and the same pixels on every machine**, and works completely in air-gapped, intranet, and classified environments.

> **Current status: First usable Writer version (M1) · English (C locale) Qt desktop app**
> `aster_shell` now opens, displays, edits and saves `.docx` files with a familiar three-row
> desktop UI, multi-document tabs, undo/redo, caret/selection, IME input, and visible
> `Preserve Bag: Dropped=0 · 100% coverage · Offline guard on` status. Default and base language
> is **English (C locale)**; the unified layout uses FreeType + HarfBuzz + ICU (zero DirectWrite /
> CoreText), and 100 structured synthetic docx variants pass byte-identical round-trip.
> Underneath sits a six-layer C++20 module skeleton, real OPC/ZIP container I/O (vendored miniz 2.2.0),
> and a conservative docx importer plus **incremental re-serializer** built on **byte-span anchoring**:
> paragraphs, tables (rows / cells / merge attributes), `w:sectPr` section properties, and **header/footer part content**
> are modelled into the UDM via whitelists. Every edit is mapped to a minimal byte patch using
> `(para-index, run-index)` composite anchors — text replacement, Run style changes, Run insertion/deletion,
> top-level paragraph insertion/deletion (zero-length synthetic spans / empty patches),
> table row/cell insertion/deletion plus cell merge attributes, and paragraph insertion/deletion
> inside table cells — while all other spans and OPC parts are written back byte-for-byte.
> Span anchoring is **multi-part**, and Preserve Bag byte coverage spans the **entire package**.
> Table/frame UI editing, full OOXML codecs (revisions / comments / nested tables), style panels,
> printing and PDF export are still open; unmodelled elements stay intact in the Preserve Bag.
> See [Writer UI design](docs/architecture/writer-ui.md).
> In parallel, **Phase 6 / S0–S1** has landed the scoped sync foundation: a separate `aster-sync` process
> with a LocalSend-inspired unified protocol, deterministic JSON, SHA-256 CAS chunk index, version vectors,
> HLC preference store, scoped egress policy, TOFU/PIN trust ledger, REST session state machine, HTTP
> routing, a **transport-independent CAS payload layer** (`docx → .asterpack → docx`; a one-paragraph
> edit yields a **1-chunk delta**), and a **receiving sync library** (version vectors, conflict copies,
> 90-day tombstones, fidelity gate before atomic promotion), and an **opt-in S3 LAN bearer** —
> real local sockets confined to the separate `aster-sync` process, with egress checked before
> `connect()`, bounded listeners, deterministic chunk tokens, manifest-as-CAS-block transfer,
> idempotent chunk resume and a receiver-side fidelity closed loop that restores a byte-identical
> docx. **S4 interface whitelist and discovery** now classify every local interface
> (VPN / container-bridge / public blocked by name and address), enforce the whitelist on bind,
> and add `lan-interfaces` / `lan-discover` (explicit targets or a bounded `/24`-scoped subnet scan
> on whitelisted interfaces) / `lan-register` (`POST /register`, metadata only) plus the identical
> `lan-guide` hotspot instructions, and bounded `lan-announce` / `lan-listen` UDP multicast
> discovery on `224.0.0.167:53317` (TTL=1, explicit windows only, no ambient listening);
> a **persistent device identity + trust ledger** (`trust.db`: hashed PIN invitations, TOFU pinning,
> revocation, pairing state surviving a restart), and a LocalSend-style `lan-guide` hotspot flow;
> the document core still has **zero network symbols**.
> **ADR-017 mTLS is live on Linux**: platform backend `system-openssl` + `0600` file keystore,
> ECDSA P-256 self-signed per-device identities, TLS 1.3 mutual auth with SPKI SHA-256 pinning
> (TOFU first contact, strict pinned mode, `pin-mismatch` rejection, **no plaintext fallback**),
> a `tls-contract` conformance vector pinned by digest in CI, `lan-serve-tls` / `lan-send-tls`
> moving the same CAS bundle over mTLS, and `trust.db` bound to the real ECDSA certificate/SPKI pin
> with TOFU peers and revocations persisted across restarts (identity drift, unknown keys and
> revoked keys rejected). **Bluetooth Classic RFCOMM OOB is live on Linux**: a two-phase offer /
> 6-digit confirm exchange binds both peers' real SPKI pins into `trust.db` with a deterministic
> `oob-contract` vector; Windows Schannel / Security.framework TLS backends and Windows / macOS
> RFCOMM adapters are next ([ADR-014](docs/adr/ADR-014-local-transport-ladder.md),
> [ADR-017](docs/adr/ADR-017-platform-native-tls-and-keystore.md)); see
> [Offline P2P Sync Architecture](docs/architecture/offline-p2p-sync-design.md) and
> [LAN Transport Bearer notes](docs/architecture/lan-transport-skeleton.md).
> The roadmap is **exit-criteria driven**, with no calendar deadlines; see [docs/roadmap.md](docs/roadmap.md).

## Three Non-Negotiable Principles

| Principle | Meaning | Enforcement |
|---|---|---|
| **P1 · Offline by construction, not by promise** | Network capability does not exist at compile time | No Qt Network dependency, link-time symbol scanning, CI under `unshare -n`, runtime socket assertions |
| **P2 · Fidelity is measurable** | Compatibility is proven by numbers, not impressions | Real Word (COM automation) page-by-page pixel diff < 0.05% + LibreOffice as independent referee + external corpus + public Fidelity Matrix |
| **P3 · Embeddable engine, not just an app** | The engine ships as a library | `libaster` static/shared library + headless `asterc` CLI + stable C ABI; layout / rendering / formulas callable without a GUI |

## Architecture at a Glance

```
┌──────────────────────────────────────────────────────────────────┐
│ L5  App Shell       Shell · Writer · Calc · Impress · Plugin     │  Qt 6.12 LTS
├──────────────────────────────────────────────────────────────────┤
│ L4  Interactive     EditEngine · IME · Command · UndoStack       │
├──────────────────────────────────────────────────────────────────┤
│ L3  Layout & Render DisplayList · Measure → Break → Paginate     │  HarfBuzz / ICU / FreeType
├──────────────────────────────────────────────────────────────────┤
│ L2  Semantics       UDM · Style · Sheet · Slide                  │
├──────────────────────────────────────────────────────────────────┤
│ L1  Platform Base   base · font · storage · platform_impl        │
└──────────────────────────────────────────────────────────────────┘
        ↕  Format Adaptation Layer: OOXML / ODF / RTF / PDF / Legacy
              Preserve Bag tri-state fidelity (Modelled / Preserved / Dropped)
```

Dependencies flow strictly downward: upper layers depend on lower layers, never the reverse. The format
adaptation layer works through L2's pure-data interfaces and can be replaced wholesale with a Rust
implementation without touching the UI or layout engine.

## Quick Start

### One-command development setup

```bash
bash scripts/setup-dev.sh            # Linux / macOS: installs deps, builds UI + CLI, runs tests
```
```powershell
.\scripts\setup-dev.ps1              # Windows: checks Qt/Ninja, builds, runs tests
```

Full instructions for Linux, macOS and Windows (dependencies, presets, IDE, troubleshooting) are in
[Development Setup](docs/development-setup.md).

### Prerequisites

| Component | Minimum | Notes |
|---|---|---|
| CMake | 3.20 | Build system |
| C++ compiler | GCC 13 / Clang 18 / MSVC 2022 | Full C++20 support required |
| Ninja (optional) | 1.11 | Recommended generator |
| Qt6 (optional) | 6.4+ (targeting 6.12 LTS) | Only needed for the desktop UI; core libraries and CLI have zero Qt dependency |
| FreeType, HarfBuzz, ICU (optional) | system packages | Real unified font stack + Writer layout; stub fallback keeps builds working without them |

### Build the core libraries and headless CLI (no Qt required)

```bash
cmake -S . -B build -G Ninja \
  -DASTER_BUILD_UI=OFF \
  -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
./build/tools/asterc/asterc --version
./build/tools/asterc/asterc offline-check
./build/tools/asterc/asterc opc-inspect sample.docx
./build/tools/asterc/asterc opc-roundtrip sample.docx sample.roundtrip.docx
./build/tools/asterc/asterc docx-import sample.docx
./build/tools/asterc/asterc docx-roundtrip sample.docx sample.roundtrip.docx
./build/tools/asterc/asterc docx-set-text sample.docx 0 "Replacement text" sample.edited.docx
./build/tools/asterc/asterc docx-insert-run sample.docx 0 1 "Inserted run" sample.ins.docx
./build/tools/asterc/asterc docx-set-run-style sample.ins.docx 0 1 fo:i true sample.style.docx
./build/tools/asterc/asterc docx-erase-run sample.style.docx 0 0 sample.final.docx
./build/tools/astersync/aster-sync self-check
./build/tools/astersync/aster-sync egress-check
./build/tools/astersync/aster-sync trust-check
./build/tools/astersync/aster-sync session-check
./build/tools/astersync/aster-sync http-check
./build/tools/astersync/aster-sync lan-check
./build/tools/astersync/aster-sync lan-interfaces
./build/tools/astersync/aster-sync lan-discover 127.0.0.1:53317
./build/tools/astersync/aster-sync lan-discover --scan 192.168.1.0/24 53317
./build/tools/astersync/aster-sync lan-register 127.0.0.1:53317 "My Laptop" fp-device
./build/tools/astersync/aster-sync lan-guide
./build/tools/astersync/aster-sync lan-listen 127.0.0.1 4000 &
./build/tools/astersync/aster-sync lan-announce 127.0.0.1 "My Laptop" fp-device 3
./build/tools/astersync/aster-sync trust-init trust.db "My Laptop" device-A tls-keys/
./build/tools/astersync/aster-sync trust-show trust.db
./build/tools/astersync/aster-sync tls-contract
./build/tools/astersync/aster-sync tls-identity tls-keys/ device-A "My Laptop"
./build/tools/astersync/aster-sync lan-serve-tls tls-keys/ device-A "My Laptop" 127.0.0.1 54433 received/ 64 tofu &
./build/tools/astersync/aster-sync lan-send-tls tls-keys/ device-B "My Desktop" 127.0.0.1:54433 sample.asterpack received/ 0 tofu
./build/tools/astersync/aster-sync oob-contract
./build/tools/astersync/aster-sync bt-oob-info
./build/tools/astersync/aster-sync oob-check oob-keys/ oob-trust.db
./build/tools/astersync/aster-sync lan-serve 127.0.0.1 53317 received/ 64 &
./build/tools/astersync/aster-sync lan-send 127.0.0.1:53317 sample.asterpack received/
./build/tools/astersync/aster-sync lan-repack received/ received.asterpack
./build/tools/astersync/aster-sync bundle-create sample.docx sample.asterpack
./build/tools/astersync/aster-sync bundle-inspect sample.asterpack
./build/tools/astersync/aster-sync bundle-apply sample.asterpack sample.received.docx
./build/tools/astersync/aster-sync bundle-diff base.asterpack edited.asterpack
./build/tools/astersync/aster-sync library-apply library/ report.docx sample.asterpack
./build/tools/astersync/aster-sync library-state library/
./build/tools/astersync/aster-sync library-delete library/ report.docx
./build/tools/astersync/aster-sync prefs-set prefs.db devA ui.theme dark
./build/tools/astersync/aster-sync prefs-export prefs.db prefs.json
./build/tools/astersync/aster-sync prefs-import prefs.db remote.json
./build/tools/astersync/aster-sync prefs-rollback prefs.db 1700000000000
./build/tools/asterc/asterc docx-insert-paragraph sample.docx 1 "New paragraph" sample.para.docx
./build/tools/asterc/asterc docx-erase-paragraph sample.docx 1 sample.paraerase.docx
./build/tools/asterc/asterc docx-table-edit sample.docx 0 insert-row 1 2 sample.tbl.docx
./build/tools/asterc/asterc docx-table-edit sample.docx 0 set-cell-span 0 0 2 sample.tblspan.docx
./build/tools/asterc/asterc docx-table-edit sample.docx 0 insert-cell-paragraph 0 0 1 "Paragraph in cell" sample.cp.docx
```

| Command | Purpose |
|---|---|
| `opc-inspect` | Unpack and list OPC parts with FNV-1a checksums |
| `opc-roundtrip` | Unpack → repack → unpack, byte-for-byte verification per part (container layer) |
| `docx-import` | Parse `w:body` top-level elements, model conservatively into UDM, preserve the rest, and report tri-state statistics (including tables / rows / cells / sections), section-reference resolution, and **whole-package** byte coverage |
| `docx-roundtrip` | Import → clean export → per-part verification of byte-identical `document.xml` |
| `docx-set-text` | Replace the text of the Nth Modelled paragraph in document order (including table cells and header/footer paragraphs) |
| `docx-insert-run` / `docx-erase-run` | Insert / delete a Run at a given position in a paragraph (structural editing) |
| `docx-set-run-style` | Modify Run style properties (`fo:b` / `fo:i` / `fo:u` / `fo:font-size` / `fo:font-family`) |
| `docx-insert-paragraph` / `docx-erase-paragraph` | Insert before / delete a top-level Modelled paragraph |
| `docx-table-edit` | Table-level editing: `insert-row`, `erase-row`, `insert-cell`, `erase-cell`, `set-cell-span`, `insert-cell-paragraph`, `erase-cell-paragraph` |
| `lan-check` / `lan-serve` / `lan-send` / `lan-repack` | Verify the local-link egress gate / run an opt-in bounded receiver over a local IPv4 address / send `manifest.json` + `.asterpack` CAS chunks over the real REST protocol with idempotent resume and byte-identical receipt verification / rebuild a validated `.asterpack` on the receiver |
| `lan-interfaces` | List local IPv4 interfaces with their whitelist classification (`loopback` / `private-lan` / `link-local` usable; `vpn` / `container-bridge` / `public` blocked) and the preferred advertise address |
| `lan-discover` | Discover devices via `GET /info`: explicit `ip[:port]` targets (manual-IP fallback) or `--scan <cidr> <port>` limited to `/24` or narrower on a whitelisted local interface |
| `lan-register` | Send `POST /register` with this device's discovery metadata and print the responder's identity |
| `lan-guide` | Print the identical routerless hotspot guide for Windows / macOS / Linux / phone |
| `lan-announce` / `lan-listen` | Send a bounded `ASTER/1` UDP multicast announcement / listen for a bounded discovery window on a whitelisted interface |
| `trust-init` / `trust-show` | Create the persistent local identity in `trust.db` (optional `keystore-dir` binds the real ECDSA identity / SPKI pin) / print identity, `keySource`, trusted peers and pending invitations |
| `trust-invite` / `trust-pin` / `trust-confirm` / `trust-activate` / `trust-revoke` | Full pairing handshake with persisted hashed-PIN invitations, mutual confirmation, TOFU pinning and revocation |
| `tls-contract` | Print the ADR-017 mTLS contract vector (deterministic JSON + SHA-256, pinned by digest in CI to enforce U1 across platforms) |
| `tls-identity` | Load or create the persistent ECDSA P-256 identity in the platform keystore (Linux build: `0600` files under the keystore directory) and print its certificate fingerprint and SPKI SHA-256 pin |
| `lan-serve-tls` / `lan-send-tls` | Run the bounded receiver / full `info → prepare-sync → chunk → cancel` sync over TLS 1.3 mutual authentication with SPKI pinning (`tofu` for first contact, hex pin for strict mode) and no plaintext fallback; optional trailing `trust.db` binds the real local identity, persists TOFU pins on both sides, and enforces revocation and identity-drift protection. `lan-serve-tls` also accepts optional trailing `[prefs.db]` (mTLS preference exchange) and `[library-root] [doc-name]` (fidelity-gated auto-promotion / conflict copy after each completed session) |
| `oob-contract` | Print the ADR-014 Bluetooth OOB 6-digit comparison contract vector (deterministic JSON + SHA-256, pinned by digest in CI for U1 across platforms) |
| `bt-oob-info` | Print the active platform RFCOMM backend, default channel and OOB frame parameters |
| `oob-check` | Hardware-free loopback check of the two-phase OOB exchange over real TLS identities: symmetric 6-digit derivation, mutual confirm, `trust.db` pin persistence on both sides, tampered-code and replayed-nonce rejection |
| `bt-oob-serve` / `bt-oob-connect` | Perform Bluetooth Classic RFCOMM OOB bootstrap (Linux BlueZ backend) and persist the verified peer SPKI pin into `trust.db` only after the 6-digit numeric comparison succeeds; no bulk document bytes travel over Bluetooth |
| `lan-announce` / `lan-listen` | Explicitly bounded UDP multicast discovery on `224.0.0.167:53317` (TTL=1, ≤10 datagrams / ≤30 s window): send `ASTER/1` + `DeviceInfo` announcements from a whitelisted interface, or join the group on that interface only and list unique devices |
| `bundle-create` / `bundle-apply` | Pack a `.docx` into a transport-independent CAS `.asterpack` (manifest + `chunks/<sha256>`, optional `[device-id] [dev:count[,dev2:count]]` version vector) / rebuild a `.docx`, verifying every part hash |
| `bundle-inspect` / `bundle-diff` | Print manifest, part/chunk stats and version vector / report the chunks and bytes a receiver must fetch to move between two bundles |
| `library-apply` | Apply a bundle to a receiving library: version-vector decision, fidelity gate, atomic promotion, conflict copy or keep-local |
| `library-state` / `library-delete` | Print library state (entries, version vectors, tombstones, origin device) / record a local deletion as a 90-day tombstone |
| `prefs-set` / `prefs-remove` / `prefs-show` | Write a `user` or `device` preference (optional trailing `[user\|device]` scope) / tombstone a user preference / print entries, scopes, clocks and snapshot count |
| `prefs-export` / `prefs-import` | Export the deterministic user-scope interchange bundle / validate and merge a remote bundle field by field |
| `prefs-rollback` | Restore the most recent snapshot at or before a timestamp (30-day window) with fresh clocks |
| `prefs-sync-tls` | Bidirectional user-scope preference merge over TLS 1.3 mTLS (`POST /prefs-sync`); `device`-scoped entries never leave the machine, peer SPKI pins follow `trust.db` |

`docx-import` uses **validate first, model atomically**: every descendant of `w:p`, `w:tbl`, and
`w:sectPr` must fall inside the v1 whitelist before it is modelled as `Paragraph → Run`,
`Table → TableRow → TableCell → Paragraph`, or `Section` (page size / margins / columns / header-footer
references written to PropertyBag). Any unknown descendant (such as `w:tblPrEx`, a nested table,
`w:pgBorders`, a field, a content control, or a drawing) demotes the **entire top-level element** to
read-only `Preserved` with its original bytes intact.

`w:headerReference` / `w:footerReference` in section properties are resolved via
`word/_rels/document.xml.rels` to real OPC part names and verified to exist. **Span anchoring is
multi-part**: referenced parts with a `w:hdr` / `w:ftr` root container produce a `HeaderFooter`
subtree in the UDM and their own byte-offset spans, keyed `<part-name>#span-NNNN` in the Preserve Bag;
`verify_preserved()` locates the owning part by the `#` prefix. Unreferenced or unmodellable parts
are registered as `<name>#whole` opaque anchors. `Dropped` is always 0, and all three layers cover
**100% of decompressed package bytes**.

Editing marks only the target span dirty (a table edit marks the whole `w:tbl` span; a header edit
marks the span in `word/header1.xml`). The importer writes `(xml:para-index, xml:run-index)` composite
anchors for each Run; on every change, `DocxEditor` **regenerates the complete patch list** from the
original span bytes and the current UDM subtree (replacing `<w:t>` text ranges, replacing/inserting
`w:rPr` property elements, and inserting/deleting `<w:r>` bytes), then verifies that patches do not
overlap and that the result is well-formed XML. `w:pPr`, `w:tcPr`, table and section properties,
whitespace, comments, namespaces, and **all other OPC parts** are preserved byte-for-byte; the CLI
verifies that only parts owning dirty spans changed, while idempotent edits may leave dirty parts
unchanged. Unsupported style keys or operations return `UnsupportedFormat` / `PreservedOnly` and roll
back the UDM completely — never silently emitting a corrupted document.

Paragraph-level editing extends the same model without disturbing byte coverage: an inserted top-level
`w:p` becomes a **zero-length synthetic span** whose bytes come entirely from `patched_bytes`, while a
deleted paragraph keeps its original span with an **empty patch** so its bytes are simply not written
back. Edits to an inserted paragraph are re-serialised from the UDM subtree, and removal of that span
restores the original XML exactly. Paragraph-level operations target top-level elements only — a
paragraph inside a table cell is rejected with `UnsupportedFormat`.

Table-level editing uses `(xml:row-index, xml:cell-index)` anchors on `TableRow` / `TableCell` nodes.
Structural patches (row/cell/paragraph insertion/deletion inside cells and `w:tcPr` property
updates such as `w:gridSpan` and `w:vMerge`) are merged into the same original-byte coordinate
system as Run content patches and applied in a single pass, so retained content keeps its comments,
whitespace, and formatting verbatim. Deleting a cell's last paragraph is rejected to keep output
OOXML-valid.
For batch validation on real corpora, see [tools/compatcheck](tools/compatcheck/README.md).

### Build the full project with the Qt desktop shell

```bash
cmake -S . -B build-ui -G Ninja \
  -DASTER_BUILD_UI=ON \
  -DCMAKE_PREFIX_PATH=/path/to/Qt/6.12/gcc_64
cmake --build build-ui
ctest --test-dir build-ui --output-on-failure
```

CMake Presets are also available: `cmake --preset dev` / `cmake --build --preset dev` / `ctest --preset dev`.

## Module Layout

| Directory | Layer | Target | Responsibility |
|---|---|---|---|
| `src/base` | L1 | `aster_base` | Fixed-width types, `Result<T,E>`, logging, storage abstraction |
| `src/font` | L1 | `aster_font` | Cross-platform unified font stack abstraction (HarfBuzz / ICU / FreeType) |
| `src/layout` | L3 | `aster_layout` | Measurement and three-stage layout interfaces, L0–L4 caches |
| `src/model` | L2 | `aster_model` | UDM document tree, PropertyBag, Document |
| `src/formula` | L2 | `aster_formula` | Excel-behaviour formula engine interfaces |
| `src/render` | L3 | `aster_render` | Display list (single draw-command source for screen / print / PDF) |
| `src/format` | Adaptation | `aster_format` | Preserve Bag tri-state fidelity, OPC container, XML span scanner, docx import/export/local editing, section and relationship parsing |
| `src/edit` | L4 | `aster_edit` | Command pattern and undo/redo stack |
| `src/app` | L5 | `aster_shell` | Qt 6 desktop shell (optional build) |
| `src/platform_impl` | L1 | `aster_platform` | Offline constraint guard and the single platform-specific implementation point |
| `src/sync` | Sync (side process) | `aster_sync_core` | LocalSend-style unified protocol DTO, deterministic JSON, CAS chunk index, version vectors, HLC preference store, scoped egress policy — pure data layer, zero sockets in S0 |
| `tools/asterc` | Tooling | `asterc` | Headless CLI for format conversion / batch processing / CI integration |
| `tools/astersync` | Sync helper | `aster-sync` | Separate opt-in sync process; `self-check` / `egress-check` / `protocol-vector` / `trust-check` / `session-check` / `http-check` / `lan-check` / `lan-interfaces` / `lan-discover` / `lan-register` / `lan-guide` / `lan-announce` / `lan-listen` / `trust-init` / `trust-show` / `trust-invite` / `trust-pin` / `trust-confirm` / `trust-activate` / `trust-revoke` / `tls-contract` / `tls-identity` / `lan-serve-tls` / `lan-send-tls` / `oob-contract` / `bt-oob-info` / `oob-check` / `bt-oob-serve` / `bt-oob-connect` / `lan-serve` / `lan-send` / `lan-repack` / `bundle-create` / `bundle-inspect` / `bundle-apply` / `bundle-diff` / `library-apply` / `library-state` / `library-delete` / `prefs-set` / `prefs-remove` / `prefs-show` / `prefs-export` / `prefs-import` / `prefs-rollback` / `prefs-sync-tls`. S1 data layer, CAS payload layer, receiving sync library and prefs database are complete; S3 adds the only socket code in the repository (local-link allowlist audited as SYNC), while all CORE targets keep zero network symbols; ADR-017 adds the Linux native TLS 1.3 + keystore backend (system OpenSSL, `0600` file fallback) inside that same SYNC process, with CORE targets audited to contain zero TLS symbols as well; ADR-014 adds the Linux BlueZ RFCOMM OOB bootstrap (`oob_pairing` in CORE, `bluetooth_oob_linux` in SYNC) with Windows/macOS adapters failing closed |

## Key Design Decisions

- **Unified Document Model (UDM)**: cross-application paste, undo, find, and accessibility implemented once
- **Unified cross-platform font stack**: HarfBuzz + ICU + FreeType everywhere — no DirectWrite / CoreText, so the same document cannot be 12 pages on Windows and 13 on macOS
- **Preserve Bag tri-state fidelity**: only modelled content is editable; unmodelled content is written back byte-for-byte; nothing is silently dropped
- **Formula engine follows Excel behaviour, not mathematical semantics**: 1900 date system, 15 significant digits, three-state blanks, error propagation
- **Three-stage layout**: Measure → Break (Knuth-Plass) → Paginate (constraint satisfaction), with L0–L4 caching
- **Widgets-first with Quick as needed**: a single rendering pipeline keeps screen, print, and PDF identical

Full rationale in [docs/architecture](docs/architecture/) and [docs/adr](docs/adr/).

## Roadmap

**Exit-criteria driven**: a phase completes when its objective criteria are met, not when a date arrives.

| Phase | Exit criteria (summary) |
|---|---|
| M0 · Foundation | Core libraries build, offline guard active, CI green (**current phase**) |
| M1 · Fidelity falsification | 100 real Word documents round-trip with > 95% byte-identical `document.xml` (verifier: [tools/compatcheck](tools/compatcheck/README.md); importer is in place, **real corpus still needed**) |
| M2 · Writer MVP | Edit / save / print loop, compatibility with 80% of common layout features |
| M3 · Calc & Impress | Spreadsheet formulas and presentations reach usable quality |
| M4 · Compatibility parity | All four defence layers green, Fidelity Matrix published |
| M5 · Ecosystem | Plugin ABI, local extensions, community governance |

See [docs/roadmap.md](docs/roadmap.md) for details.

## License

Layered licensing per the architecture plan:

| Component | License |
|---|---|
| Core library `libaster` and format adaptation layer | [MPL-2.0](LICENSE) |
| Application layer (Shell / Writer / Calc / Impress UI) | [Apache-2.0](LICENSE-APACHE-2.0) |
| Documentation and Fidelity Matrix | [CC-BY-4.0](docs/LICENSE-CC-BY-4.0.txt) |

## Contributing

See [CONTRIBUTING.md](CONTRIBUTING.md) and [CODE_OF_CONDUCT.md](CODE_OF_CONDUCT.md).
Report security issues privately as described in [SECURITY.md](SECURITY.md).

> **Archival documents**: the original long-form architecture plan and technology-stack comparison are
> kept as Chinese-language reference archives at
> [docs/architecture/aster-architecture-plan.md](docs/architecture/aster-architecture-plan.md) and
> [docs/decisions/tech-stack-workload-comparison.md](docs/decisions/tech-stack-workload-comparison.md).
