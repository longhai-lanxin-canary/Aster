# Aster Offline P2P Sync — Architecture Design

- **Status**: Proposed (design only; no sync code landed yet)
- **Date**: 2026-12-27
- **Scope**: Cross-device synchronisation of document data and personal preferences over Bluetooth and Wi-Fi Direct / local link, **without any internet, cloud, relay, or account**
- **Related ADRs**: [ADR-013](../adr/ADR-013-offline-scope.md), [ADR-014](../adr/ADR-014-local-transport-ladder.md), [ADR-015](../adr/ADR-015-content-addressed-sync.md), [ADR-016](../adr/ADR-016-pairing-and-conflicts.md)
- **Supersedes in part**: [ADR-009](../adr/ADR-009-offline-by-construction.md) (offline guarantee scope)

---

## 1. TL;DR — The Two Decisions That Shape Everything

1. **This changes the meaning of "offline", not the product's promise.** ADR-009 currently states that *network capability does not exist at compile time* and forbids `socket` / `connect` / `QtNetwork` in every binary. A local-only sync channel cannot be built under that rule. We therefore **split the guarantee**: the document core (L1–L5 + format adaptation) keeps **zero network symbols and unchanged `unshare -n` CI gates**; sync lives in a **separate `aster-sync` process** that is only permitted link-local / loopback / Bluetooth transports and is forbidden from opening any globally routable destination. The product promise becomes **"Zero Internet, Zero Cloud, Zero Ambient Listening"**.

2. **Bluetooth + Wi-Fi Direct cannot be the only transports on desktop.** Platform API reality forces a three-tier ladder:

   | Tier | Role | Windows | macOS | Linux |
   |---|---|---|---|---|
   | Bluetooth Classic / BLE | Discovery, pairing bootstrap, small preference sync | ✅ | ✅ | ✅ |
   | Wi-Fi Direct (802.11 P2P) | High-throughput document block transfer | ⚠️ WinRT `Windows.Devices.WiFiDirect` + WFD driver | ❌ **No third-party API** (AirDrop/AirPrint only) | ✅ NetworkManager / `wpa_supplicant` D-Bus |
   | Same-LAN direct (mDNS + TLS 1.3) | **Universal fallback and common baseline** | ✅ | ✅ | ✅ |

   macOS has no public Wi-Fi Direct API for third-party applications. Any design that makes Wi-Fi Direct mandatory simply ships broken on macOS. Bluetooth handles discovery and out-of-band authentication on all three platforms; the actual bulk transfer uses Wi-Fi Direct where available and same-LAN direct everywhere else.

3. **Sync transfers bytes, never UDM re-serialisation.** Aster's core asset is byte-level fidelity backed by Preserve Bag. Synchronising a re-serialised document tree would silently destroy unmodelled bytes. Instead, documents are synchronised as **content-addressed (SHA-256) chunks of the original OPC package**, indexed by part and by Preserve Bag span. The receiver reconstructs the exact original bytes and runs `import_docx` to rebuild its own UDM. **Sync is fidelity-preserving by construction.**

---

## 2. Constraints and Non-Goals

### Invariants that must not be weakened

| ID | Invariant | Enforcement after this change |
|---|---|---|
| P1' | Zero Internet, Zero Cloud, Zero Ambient Listening | Document process: zero network symbols (unchanged). Sync process: deny-list on globally routable destinations + explicit opt-in. |
| P2 | Fidelity is measurable | Sync verifies SHA-256 of every chunk and re-runs `import_docx` coverage gates on the receiver; `Dropped == 0` and 100% package coverage remain mandatory. |
| P3 | The engine is embeddable | `aster-sync` is a separate executable with a narrow IPC boundary; no networking library enters any core target. |
| P4 | Preserve Bag is read-only for unmodelled content | Sync never mutates or merges unmodelled bytes; it copies them verbatim. |

### Explicit non-goals

