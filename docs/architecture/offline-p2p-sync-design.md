# Aster Offline P2P Sync — Architecture Design (Cross-Platform Unified)

- **Status**: Proposed (design only; no sync code landed yet)
- **Date**: 2026-12-27 (revised for the hard constraint: **all three desktop platforms must be unified**)
- **Scope**: Cross-device synchronisation of document data and personal preferences over Bluetooth and local Wi-Fi, **without any internet, cloud, relay, or account**
- **Related ADRs**: [ADR-013](../adr/ADR-013-offline-scope.md), [ADR-014](../adr/ADR-014-local-transport-ladder.md), [ADR-015](../adr/ADR-015-content-addressed-sync.md), [ADR-016](../adr/ADR-016-pairing-and-conflicts.md)
- **Supersedes in part**: [ADR-009](../adr/ADR-009-offline-by-construction.md) (offline guarantee scope)

---

## 1. TL;DR — The Four Decisions That Shape Everything

1. **Unification is a hard constraint, so the baseline must consist only of capabilities all three platforms share.** Windows, macOS, and Linux all support **Bluetooth Classic RFCOMM** (Qt Bluetooth) and **same-LAN mDNS/DNS-SD + TLS 1.3**. They do **not** all support Wi-Fi Direct P2P (macOS exposes no third-party API; AirDrop's Bluetooth+Wi-Fi hybrid is Apple-ecosystem-only) or BLE Peripheral (Qt does not support it on Windows). Therefore the **unified baseline is two tiers**:

   | Tier | Unified role | Windows | macOS | Linux |
   |---|---|---|---|---|
   | Bluetooth Classic RFCOMM | Discovery · OOB pairing · small preference sync | ✅ | ✅ | ✅ |
   | Same-LAN direct (mDNS + TLS 1.3) | **All document data** (CAS chunks) | ✅ | ✅ | ✅ |
   | Wi-Fi Direct P2P | *Optional platform accelerator — not part of the unified baseline* | ⚠️ WinRT + WFD driver | ❌ no API | ✅ NetworkManager D-Bus |

   **Every user-visible flow, protocol message, file format, conflict rule, and exit criterion is identical on all three platforms.** Platform-specific accelerators are prohibited from entering the baseline or changing the UX.

2. **"No router" is solved uniformly without Wi-Fi Direct.** When two machines are not on the same LAN, Aster shows one identical cross-platform guide: *"Turn on a mobile hotspot on one device (or use a phone hotspot / Internet Sharing)"*. Once both devices share that temporary Wi-Fi network, the **same** mDNS + TLS 1.3 baseline transfers data at full Wi-Fi speed. The transport layer does not care whether the LAN comes from a router, a laptop hotspot, or a phone hotspot — so the user gets routerless direct sync with identical behaviour on Windows, macOS, and Linux.

3. **This refines "offline", not the product's promise.** ADR-009 currently forbids `socket` / `connect` / `QtNetwork` in every binary. A local-only sync channel cannot be built under that rule. We split the guarantee: the document core (L1–L5 + format adaptation) keeps **zero network symbols and unchanged `unshare -n` CI gates**; sync lives in a **separate `aster-sync` process** permitted only loopback / link-local / Bluetooth, with a CI egress-denial test proving no globally routable destination is reachable. The promise becomes **"Zero Internet, Zero Cloud, Zero Ambient Listening"**.

4. **Sync transfers bytes, never UDM re-serialisation.** Documents are synchronised as **content-addressed (SHA-256) chunks of the original OPC package**, indexed by part and Preserve Bag span. The receiver reconstructs exact original bytes and runs `import_docx` locally. **Sync is fidelity-preserving by construction.**

---

## 2. Uniformity Contract (Non-Negotiable)

| ID | Requirement | Verification |
|---|---|---|
| **U1 · Unified wire protocol** | One protocol version, one CAS chunk format, one Noise handshake, one TLS 1.3 profile, one version-vector / conflict rule across all platforms | A single protocol conformance test suite runs on all three OSes; no `#ifdef` branches in protocol encoding |
| **U2 · Unified user flow** | Discovery → pairing → fingerprint confirmation → scope selection → transfer → conflict review is a single UI flow, with identical copy and identical capabilities | UI flow checklist passes identically on Win / macOS / Linux; no platform-specific "feature unavailable" state in the baseline |
| **U3 · Unified baseline transport** | Exactly two baseline transports: Bluetooth Classic RFCOMM + same-LAN mDNS/TLS 1.3. No platform-exclusive API is required for any baseline feature | Six-platform-pair matrix (§5.3) all green; disabling optional accelerators changes nothing |
| **U4 · Unified exit criteria** | Same S0–S5 gates apply to every platform pair; a release is blocked if any pair fails | CI + hardware matrix results published together, per pair |

**Architectural rule**: platform-specific code is confined to OS adapters *below* `ILinkTransport`, and an optional accelerator may only be added if it implements the exact same `ILinkTransport` contract and never surfaces a new UI state that other platforms lack.

---

## 3. Constraints and Non-Goals

### Invariants that must not be weakened

| ID | Invariant | Enforcement after this change |
|---|---|---|
| P1' | Zero Internet, Zero Cloud, Zero Ambient Listening | Document process: zero network symbols (unchanged). Sync process: deny-list on globally routable destinations + explicit opt-in |
| P2 | Fidelity is measurable | Sync verifies SHA-256 of every chunk and re-runs `import_docx` coverage gates on the receiver; `Dropped == 0` and 100% package coverage remain mandatory |
| P3 | The engine is embeddable | `aster-sync` is a separate executable with a narrow IPC boundary; no networking library enters any core target |
| P4 | Preserve Bag is read-only for unmodelled content | Sync never mutates or merges unmodelled bytes; it copies them verbatim |

### Explicit non-goals

- No cloud service, no relay server, no NAT traversal, no account, no telemetry
- No real-time collaborative editing (separate CRDT decision, Q5 in the ADR index)
- No automatic merging of conflicting document edits
- No background discovery or always-on listening — sync runs only when the user explicitly opens a session or enables a bounded, manual "wait for peer" window
- **No platform-exclusive transport in the release baseline**

---

## 4. Revised Offline Guarantee and Process Boundary

### 4.1 Process isolation

```text
┌──────────────────────────────────────────────────────────────────────┐
│  Document Process  (aster-writer / asterc / document worker)         │
│  L1-L5 + format adaptation + Preserve Bag + UDM                      │
│  ZERO network symbols · unshare -n CI · no Qt Network                │
└─────────────────────────────┬────────────────────────────────────────┘
                              │ local IPC only (socketpair / named pipe)
                              │ ExportPackage / ImportPackage / PrefsDiff
┌─────────────────────────────▼────────────────────────────────────────┐
│  aster-sync  (separate process, opt-in, scoped network policy)        │
│  Pairing · Noise/TLS 1.3 · CAS chunk index · unified link state       │
│  Allowed: loopback, link-local (169.254/16, fe80::/10), Bluetooth,    │
│           local mDNS  |  Denied: any globally routable destination    │
└─────────────────────────────┬────────────────────────────────────────┘
                              │
        ┌─────────────────────┴─────────────────────┐
        ▼                                           ▼
  Bluetooth Classic RFCOMM                  Same-LAN mDNS + TLS 1.3
  (identical on Win / macOS / Linux)         (identical on Win / macOS / Linux)
  discovery · pairing · small prefs          ALL document CAS chunks
                                             LAN = router OR user hotspot
```

### 4.2 Concrete audit changes

| Gate | Before (ADR-009) | After (ADR-013) |
|---|---|---|
| Symbol scan (`check_symbols.py`) | All binaries must have zero network symbols | **Document targets unchanged**; `aster-sync` allowed only explicitly whitelisted local APIs |
| `unshare -n` CI | All binaries run with zero network namespace | Document targets unchanged; `aster-sync` runs under `unshare -n` with **only `lo`** and must fail to connect any non-loopback target |
| Runtime guard (`install_offline_guard`) | Abort on any socket creation in every process | Document process: abort on any socket. Sync process: seccomp-bpf / WFP / macOS policy permitting only `AF_BLUETOOTH` + link-local `AF_INET`/`AF_INET6` |
| Egress test | None needed | New CI test: bind a dummy default route in the test namespace and assert `aster-sync` cannot reach it; pre-`connect()` destination check |

The current `offline_guard.cpp` is a skeleton; real interception was already scheduled for the remainder of Phase 0. ADR-013 scopes it cleanly rather than weakening it.

---

## 5. Unified Transport Baseline

### 5.1 Platform capability facts (verified 2026-12)

| Capability | Windows | macOS | Linux | In unified baseline? |
|---|---|---|---|---|
| Bluetooth Classic (RFCOMM) via Qt Bluetooth | ✅ | ✅ | ✅ (BlueZ 5.x) | **✅ Yes** |
| BLE Central via Qt Bluetooth | ✅ | ✅ | ✅ | Optional (equivalent role to Classic) |
| BLE Peripheral via Qt Bluetooth | ❌ Qt unsupported | ✅ | ✅ | **No** — would break Windows |
| Wi-Fi Direct P2P third-party API | ⚠️ WinRT `Windows.Devices.WiFiDirect` + `WfdsSvc` + WFD driver | ❌ **No third-party API** (AirDrop/AirPrint only; hybrid transfer is Apple-only) | ✅ NetworkManager / `wpa_supplicant` D-Bus | **No** — would break macOS |
| Same-LAN mDNS + TLS 1.3 | ✅ | ✅ | ✅ | **✅ Yes** |

`WlanAPI.h` on Windows does not expose P2P discovery or GO Negotiation. macOS Sequoia's Bluetooth+Wi-Fi hybrid transfer is restricted to Apple devices. Any baseline that depends on Wi-Fi Direct cannot be unified.

### 5.2 The single unified session flow

1. User explicitly starts a sync session on either device (no persistent listener).
2. **Bluetooth Classic RFCOMM** discovers nearby Aster devices using a fixed service UUID; both devices exchange protocol version, capability bits, and pairing invitation.
3. **Out-of-band authenticated pairing**: Noise `IKpsk2` over the Bluetooth link + 6-digit numeric comparison + handshake-derived fingerprint confirmed on both sides (§6).
4. **LAN check**: if both devices are on a shared local subnet, mDNS advertises the pinned device ID and the bulk link opens directly.
5. **Routerless case (identical on all three OSes)**: if no shared LAN exists, the UI shows one identical guide — *"Enable a hotspot on one computer (Windows Mobile Hotspot / macOS Internet Sharing / Linux `nmcli dev wifi hotspot`) or connect both to a phone hotspot, then click Retry"*. Bluetooth pairing state is preserved while waiting, so no re-pairing is needed.
6. **Bulk transfer**: all document CAS chunks travel over same-LAN TLS 1.3 with pinned device certificates. Preferences may also sync over Bluetooth when no LAN is available (a small, honest partial-sync mode).
7. Every message, state, error code, and UI string is shared across platforms; only the OS-level hotspot instructions are localised text, not a different feature.

### 5.3 Unified acceptance matrix (all six pairs required for release)

| Pair | Baseline result required |
|---|---|
| Windows ↔ Windows | Bluetooth pairing + same-LAN CAS sync + conflict copies |
| Windows ↔ macOS | Same |
| Windows ↔ Linux | Same |
| macOS ↔ macOS | Same |
| macOS ↔ Linux | Same |
| Linux ↔ Linux | Same |

All six pairs execute the **same** S0–S5 exit criteria. If any pair fails, the release is blocked. Optional Wi-Fi Direct acceleration is excluded from this gate so that its absence on macOS or driver-limited Windows never affects certification.

### 5.4 Optional accelerator (post-baseline, non-unifying)

After the unified baseline ships, a **Wi-Fi Direct accelerator** may be added behind the same `ILinkTransport` interface on Linux (`NetworkManager` WifiP2P D-Bus) and capable Windows (`Windows.Devices.WiFiDirect` via C++/WinRT). It must:
- use the identical CAS chunk protocol and Noise/TLS pinned identity,
- be auto-selected only when both peers report capability and P2P group formation succeeds,
- fail transparently back to the unified same-LAN baseline,
- **never** introduce a UI state or feature unavailable on macOS.

It is tracked as **S6 (optional)** and is not part of the unified release contract.

---

## 6. Pairing, Identity, and Session Security

### 6.1 Device identity

- Long-term **Ed25519 identity keypair** generated on first launch; private key in OS-protected storage (macOS Keychain `ThisDeviceOnly`, Windows DPAPI / Credential Manager, Linux Secret Service / libsecret), never in the document directory.
- `Device ID` = SHA-256 fingerprint of the canonical public key, shown as grouped hex + QR code — no account or CA.

### 6.2 First pairing (out-of-band authenticated)

1. Device A enters "Add device", generates a 128-bit `room_id` and 256-bit one-time `psk`, TTL 120 s, bound to its local monotonic clock.
2. Device B discovers A over Bluetooth Classic RFCOMM (or scans A's QR code), obtaining `room_id`, A's public key, and the `psk` out of band.
3. Both execute `Noise_IKpsk2_25519_ChaChaPoly_SHA256`; prologue binds protocol version, `room_id`, and roles. **No business data before handshake completion.**
4. Both display a **verification fingerprint derived from the handshake transcript** and require explicit confirmation on both devices.
5. Only after mutual confirmation are long-term public keys, `pair_id`, and sync scope persisted. A dropped pending session can only resume confirmation — **never auto-escalate to active**. Invitations are single-use and atomically consumed.
6. On reconnection, fresh ephemeral keys with pinned public keys from the active ACL; no 0-RTT data. Bluetooth "Just Works" without MITM protection is rejected for pairing.

### 6.3 Session encryption

- TLS 1.3 with pinned certificate fingerprints on the same-LAN bulk link; HKDF-SHA256 domain-separated subkeys; PFS via fresh ephemeral keys per session.
- Discovery advertisements carry only short-lived random identifiers, never stable device fingerprints.

---

## 7. Document Data Model: Content-Addressed, Fidelity-Preserving Sync

### 7.1 Why not sync the UDM

The UDM is a **lossy, modelled view**. Unmodelled elements live in the Preserve Bag as exact byte spans. Syncing a re-serialised UDM would destroy those bytes. Therefore:

> **The unit of document sync is the original OPC package bytes, chunked by content hash.**

### 7.2 Chunking and index

```text
Original .docx (OPC ZIP)
  ├── [Content_Types].xml        ──┐
  ├── _rels/.rels                  │  Part manifest:
  ├── word/document.xml            │  part_name, size, sha256,
  │     ├── span-0000 (Prolog)     │  zip metadata (compression,
  │     ├── span-0001 (w:p)        │  timestamp, attributes, order)
  │     └── ...                    │
  ├── word/header1.xml             │
  └── word/media/image1.png      ──┘
                    │
                    ▼  fixed-size chunking (128 KiB default)
       CAS chunks: sha256(content) → bytes
```

- Deduplicated across all documents and devices (identical boilerplate, styles, media transfer once).
- A one-paragraph edit in a 10 MiB document transfers roughly one chunk plus the part manifest.
- Derived directly from `OpcPackage` + `PreserveBag`; no parallel document representation.

### 7.3 Receive path (fidelity gates preserved)

1. Verify each chunk against its SHA-256; reject on mismatch.
2. Reassemble the OPC package using the manifest, preserving ZIP metadata.
3. Run existing gates: `opc-roundtrip` (all parts byte-equivalent) and `docx-import` (`Dropped == 0`, span / other-part / package coverage complete, Preserve Bag integrity `ok`).
4. Only then atomically promote the file from staging into the user's library. **A partially verified document never enters the active library.**

### 7.4 Version vector and conflict handling

Per-device version vector (`device_id → monotonic counter`), following Syncthing BEP:

- Dominating or identical version → fast-forward, no conflict.
- Divergent edits with differing content → **preserve both**: winner keeps the filename, the other becomes `<name>.aster-conflict-<UTC>-<device>.<ext>` and propagates normally. **No automatic byte-level merge** — it would violate Preserve Bag fidelity.
- Delete vs. modify → **modification wins** with a conflict copy retained.
- Deletion tombstones retained (default 90 days) to prevent resurrection on reconnect.

---

## 8. Personal Preferences Sync

Preferences are separate from documents — small, structured, safe to merge at field granularity.

| Column | Purpose |
|---|---|
| `scope` | `user` / `device` |
| `key` | Dotted namespace, e.g. `writer.font.default`, `ui.theme` |
| `value` | Typed scalar or small JSON blob |
| `hlc` | Hybrid logical clock `(wall_ms, counter, node_id)` |
| `tombstone` | Deletion marker with HLC, retained 30 days |

Merge rule: **field-level Last-Writer-Wins using HLC**, deterministic tie-break on `node_id`; loser values retained in a 30-day rollback history.

| Category | Synced? | Rationale |
|---|---|---|
| Theme, language, toolbar layout, units, default fonts, autocorrect dictionary | ✅ Yes | Genuine personal preference |
| Recent files list (IDs / relative names) | ✅ Opt-in (off by default) | May reveal filenames |
| Absolute paths, drive letters, printer names | ❌ Never | Machine-specific and sensitive |
| Hardware-bound shortcuts, accessibility device settings | ❌ Never | Device-local |
| Per-document view state (cursor, scroll, zoom) | ⏸ Deferred | Needs document-level CRDT / op transform |

Preferences can sync over Bluetooth alone when no LAN is available — an honest partial-sync mode identical on all three platforms.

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
                                       wait for shared LAN (hotspot guide)
                                                    │
                                           resume missing chunks
```

- Every operation is idempotent with a session ID; duplicate messages discarded by local dedup cache.
- Link drop keeps the chunk ledger; only missing chunks are requested on reconnect.
- Security failure transitions to `Disabled` with an explicit diagnostic — no silent retry or downgrade.
- Discovery windows are bounded (default 120 s) and user-initiated.

---

## 10. Phased Delivery and Exit Criteria (Unified)

| Phase | Deliverable | Exit criterion (testable, identical on all platforms) |
|---|---|---|
| S0 · Scope & audit | ADR-013..016 approved; `aster-sync` separate target; scoped offline gates | Document binaries unchanged: 0 network symbols; `unshare -n` CI green; egress-denial test proves `aster-sync` cannot reach a globally routable address |
| S1 · Identity & pairing | Ed25519 identity in OS key store; Bluetooth Classic discovery; Noise `IKpsk2` pairing + fingerprint | All six platform pairs complete pairing with manual confirmation; MITM / wrong fingerprint / expired invite rejected |
| S2 · Preferences sync | `prefs.db`, HLC field-level LWW, sync/device classification | Concurrent edits converge identically on all six pairs; `device`-scoped settings never leave the machine; 30-day rollback verified |
| S3 · Unified CAS document sync | Part manifest, 128 KiB CAS chunks, same-LAN mDNS + TLS 1.3 pinned link | All six pairs: 100 synthetic + real docx transferred; receiver passes `opc-roundtrip` + `docx-import` (`Dropped=0`, 100% package coverage); 1-paragraph edit on 10 MiB docx transfers < 5% of bytes |
| S4 · Unified routerless guide | Identical hotspot / shared-LAN setup guidance across Win / macOS / Linux | On all six pairs, two machines with no router reach full bulk sync via one identical user flow; pairing survives the wait; no platform-specific feature state |
| S5 · Conflict & resume | Version vectors, conflict copies, tombstones, chunk resume | All six pairs: divergent edits preserve both versions, zero silent overwrite; mid-transfer disconnect resumes with exact byte equality |
| S6 · *Optional* Wi-Fi Direct accelerator | Linux D-Bus / Windows WinRT behind same `ILinkTransport` | Uses identical protocol and UI; transparent fallback to S3 baseline; **excluded from unified release gate** |

**Ordering**: the universal baseline (S3) and the routerless guide (S4) are proven before any platform accelerator (S6). Unification is therefore structural, not aspirational.

---

## 11. Risk Register

| Risk | Impact | Mitigation |
|---|---|---|
| macOS has no Wi-Fi Direct / Windows needs WFD driver | High | Excluded from baseline; unified Bluetooth + same-LAN path works everywhere |
| Users expect "no hotspot at all" routerless sync | Medium | Unified hotspot guide is honest and identical across OSes; Bluetooth pairing persists during setup; Wi-Fi Direct added later where supported |
| Bluetooth "Just Works" offers no MITM protection | High | Reject for pairing; require OOB / numeric comparison + Noise `IKpsk2` + fingerprint confirmation |
| Naive socket use reintroduces internet egress and breaks P1 | Critical | Separate process + scoped seccomp/WFP/eBPF policy + CI egress-denial gate; document core symbol scan untouched |
| Syncing UDM instead of bytes destroys Preserve Bag fidelity | Critical | CAS chunks over original OPC bytes; receiver runs full fidelity gates before promotion |
| Simultaneous edits silently overwrite a document | High | Version vectors + conflict copies; no automatic byte-level merge |
| mDNS blocked by guest-network isolation | Medium | Unified manual peer IP / hotspot guidance; clear diagnostic UI identical on all platforms |
| OS keystore unavailable in headless / Linux CI | Low | Explicit unsupported-platform error; test-only in-memory keystore behind a compile-time flag |

---

## 12. References

- Qt Bluetooth platform support and permissions: <https://doc.qt.io/qt-6/qtbluetooth-index.html> (Qt 6.11 docs, 2026) — Classic Bluetooth supported on Windows/macOS/Linux; BLE Peripheral unsupported on Windows
- macOS AirDrop Bluetooth+Wi-Fi hybrid transfer is Apple-ecosystem-only: Apple platform documentation / macOS Sequoia AirDrop behaviour (2026)
- Windows `Windows.Devices.WiFiDirect` and `WlanAPI.h` P2P boundary: Microsoft Windows SDK docs; `WfdsSvc` / WFD driver requirement
- Linux Wi-Fi P2P via NetworkManager / `wpa_supplicant` D-Bus: <https://w1.fi/cgit/hostap/plain/wpa_supplicant/doc/docbook/wpa_supplicant_ctrl.dbus.xml>
- Noise Protocol Framework: <https://noiseprotocol.org>
- Bluetooth LE Secure Connections pairing modes (OOB / numeric comparison): <https://www.bluetooth.com/blog/bluetooth-pairing-part-4/>
- Syncthing Block Exchange Protocol v1 (TLS 1.3, version vectors, 128 KiB blocks, conflict copies): <https://docs.syncthing.net/specs/bep-v1> and <https://docs.syncthing.net/users/syncing.html>
- Existing Aster design: [ADR-005 Preserve Bag](../adr/ADR-005-preserve-bag.md), [ADR-009 Offline Guarantees](../adr/ADR-009-offline-by-construction.md), [Fidelity Matrix](../fidelity-matrix.md)
