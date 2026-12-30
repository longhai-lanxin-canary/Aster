# ADR-014: LocalSend-Style LAN Protocol Baseline with Bluetooth OOB Bootstrap

- **Status**: Proposed (revised 2026-12-27 after LocalSend Protocol v2.2 study; enforces cross-platform uniformity)
- **Date**: 2026-12-27
- **Implementation status (Linux landed)**: the CORE-safe `aster::sync::oob_pairing` state machine
  implements the two-phase RFCOMM OOB contract (offer of real ECDSA SPKI pins + confirm of the
  6-digit code derived symmetrically from both pins and a 128-bit session nonce), constant-time
  comparison, malformed/nonce-mismatch/same-identity rejection, and a deterministic
  `oob-conformance-vector` pinned by SHA-256 in CI. `bluetooth_oob_linux.cpp` implements the BlueZ
  Classic RFCOMM adapter directly over `AF_BLUETOOTH` / `BTPROTO_RFCOMM` (no bluez dev headers),
  while Windows and macOS backends fail closed. `oob-check` verifies the full mutual 6-digit
  binding and `trust.db` persistence without Bluetooth hardware; real RFCOMM hardware acceptance
  remains in the six-pair matrix.

## Context

Aster must synchronise documents and personal preferences across Windows, macOS, and Linux with **one unified protocol, one UI flow, one baseline transport set, and one release gate**.

LocalSend (Apache-2.0, 100k+ stars, 35M+ downloads) solved this exact problem by deliberately avoiding Bluetooth and Wi-Fi Direct and building a single LAN REST/mTLS protocol that works identically on Windows, macOS, Linux, Android, and iOS. Its documented protocol v2.2 provides: UDP multicast discovery (`224.0.0.167:53317`) with subnet-scan fallback, self-signed ECDSA certificates with mutual TLS and public-key pinning, optional PIN, `prepare-upload` → `sessionId` + per-file `token` → streaming upload → `cancel`, SHA-256 checksums, 409 single-session enforcement, and nonce LRU anti-replay. Measured throughput is ~98 MB/s on gigabit LAN vs ~0.8 MB/s over Bluetooth.