- No cloud service, no relay server, no NAT traversal, no account, no telemetry
- No real-time collaborative editing (that is a separate CRDT decision, Q5 in the ADR index)
- No automatic merging of conflicting document edits
- No background discovery or always-on listening — sync runs only when the user explicitly opens a sync session or enables a bounded, manual "wait for peer" window

---

## 3. Revised Offline Guarantee and Process Boundary

### 3.1 From "zero sockets" to "scoped local transport"

```text
┌──────────────────────────────────────────────────────────────────────┐
│  Document Process  (aster-writer / asterc / document worker)         │
│  L1-L5 + format adaptation + Preserve Bag                            │
│  ZERO network symbols · unshare -n CI · no Qt Network                │
└─────────────────────────────┬────────────────────────────────────────┘
                              │ local IPC only (socketpair / named pipe)
                              │ messages: ExportPackage / ImportPackage / PrefsDiff
┌─────────────────────────────▼────────────────────────────────────────┐
│  aster-sync  (separate process, opt-in, scoped network policy)        │
│  Pairing · Noise/TLS 1.3 · CAS chunk index · block exchange           │
│  Allowed destinations: loopback, link-local (169.254/16, fe80::/10),  │
│                        Bluetooth RFCOMM/L2CAP, local mDNS              │
│  Denied: any globally routable IPv4/IPv6, HTTP proxy, DNS to WAN      │
└─────────────────────────────┬────────────────────────────────────────┘
                              │
        ┌─────────────────────┼─────────────────────┐
        ▼                     ▼                     ▼
   Bluetooth OOB        Wi-Fi Direct P2P       Same-LAN mDNS+TLS
   (discovery,          (bulk, where OS         (bulk, universal
    pairing, small       exposes P2P API)        baseline)
    prefs)
```

### 3.2 Concrete audit changes

| Gate | Before (ADR-009) | After (ADR-013) |
|---|---|---|
| Symbol scan (`check_symbols.py`) | All binaries must have zero network symbols | **Document targets unchanged**; `aster-sync` is allowed only explicitly whitelisted local APIs |
| `unshare -n` CI | All binaries run with zero network namespace | Document targets unchanged; `aster-sync` runs under `unshare -n` with **only `lo`** and must fail to connect any non-loopback target |
| Runtime guard (`install_offline_guard`) | Abort on any socket creation in every process | Document process: abort on any socket. Sync process: seccomp-bpf / WFP / macOS policy permitting only `AF_BLUETOOTH`, `AF_INET` + `SO_BINDTODEVICE`/link-local checks, and `AF_INET6` link-local |
| Egress test | None needed | New CI test: bind a dummy default route in the test namespace and assert `aster-sync` cannot reach it; runtime assertion on destination address before `connect()` |

The current `offline_guard.cpp` is a skeleton; real interception was already scheduled for the remainder of Phase 0. ADR-013 scopes it cleanly rather than weakening it.

---

## 4. Platform Capability Matrix (Verified 2026-12)

### 4.1 Bluetooth (Qt 6 Bluetooth module)

| Feature | Windows | macOS | Linux (BlueZ 5.x) |
|---|---|---|---|
| Classic Bluetooth (RFCOMM) | ✅ | ✅ | ✅ |
| BLE Central | ✅ | ✅ | ✅ |
| BLE Peripheral | ❌ *not supported by Qt* | ✅ | ✅ |

Implication: **do not require BLE Peripheral role on Windows**. Use Classic RFCOMM or BLE Central on Windows; advertise over BLE Peripheral only where supported. Qt 6.6+ uses `QPermission` for Bluetooth permissions — the application must query them explicitly. On Linux the BlueZ D-Bus backend (default since Qt 6.7, BlueZ ≥ 5.56) removes the `CAP_NET_ADMIN` requirement.

### 4.2 Wi-Fi Direct

