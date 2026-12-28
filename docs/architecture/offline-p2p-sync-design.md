# Aster Offline P2P Sync — Architecture Design (LocalSend-Inspired, Cross-Platform Unified)

- **Status**: Proposed (design only; no sync code landed yet)
- **Date**: 2026-12-27 (revised after studying LocalSend Protocol v2.2)
- **Scope**: Cross-device synchronisation of document data and personal preferences over local Wi-Fi (LAN) and Bluetooth, **without any internet, cloud, relay, or account**
- **Related ADRs**: [ADR-013](../adr/ADR-013-offline-scope.md), [ADR-014](../adr/ADR-014-local-transport-ladder.md), [ADR-015](../adr/ADR-015-content-addressed-sync.md), [ADR-016](../adr/ADR-016-pairing-and-conflicts.md)
- **Supersedes in part**: [ADR-009](../adr/ADR-009-offline-by-construction.md) (offline guarantee scope)

---

## 1. TL;DR — Why LocalSend Changes the Design

LocalSend (Apache-2.0, 100k+ stars, Flutter UI + Rust core, Windows/macOS/Linux/Android/iOS) solved the exact cross-platform problem we face by **deliberately avoiding Bluetooth and Wi-Fi Direct** and building on a single shared LAN protocol. Its public protocol spec and 2026 security reviews make the design choices concrete:

| Observation from LocalSend | Consequence for Aster |
|---|---|
| One LAN protocol works identically on Win / macOS / Linux / Android / iOS | **Adopt a LocalSend-style LAN protocol as the unified baseline** — no platform-fragmented P2P API |
| Bluetooth measured ~0.8 MB/s vs LAN ~98 MB/s (1 GB in ~10 s) | **Bluetooth is demoted from a data tier to an out-of-band / bootstrap channel**; document chunks always go over LAN |
| Wi-Fi Direct has no macOS third-party API and driver-dependent Windows support | **Excluded from baseline**; optional accelerator only (S6) |
| Self-signed ECDSA cert per device + mTLS + certificate public-key pinning (TOFU) + optional PIN | **Reuse as the identity/trust model**, but strengthen with Bluetooth OOB fingerprint exchange and **no plaintext HTTP fallback** |
| UDP multicast `224.0.0.167:53317` + subnet-scan fallback `POST /api/localsend/v2/register` | **Reuse the two-stage discovery pattern** (plus explicit IP entry as third fallback) |
| `prepare-upload` → `sessionId` + per-file `token` → streaming `upload` → `cancel`; SHA-256 checksum, 409 single-session, nonce LRU | **Reuse the session/token/anti-replay semantics**, applied to CAS chunks instead of whole files |

**The resulting architecture**:

```text
Unified baseline (identical on Win / macOS / Linux):
  LocalSend-style LAN REST/mTLS protocol  ──►  ALL document CAS chunks + preferences

Bluetooth (Classic RFCOMM, also identical on all three):
  Out-of-band fingerprint exchange (closes TOFU first-contact gap)
  + small preference sync + routerless hotspot guidance
  (no document bulk transfer)

Wi-Fi Direct: optional S6 accelerator, same protocol, no new UI, not release-gated
```

**Aster's added value over LocalSend** (which is a one-shot file sender, not a sync engine):
1. **CAS 128 KiB content-addressed chunks** — a one-paragraph edit transfers ~1 chunk, not the whole 10 MiB file
2. **Fidelity gates on receipt** — `opc-roundtrip` + `docx-import` (`Dropped=0`, 100% package coverage) before promotion
3. **Version vectors + conflict copies** — bidirectional convergence with zero silent overwrite
4. **Field-level HLC preference merge** + `device`-scoped settings that never leave the machine
5. **Strict offline audit** — scoped egress policy + CI egress-denial test; no plaintext HTTP browser-link mode

---

## 2. Uniformity Contract (Non-Negotiable)