Platform API facts reinforce this choice: macOS exposes **no third-party Wi-Fi Direct API** (AirDrop's Bluetooth+Wi-Fi hybrid is Apple-ecosystem-only), Windows `WlanAPI.h` does not support P2P, and Qt does not support BLE Peripheral on Windows.

## Decision

**Adopt a LocalSend-style LAN REST/mTLS protocol as the unified data baseline; retain Bluetooth Classic RFCOMM strictly as an out-of-band bootstrap / small-preference channel.**

1. **Unified data baseline (all three platforms, identical)**: LAN UDP multicast discovery + subnet-scan + manual IP fallback; `POST /api/aster/v1/register`, `prepare-sync`, `chunk`, `cancel`; **mutual TLS** with per-device ECDSA self-signed certificate and certificate public-key pinning (TOFU); optional PIN; single active session (409); nonce LRU; SHA-256 per chunk. All document CAS chunks and preferences travel over this path. *Amended by [ADR-017](ADR-017-platform-native-tls-and-keystore.md): mTLS is implemented via platform-native TLS and OS keystores under one shared contract and conformance suite.*
2. **Bluetooth Classic RFCOMM (all three platforms, identical)**: out-of-band certificate fingerprint exchange with 6-digit numeric comparison (closes LocalSend's first-contact TOFU gap), optional PIN bootstrap, small preference sync when no LAN exists, and routerless hotspot guidance. **No document bulk transfer over Bluetooth**, given the ~100× throughput gap. *Landed on Linux: `oob_pairing` (CORE) + `bluetooth_oob_linux` (SYNC), two-phase offer/confirm with SPKI-bound 6-digit codes; Windows/macOS RFCOMM adapters fail closed pending hardware validation.*
3. **Routerless direct sync**: one identical hotspot guide on all three OSes (Windows Mobile Hotspot / macOS Internet Sharing / Linux `nmcli dev wifi hotspot` / phone hotspot). The LAN protocol is agnostic to the LAN's origin.
4. **Uniformity contract**: U1 one wire protocol and one application-level mTLS contract (implemented by three platform backends per ADR-017, verified by one conformance suite), U2 one UI flow, U3 no platform-exclusive API in the baseline, U4 all six platform pairs (Win↔Win, Win↔macOS, Win↔Linux, mac↔mac, mac↔Linux, Linux↔Linux) pass the same S0–S5 exit criteria.
5. **Deliberate deviations from LocalSend**: **no plaintext HTTP fallback** (LocalSend's browser-link mode is unnecessary here and would weaken the offline/security guarantee); bind only whitelisted link-local/LAN interfaces (avoid VPN/Docker bridge exposure); verify OPC fidelity gates on the receiver before promoting any file; CAS chunk-level delta instead of whole-file upload.
6. **Wi-Fi Direct is an optional post-baseline accelerator (S6)** behind `ILinkTransport`, using the identical protocol and UI, with transparent fallback to LAN, excluded from the unified release gate.

## Rationale

- Standing on a protocol proven across 100k+ installations and five platforms removes the highest-risk unknown (cross-OS discovery, firewall traversal, mTLS pinning) from our critical path.
- Bluetooth's role is narrowed to what it is genuinely good at (nearby presence and out-of-band authentication) while satisfying the user's Bluetooth requirement honestly.
- Uniformity is structural: the release contract references only capabilities shared by all three desktop OSes.
- Bluetooth OOB + PIN strengthens LocalSend's TOFU trust model, which is important for office documents.

## Rejected Alternatives

| Alternative | Reason for Rejection |
|---|---|
| Wi-Fi Direct as baseline | No macOS third-party API; driver-dependent on Windows; violates uniformity |
| BLE Peripheral as baseline | Qt does not support it on Windows |
| Bluetooth as bulk data channel | ~0.8 MB/s makes real document libraries impractical |
| Inventing a bespoke discovery/transport protocol | LocalSend already solved this with a public, audited spec and wide platform validation |
| Plaintext HTTP browser-link fallback | Weakens security and offline guarantees with no benefit for Aster |
| Per-OS sync protocols / UI flows | Explicitly forbidden by the unification constraint |

## Consequences

- `aster-sync` implements one LAN REST/mTLS adapter plus one Bluetooth RFCOMM OOB adapter behind `ILinkTransport`; core `aster_format` / `OpcPackage` / `PreserveBag` remain unchanged.
- S3 uses CAS chunk hashes in `prepare-sync` rather than whole-file descriptors; the receiver must run existing fidelity gates before promotion.
- S4 delivers identical hotspot guidance and interface whitelisting across all platforms.
- Six-pair hardware acceptance matrix is a release gate; CI tests the state machine with mock adapters, real Radio/LAN interoperability requires a physical device matrix.

## Current Implementation Status

🟡 **S3 LAN bearer + S4 interface whitelist / discovery landed** (zero new dependency):

- `aster-sync` (SYNC class) contains the only socket code: opt-in bounded receiver over local TCP,
  egress check before `connect()`, peer check on `accept()`, `info` / `prepare-sync` / `chunk` /
  `cancel`, manifest as a CAS block, idempotent chunk resume and a receiver-side fidelity closed loop.
- `interface_policy` (CORE, pure data) classifies interfaces by name then address, allows only
  loopback / private-LAN / link-local, and refuses binding on VPN / container-bridge / public
  interfaces; `lan-discover` and metadata-only `POST /register` cover the manual-IP and subnet-scan
  discovery fallbacks; `lan-guide` provides the identical hotspot text for the three desktops.
- `lan-announce` / `lan-listen` add the **bounded UDP multicast discovery window** on
  `224.0.0.167:53317` (TTL=1, whitelisted interface only, `ASTER/1` magic + existing `DeviceInfo`
  DTO, size/version validation, no persistent background listener). CI verifies loopback receipt
  where the runner allows multicast; the six-pair hardware matrix remains open.
- ⬜ Open: real ECDSA certificates + OS keystores and mutual TLS pinning per the owner-approved **platform-native TLS + OS keystore** decision in ADR-017,
  Bluetooth Classic RFCOMM OOB, the six-pair hardware matrix.
  There is still no plaintext fallback path from mTLS: the current TCP bearer is a
  transport skeleton and carries no certificate authentication yet.