| Platform | Third-party API | Notes |
|---|---|---|
| Linux | ✅ | NetworkManager `WifiP2P` D-Bus (`StartFind`, `wifi-p2p` connection) preferred over direct `wpa_supplicant` control |
| Windows | ⚠️ | `Windows.Devices.WiFiDirect` via C++/WinRT + `WfdsSvc` + WHQL WFD driver + `wiFiDirect` capability. `WlanAPI.h` does **not** support P2P (no GO Negotiation / PD frames) |
| macOS | ❌ | No general-purpose Wi-Fi Direct API exposed to third-party apps |

Implication: Wi-Fi Direct is an **opportunistic accelerator**, never a required hop.

### 4.3 Universal baseline

mDNS / DNS-SD advertisement on the local link + TCP loopback-free link-local listener + TLS 1.3 with pinned device certificates works identically on all three desktop platforms and does not require Wi-Fi Direct hardware or drivers. This is the guaranteed transport for bulk transfer.

---

## 5. Three-Tier Transport Ladder

### 5.1 Roles

| Layer | Transport | Payload | Why |
|---|---|---|---|
| Discovery & pairing | Bluetooth Classic / BLE | Device identity, capability list, one-time pairing PSK, 6-digit numeric comparison | Low power, works with no shared LAN, out-of-band authentication property |
| Bulk transfer (preferred) | Wi-Fi Direct P2P | CAS document chunks | 100–250 Mbps, no router needed, where OS supports it |
| Bulk transfer (baseline) | Same-LAN direct | CAS document chunks | Only universally available path; both machines on one router or ad-hoc LAN |

### 5.2 Selection algorithm

```text
1. User explicitly starts a sync session (or accepts an incoming pairing request).
2. Bluetooth discovery finds candidate peers; protocol version and capability bits exchanged.
3. Pairing / re-authentication over Bluetooth (Noise handshake, see §6).
4. If both peers have Wi-Fi Direct capability and P2P group formation succeeds
   → use Wi-Fi Direct link.
   Else if peers share a local IP subnet
   → use same-LAN direct link.
   Else
   → fall back to Bluetooth RFCOMM for preferences only; defer document chunks
     with an explicit "Bigger transfer needs a shared network" message.
5. Bulk transfer always runs over TLS 1.3 (or Noise transport mode) with the
   pinned device key — the link technology is never trusted for confidentiality.
6. On link drop, keep the CAS chunk ledger; resume only missing chunks on reconnect.
```

**No automatic downgrade after a security failure.** If certificate pinning or the Noise handshake fails, the session aborts and requires explicit user action. Transport choice is visible in the UI and never mislabelled ("Wi-Fi Direct" must mean an actual P2P group, not merely same-LAN TCP).

### 5.3 Bandwidth and power policy

Bluetooth is never used for document bulk transfer except as an explicitly confirmed last resort for small files (< 1 MiB). Wi-Fi Direct consumes notably more power; the session UI shows the active transport and offers a manual preference.

---

## 6. Pairing, Identity, and Session Security

### 6.1 Device identity

- Each installation generates a long-term **Ed25519 identity keypair** on first launch.
- Private key stored in OS-protected storage: macOS Keychain (`ThisDeviceOnly`), Windows DPAPI / Credential Manager, Linux Secret Service / libsecret. **Never** in the document directory or a sync folder.
- `Device ID` = SHA-256 fingerprint of the canonical public key, displayed as a short grouped hex string plus a QR code — same trust model as Syncthing's certificate fingerprints, no account or CA.

### 6.2 First pairing (out-of-band authenticated)

Adapted from standard Noise-based local pairing practice:

1. Device A enters "Add device", generates a 128-bit `room_id`, a 256-bit one-time `psk`, TTL 120 s, bound to its local monotonic clock.
2. Device B discovers A over Bluetooth (or scans a QR code displayed by A), obtaining `room_id`, A's public key, and the `psk` through this out-of-band channel.
3. Both execute `Noise_IKpsk2_25519_ChaChaPoly_SHA256`; prologue binds protocol version, `room_id`, and roles. **No business data before handshake completion.**
4. Both sides display a verification fingerprint derived from the handshake transcript. The user confirms on both devices.
5. Only after mutual confirmation do they exchange and persist each other's public key, a `pair_id`, and a sync scope (which folders / preference categories). A pending session that drops can only resume confirmation — **never auto-escalate to active**.
6. The one-time invitation is atomically consumed and destroyed; concurrent candidates cannot overwrite a confirming peer.

Bluetooth LE Secure Connections numeric comparison / OOB pairing is used where available; "Just Works" without MITM protection is rejected for pairing.

### 6.3 Session encryption

- TLS 1.3 with pinned certificate fingerprints (or Noise transport mode) on every bulk link.
- Forward secrecy via fresh ephemeral keys per session; static identity keys are never used as bulk data keys.
- HKDF-SHA256 domain-separated subkeys for discovery, signalling, and data.
- Discovery advertisements carry only short-lived random identifiers, never stable device fingerprints.

---

## 7. Document Data Model: Content-Addressed, Fidelity-Preserving Sync

### 7.1 Why not sync the UDM

The UDM is a **lossy, modelled view** of a document. Unmodelled elements live in the Preserve Bag as exact byte spans. Serialising a UDM to sync would either drop those bytes or require transmitting the entire Preserve Bag anyway — and would risk breaking the invariant that every `document.xml` byte is accounted for. Therefore:

> **The unit of document sync is the original OPC package bytes, chunked by content hash.**

This is the same architectural insight as Preserve Bag itself: *move bytes, not interpretations*.

### 7.2 Chunking and index

```text
Original .docx (OPC ZIP)
  ├── [Content_Types].xml        ──┐
  ├── _rels/.rels                  │  Part-level manifest:
  ├── word/document.xml            │  part_name, size, sha256,
  │     ├── span-0000 (Prolog)     │  zip metadata (compression,
  │     ├── span-0001 (w:p)        │  timestamp, attributes, order)
  │     └── ...                    │
  ├── word/header1.xml             │
  ├── word/_rels/document.xml.rels │
  └── word/media/image1.png      ──┘
                    │
                    ▼  fixed-size chunking (128 KiB default)
       CAS chunks: sha256(content) → bytes
       Chunk list per part: [(offset, length, sha256), ...]
```

- Content-addressed chunks are deduplicated across all documents and across devices (identical template boilerplate, styles, or media transfer once).
- Only chunks whose hash is missing on the receiver are transmitted — a 10 MiB document with one edited paragraph transfers roughly one chunk plus the part manifest.
- ZIP metadata is captured in the part manifest so the receiver can reconstruct a package with identical entry order, compression method, timestamps, and attributes; this preserves the container-level baseline verified by `asterc opc-roundtrip`.
- The chunk index is derived from `OpcPackage` + `PreserveBag`; no parallel document representation needs to be maintained.

### 7.3 Receive path (fidelity gates preserved)

1. Verify each received chunk against its SHA-256; reject on mismatch.
2. Reassemble the OPC package using the part manifest.
3. Run the existing fidelity gates:
   - `asterc opc-inspect` / `opc-roundtrip` → all parts byte-equivalent
   - `asterc docx-import` → `Dropped == 0`, `Spans` complete, `Other parts` complete, `Package` complete, `Preserve Bag` integrity `ok`
4. Only after all gates pass is the file admitted into the user's library.

**Sync never writes a partially verified document into the active library.** Incoming files land in a staging directory and are atomically promoted.

### 7.4 Version vector and conflict handling

Each document carries a per-device version vector (`device_id → monotonic counter`), following the BEP model:

- If A's version dominates B's (or they are equal in content hash) → fast-forward, no conflict.
- If both devices advanced the document independently and content differs → **preserve both**, never overwrite silently:
  - Winner keeps the original filename.
  - The other is stored as `<name>.aster-conflict-<UTC-timestamp>-<device-id>.<ext>` and propagated as a normal file.
  - The user resolves conflicts explicitly in the UI; **no automatic three-way merge of document bytes**, because merging would violate byte-level fidelity of Preserve Bag spans.
- Delete vs. modify: **modification wins** and the deletion is dropped, with a conflict copy retained, matching Syncthing's safe default (avoids accidental data loss).
- Tombstones for deletions are kept for a bounded retention period (configurable, default 90 days) to prevent resurrecting deleted files on reconnect.

---

## 8. Personal Preferences Sync

Preferences are deliberately **separate from documents** — small, structured, and safe to merge at field granularity.

### 8.1 Data model

A versioned key/value store (`prefs.db`, SQLite) with:

| Column | Purpose |
|---|---|
| `scope` | `user` / `device` |
| `key` | Dotted namespace, e.g. `writer.font.default`, `ui.theme`, `calc.precision` |
| `value` | Typed scalar or small JSON blob |
| `hlc` | Hybrid logical clock `(wall_ms, counter, node_id)` — resolves skew without trusted wall clocks |
| `tombstone` | Deletion marker with HLC, retained 30 days |

Merge rule: **per-field Last-Writer-Wins using HLC**, deterministic tie-break on `node_id`. Conflicts on a single preference field are resolved automatically and logged; the loser value is retained in a 30-day rollback history.

### 8.2 Sync classification (privacy boundary)

| Category | Synced? | Rationale |
|---|---|---|
| UI theme, language, toolbar layout, units, default fonts, autocorrect dictionary | ✅ Yes | Genuine personal preference |
| Recent files list (document IDs / relative names) | ✅ Opt-in | May reveal filenames; off by default |
| Absolute file paths, mounted drive letters, printer names | ❌ Never | Machine-specific and potentially sensitive |
| Hardware-bound shortcuts, accessibility device settings | ❌ Never | Device-local |
| Per-document view state (cursor, scroll, zoom) | ⏸ Deferred | Requires document-level CRDT / op transform |

Preferences can sync over Bluetooth alone (typically a few KiB) even when document bulk transfer is deferred — a useful, honest partial-sync mode.

---

## 9. State Machine and Resume

```text
Disabled ──user opts in──► Discovering ──peer found──► Pairing (pending)
                                 │                          │
                                 │                    both confirm
                                 │                          ▼
                                 │                       Active
                                 │                    ↙      │      ↘
                            cancel/timeout      link drop   sync done
                                 │                  │          │
                                 ▼                  ▼          ▼
                              Disabled        Reconnecting   Active (idle)
                                                    │
                                           resume missing chunks
```

- Every operation is idempotent and carries a session ID; duplicate messages are discarded by a local dedup cache.
- A dropped link never discards the chunk ledger. On reconnect, only missing chunks are requested.
- Security failure (pin mismatch, handshake failure, untrusted certificate) transitions to `Disabled` with an explicit diagnostic — no silent retry or downgrade.
- Discovery windows are bounded (default 120 s) and require explicit user action; no persistent background listener.

---

## 10. Phased Delivery and Exit Criteria