| ID | Requirement | Verification |
|---|---|---|
| **U1 · Unified wire protocol** | One protocol version, one CAS chunk format, one mTLS profile, one version-vector / conflict rule across all platforms | Single protocol conformance suite on all three OSes; no `#ifdef` branches in protocol encoding |
| **U2 · Unified user flow** | Discovery → pairing / PIN → scope selection → transfer → conflict review is one UI flow | Identical UI checklist on Win / macOS / Linux; no platform-specific "feature unavailable" state |
| **U3 · Unified baseline transport** | LAN mTLS REST + Bluetooth Classic RFCOMM (OOB/bootstrap only); no platform-exclusive API in the baseline | Six platform pairs (§5.3) all green with optional accelerators disabled |
| **U4 · Unified exit criteria** | Same S0–S5 gates on every platform pair | Release blocked if any pair fails |

Platform-specific code is confined to OS adapters below `ILinkTransport`; an optional accelerator may only be added if it implements the exact same contract and never surfaces a new UI state.

---

## 3. Constraints and Non-Goals

| ID | Invariant | Enforcement |
|---|---|---|
| P1' | Zero Internet, Zero Cloud, Zero Ambient Listening | Document core: zero network symbols (unchanged). Sync process: deny-list on globally routable destinations + explicit opt-in |
| P2 | Fidelity is measurable | SHA-256 per chunk + `opc-roundtrip` + `docx-import` coverage gates on receiver; `Dropped == 0` mandatory |
| P3 | The engine is embeddable | `aster-sync` is a separate executable behind local IPC; no networking library enters core targets |
| P4 | Preserve Bag is read-only for unmodelled content | Sync copies exact bytes; never merges unmodelled spans |

**Non-goals**: no cloud/relay/NAT traversal/account/telemetry; no real-time collaborative editing (separate CRDT decision, Q5); no automatic byte-level merge of conflicting documents; no persistent background listener; **no plaintext HTTP fallback** (LocalSend offers one for browser link sharing; Aster does not need it and forbids it); **no platform-exclusive transport in the release baseline**.

---

## 4. Revised Offline Guarantee and Process Boundary

```text
┌──────────────────────────────────────────────────────────────────────┐
│  Document Process  (aster-writer / asterc / document worker)         │
│  L1-L5 + format adaptation + Preserve Bag + UDM                      │
│  ZERO network symbols · unshare -n CI · no Qt Network                │
└─────────────────────────────┬────────────────────────────────────────┘
                              │ local IPC only (socketpair / named pipe)
                              │ ExportPackage / ImportPackage / PrefsDiff
┌─────────────────────────────▼────────────────────────────────────────┐
│  aster-sync  (separate opt-in process, scoped local egress policy)    │
│  ECDSA self-signed mTLS · cert pinning · PIN · CAS chunk ledger       │
│  Allowed: link-local / LAN interfaces, loopback, Bluetooth           │
│  Denied: any globally routable destination, WAN DNS, HTTP proxy       │
└─────────────────────────────┬────────────────────────────────────────┘
                              │
        ┌─────────────────────┴──────────────────────┐
        ▼                                            ▼
  LAN mTLS REST (baseline)                   Bluetooth Classic RFCOMM
  UDP multicast + subnet scan                 OOB fingerprint + PIN
  ALL document chunks + prefs                 small prefs + hotspot guide
  identical on Win / macOS / Linux            identical on Win / macOS / Linux
```

| Gate | Before (ADR-009) | After (ADR-013) |
|---|---|---|
| Symbol scan | All binaries zero network symbols | **Document targets unchanged**; `aster-sync` whitelisted local APIs only |
| `unshare -n` CI | All binaries with zero network namespace | Document targets unchanged; `aster-sync` with `lo` only, must fail non-loopback connect |
| Runtime guard | Abort on any socket in every process | Document process: abort on any socket. Sync process: seccomp-bpf / WFP / macOS policy limited to link-local + `AF_BLUETOOTH` |
| Egress test | None | New CI test with dummy default route: `aster-sync` must fail to reach it; pre-`connect()` destination check |

---

## 5. Unified Transport Protocol (LocalSend-Inspired)

### 5.1 Platform capability facts (verified 2026-12)