| Phase | Deliverable | Exit criterion (testable) |
|---|---|---|
| S0 · Scope & audit | ADR-013..016 agreed; `aster-sync` separate target; scoped offline gates | Document binaries unchanged: 0 network symbols; `unshare -n` CI green; new egress-denial test proves `aster-sync` cannot reach a globally routable address |
| S1 · Identity & pairing | Ed25519 identity in OS key store; Bluetooth discovery; Noise `IKpsk2` pairing + fingerprint | Two devices complete pairing with manual confirmation; MITM / wrong fingerprint / expired invite all rejected; pending drop cannot auto-escalate |
| S2 · Preferences sync | `prefs.db`, HLC field-level LWW, sync/tombstone classification | Concurrent edits on two devices converge to identical state; absolute paths never leave the device; 30-day rollback verified |
| S3 · CAS document sync | `OpcPackage` chunk index, TLS 1.3 pinned link, same-LAN baseline | 100 synthetic + real docx transferred; receiver passes `opc-roundtrip`, `docx-import` (`Dropped=0`, 100% package coverage); 1-paragraph edit on 10 MiB file transfers < 5% of bytes |
| S4 · Wi-Fi Direct accelerator | Linux NetworkManager D-Bus, Windows WinRT adapter; macOS stays on baseline | Where hardware supports it, P2P group forms and bulk transfer runs; macOS and unsupported hardware use same-LAN baseline transparently; UI labels actual transport |
| S5 · Conflict & resume | Version vectors, conflict copies, tombstones, chunk resume | Divergent edits produce both versions, zero silent overwrite; mid-transfer disconnect resumes with exact byte equality |

**Important ordering**: S3 uses the same-LAN baseline before S4 adds Wi-Fi Direct. That way the universal path is proven first and Wi-Fi Direct is a pure accelerator, not a dependency.

---

## 11. Risk Register

| Risk | Impact | Mitigation |
|---|---|---|
| macOS has no Wi-Fi Direct API | High | Same-LAN baseline is the guaranteed path; Wi-Fi Direct explicitly optional |
| Windows Wi-Fi Direct requires WFD-capable driver + `WfdsSvc` | Medium | Runtime capability probe; graceful fallback to same-LAN; no silent mislabelling |
| Bluetooth "Just Works" pairing offers no MITM protection | High | Reject for pairing; require OOB / numeric comparison + Noise `IKpsk2` + fingerprint confirmation |
| Naive socket use reintroduces internet egress and breaks P1 | Critical | Separate process + scoped seccomp/WFP/eBPF policy + CI egress-denial gate; document core symbol scan untouched |
| Syncing UDM instead of bytes destroys Preserve Bag fidelity | Critical | CAS chunks over original OPC bytes; receiver runs full fidelity gates before promotion |
| Simultaneous edits silently overwrite a document | High | Version vectors + conflict copies; no automatic byte-level merge |
| OS key store unavailable in headless / Linux CI | Low | Explicit unsupported-platform error; test-only in-memory keystore behind a compile-time flag |
| mDNS blocked by guest-network isolation | Medium | Manual IP entry / hotspot / ad-hoc LAN; clear diagnostic UI |

---

## 12. References

- Qt Bluetooth platform support and permissions: <https://doc.qt.io/qt-6/qtbluetooth-index.html> (Qt 6.11 docs, 2026)
- Windows `Windows.Devices.WiFiDirect` and `WlanAPI.h` P2P boundary: Microsoft Windows SDK docs; `WfdsSvc` / WFD driver requirement
- Linux Wi-Fi P2P via NetworkManager / `wpa_supplicant` D-Bus: <https://w1.fi/cgit/hostap/plain/wpa_supplicant/doc/docbook/wpa_supplicant_ctrl.dbus.xml>
- Noise Protocol Framework: <https://noiseprotocol.org>
- Bluetooth LE Secure Connections pairing modes (OOB / numeric comparison): <https://www.bluetooth.com/blog/bluetooth-pairing-part-4/>
- Syncthing Block Exchange Protocol v1 (TLS 1.3, version vectors, 128 KiB blocks, conflict copies): <https://docs.syncthing.net/specs/bep-v1> and <https://docs.syncthing.net/users/syncing.html>
- Existing Aster design: [ADR-005 Preserve Bag](../adr/ADR-005-preserve-bag.md), [ADR-009 Offline Guarantees](../adr/ADR-009-offline-by-construction.md), [Fidelity Matrix](../fidelity-matrix.md)