| Capability | Windows | macOS | Linux | In unified baseline? |
|---|---|---|---|---|
| LAN UDP multicast + HTTPS/mTLS REST | ✅ | ✅ | ✅ | **✅ Yes — all data** |
| Bluetooth Classic RFCOMM (Qt Bluetooth) | ✅ | ✅ | ✅ (BlueZ 5.x) | **✅ Yes — OOB / bootstrap only** |
| BLE Peripheral (Qt Bluetooth) | ❌ Qt unsupported | ✅ | ✅ | No |
| Wi-Fi Direct P2P third-party API | ⚠️ WinRT + WFD driver | ❌ no API (AirDrop/AirPrint only) | ✅ NetworkManager D-Bus | No (optional S6) |

### 5.2 Discovery, session, and transfer semantics

Following [LocalSend Protocol v2.2](https://github.com/localsend/protocol):

1. **Discovery (two-stage + manual)**:
   - UDP multicast announcement on `224.0.0.167:53317` carrying `alias`, `protocol_version`, `device_type`, `port`, `fingerprint` (certificate SHA-256), `capabilities`. Peers respond via TCP `POST /api/aster/v1/register` (with UDP fallback).
   - **Fallback**: if multicast is blocked (guest Wi-Fi, VPN), scan local subnet IPs with the same `register` endpoint.
   - **Third fallback**: manual IP entry — identical on all three platforms.
   - Discovery advertisements carry only short-lived identifiers, never stable device secrets; discovery is bounded and user-initiated (no persistent listener).
2. **Trust / pairing (mTLS + OOB + PIN)**:
   - Each device generates an ECDSA self-signed certificate on first launch; private key in OS-protected storage (Keychain `ThisDeviceOnly` / DPAPI / libsecret).
   - **Mutual TLS** (both client and server present certificates), no CA chain; certificate public-key is pinned on first contact (TOFU), with SHA-256 fingerprint as Device ID. Certificate change requires explicit re-confirmation.
   - **Bluetooth OOB strengthens first contact**: the two devices exchange certificate fingerprints over Bluetooth Classic RFCOMM with 6-digit numeric comparison, closing LocalSend's first-handshake TOFU window. On subsequent sessions, LAN mTLS pinning alone suffices.
   - **Optional PIN** on `prepare-sync`, matching LocalSend's anti-stranger-delivery model; mandatory on untrusted networks. No plaintext HTTP mode.
3. **Session and chunk transfer**:
   - `POST /api/aster/v1/prepare-sync` carries device info, part manifest + missing CAS chunk hash list, version vector, and optional PIN. Receiver accepts / partially accepts / rejects and issues `sessionId` + per-chunk `token`.
   - `POST /api/aster/v1/chunk?sessionId=&hash=&token=` streams each missing chunk, verified against its SHA-256. Only **one session at a time** (409 on conflict), nonce LRU cache for replay protection, `cancel` endpoint for explicit abort.
   - Preferences travel as a small `PrefsDiff` message in the same session (or over Bluetooth alone when LAN is unavailable).
4. **Receive gates**: after all chunks arrive, reassemble the OPC package from the part manifest and run `opc-roundtrip` + `docx-import` (`Dropped=0`, 100% package coverage, Preserve Bag integrity `ok`) before atomically promoting from staging to the library. **A bad checksum or failed fidelity gate rejects the entire session — never leaves a corrupt file** (stronger than LocalSend's post-write 422 behaviour).

### 5.3 Routerless direct sync (uniform across all three OSes)

When no shared LAN exists, all three platforms show the **same** hotspot guide (Windows Mobile Hotspot / macOS Internet Sharing / Linux `nmcli dev wifi hotspot` / phone hotspot). Once both devices share that temporary Wi-Fi, the identical LAN mTLS protocol transfers all chunks at full Wi-Fi speed. Bluetooth pairing / OOB state is retained while waiting, so no re-pairing is needed. Network binding is restricted to link-local/LAN interfaces with an explicit interface whitelist to avoid VPN / Docker bridge exposure (a known LocalSend pitfall).

### 5.4 Unified acceptance matrix (release gate)

All six pairs must pass S0–S5 with the **same** protocol and UI: Win↔Win, Win↔macOS, Win↔Linux, macOS↔macOS, macOS↔Linux, Linux↔Linux. Optional Wi-Fi Direct acceleration (S6) is excluded from this gate.

### 5.5 Optional accelerator (post-baseline, non-unifying)

After S5, a Wi-Fi Direct accelerator may be added on Linux (NetworkManager D-Bus) and capable Windows (WinRT) behind the same `ILinkTransport` contract, using the identical REST/mTLS/CAS protocol, transparent fallback to LAN, and no new UI state. It is never required for any unified feature.

---

## 6. Document Data Model: Content-Addressed, Fidelity-Preserving Sync

### 6.1 Why not sync the UDM

The UDM is a lossy modelled view; unmodelled elements live in the Preserve Bag as exact byte spans. Syncing re-serialised UDM would destroy those bytes. Therefore **the unit of sync is the original OPC package bytes, chunked by content hash**.

### 6.2 Chunking and index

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

Deduplicated globally across documents and devices; a one-paragraph edit in a 10 MiB file transfers roughly one chunk plus the manifest. Derived directly from `OpcPackage` + `PreserveBag`.

### 6.3 Version vector and conflict handling

Per-device version vector (`device_id → monotonic counter`), following the BEP model:

- Dominating or identical version → fast-forward.
- Divergent edits with differing content → **preserve both**: winner keeps filename, the other becomes `<name>.aster-conflict-<UTC>-<device>.<ext>` and propagates normally. **No automatic byte-level merge** — it would violate byte-level fidelity.
- Delete vs. modify → **modification wins** with conflict copy retained.
- Deletion tombstones retained (default 90 days) to prevent resurrection.

---

## 7. Personal Preferences Sync

Separate `prefs.db` (SQLite) with `scope` (`user`/`device`), typed `value`, HLC `(wall_ms, counter, node_id)`, and tombstone (30-day retention). Merge rule: **field-level LWW using HLC**, deterministic tie-break on `node_id`, loser retained in 30-day rollback history.

| Category | Synced? | Rationale |
|---|---|---|
| Theme, language, toolbar layout, units, default fonts, autocorrect dictionary | ✅ Yes | Genuine preference |
| Recent files list (IDs / relative names) | ✅ Opt-in (off by default) | May reveal filenames |
| Absolute paths, drive letters, printer names | ❌ Never | Machine-specific and sensitive |
| Hardware-bound shortcuts, accessibility device settings | ❌ Never | Device-local |
| Per-document view state (cursor, scroll, zoom) | ⏸ Deferred | Needs document-level CRDT |

Preferences can sync over Bluetooth alone when no LAN is available — an honest partial-sync mode identical on all platforms.

---

## 8. State Machine and Resume

```text
Disabled ──user opts in──► Discovering ──peer found──► Trust (OOB + PIN)
                                 │                          │
                                 │                    mutual confirm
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

Idempotent operations with session IDs and local dedup cache; link drop keeps the chunk ledger; security failure transitions to `Disabled` with explicit diagnostic — no silent retry or downgrade.

---

## 9. Phased Delivery and Exit Criteria (Unified)

| Phase | Deliverable | Exit criterion (identical on all six platform pairs) |
|---|---|---|
| S0 · Scope & audit | ADR-013..016 approved; `aster-sync` separate target; scoped offline gates | Document binaries unchanged: 0 network symbols; `unshare -n` CI green; egress-denial test passes |
| S1 · Identity, LAN discovery, mTLS + Bluetooth OOB | Self-signed ECDSA cert in OS keystore; LocalSend-style multicast + subnet scan; mTLS pinning; Bluetooth OOB + PIN | All six pairs complete trust establishment; MITM / changed fingerprint / wrong PIN / expired invite rejected |
| S2 · Preferences sync | `prefs.db`, HLC LWW, scope classification | Concurrent edits converge identically; `device`-scoped settings never leave the machine; 30-day rollback verified |
| S3 · CAS document sync over LAN REST | Part manifest, 128 KiB CAS chunks, `prepare-sync` / `chunk` / `cancel`, single-session + nonce LRU | All six pairs: 100 synthetic + real docx; receiver passes `opc-roundtrip` + `docx-import` (`Dropped=0`, 100% coverage); 1-paragraph edit on 10 MiB docx transfers < 5% of bytes |
| S4 · Unified routerless guide + network interface policy | Identical hotspot guidance + interface whitelist | All six pairs reach full bulk sync with no router via one identical flow; no exposure over VPN/Docker interfaces |
| S5 · Conflict & resume | Version vectors, conflict copies, tombstones, chunk resume | All six pairs: divergent edits preserve both versions, zero silent overwrite; disconnect resumes with exact byte equality |
| S6 · *Optional* Wi-Fi Direct accelerator | Linux D-Bus / Windows WinRT behind `ILinkTransport` | Uses identical protocol and UI; transparent fallback to S3; **excluded from unified release gate** |

> **Implementation status**: an opt-in S3 LAN bearer now carries the REST/CAS route sequence over
> local TCP inside `aster-sync` only (egress checked before `connect()`, bounded listener,
> manifest transfer as a CAS block, idempotent chunk resume, receiver-side fidelity closed loop
> with byte-identical docx verification in CI). **S4** adds the interface whitelist (VPN /
> container-bridge / public refused by name and address, enforced on every bind), `lan-discover`
> (explicit targets or `/24`-bounded scan on a whitelisted subnet), metadata-only `POST /register`
> and the identical `lan-guide` hotspot text, plus bounded UDP multicast announcements on
> `224.0.0.167:53317` (`lan-announce` / `lan-listen`, TTL=1, explicit windows, no ambient
> listening). Certificates / mTLS and Bluetooth OOB remain open. See
> [LAN Transport Bearer notes](lan-transport-skeleton.md).

---

## 10. Risk Register

| Risk | Impact | Mitigation |
|---|---|---|
| Multicast blocked by guest Wi-Fi / VPN | High | LocalSend-style subnet-scan + manual IP fallbacks; uniform hotspot guide (S4) |
| mTLS TOFU first-contact MITM | High | Bluetooth OOB fingerprint exchange + 6-digit comparison + optional PIN; cert pinning thereafter |
| Exposure over unexpected interfaces (VPN / Docker bridge) | Medium | Bind only link-local/LAN interface whitelist; never `0.0.0.0` indiscriminately |
| LAN discovery leaks alias/fingerprint on public Wi-Fi | Medium | Bounded user-initiated discovery; no persistent listener; PIN required on untrusted networks |
| Naive socket use reintroduces internet egress and breaks P1 | Critical | Separate process + scoped seccomp/WFP policy + CI egress-denial gate; document core symbol scan untouched |
| Syncing UDM instead of bytes destroys Preserve Bag fidelity | Critical | CAS chunks over original OPC bytes; receiver runs full fidelity gates before promotion |
| Simultaneous edits silently overwrite a document | High | Version vectors + conflict copies; no automatic byte-level merge |
| OS keystore unavailable in headless / Linux CI | Low | Explicit unsupported-platform error; test-only in-memory keystore behind compile-time flag |

---

## 11. References

- LocalSend Protocol v2.2 (REST, UDP multicast `224.0.0.167:53317`, registration fallback, session/token, SHA-256): <https://github.com/localsend/protocol>
- LocalSend project (Apache-2.0, 100k+ stars, Win/macOS/Linux/Android/iOS): <https://localsend.org/> and <https://github.com/localsend/localsend>
- LocalSend 2026 protocol/security analysis (mTLS, ECDSA self-signed cert, public-key pinning, 409 single session, nonce LRU, interface exposure, Bluetooth vs LAN throughput): public technical review, 2026-06 / 2026-10
- Qt Bluetooth platform support and permissions: <https://doc.qt.io/qt-6/qtbluetooth-index.html> (Qt 6.11 docs, 2026)
- Windows `Windows.Devices.WiFiDirect` / `WlanAPI.h` boundary; macOS AirDrop Bluetooth+Wi-Fi hybrid is Apple-ecosystem-only; Linux NetworkManager WifiP2P D-Bus
- Noise Protocol Framework: <https://noiseprotocol.org>; Bluetooth LE Secure Connections: <https://www.bluetooth.com/blog/bluetooth-pairing-part-4/>
- Syncthing Block Exchange Protocol v1 (version vectors, 128 KiB blocks, conflict copies): <https://docs.syncthing.net/specs/bep-v1> and <https://docs.syncthing.net/users/syncing.html>
- Existing Aster design: [ADR-005 Preserve Bag](../adr/ADR-005-preserve-bag.md), [ADR-009 Offline Guarantees](../adr/ADR-009-offline-by-construction.md), [Fidelity Matrix](../fidelity-matrix.md)
