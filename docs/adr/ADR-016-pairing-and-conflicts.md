# ADR-016: Device Pairing, Identity, and Preference Conflict Resolution

- **Status**: Proposed
- **Date**: 2026-12-27

## Context

Local-only sync between desktop devices has no cloud account or certificate authority to establish trust. Bluetooth "Just Works" pairing provides no man-in-the-middle protection, and IP address or device name is trivially spoofable on a shared LAN. Preferences additionally need deterministic convergence when two devices edit different settings offline.

## Decision

### Device identity and pairing

1. Each installation generates a long-term **Ed25519 identity keypair** on first launch. The private key is stored in OS-protected storage (macOS Keychain `ThisDeviceOnly`, Windows DPAPI / Credential Manager, Linux Secret Service). `Device ID` = SHA-256 fingerprint of the public key; never derived from a device name or IP.
2. First pairing uses an **out-of-band authenticated Noise handshake**: `Noise_IKpsk2_25519_ChaChaPoly_SHA256`, with a 128-bit `room_id` and 256-bit one-time `psk` (TTL 120 s) exchanged over Bluetooth or QR code, and a shared prologue binding protocol version, `room_id`, and roles.
3. Both sides display a **verification fingerprint derived from the handshake transcript** and require explicit user confirmation on both devices before any business data is exchanged.
4. Only after mutual confirmation are long-term public keys, `pair_id`, and sync scope persisted. A pending session that drops can only resume confirmation — **never auto-escalate to active**. Invitations are single-use and atomically consumed.
5. Reconnection uses fresh ephemeral keys with pinned public keys from the active ACL; no 0-RTT data. TLS 1.3 with pinned certificate fingerprints is used on bulk links.
6. Bluetooth LE Secure Connections numeric comparison / OOB is used where available; **"Just Works" without MITM protection is rejected for pairing**.

### Preference conflict resolution

1. Preferences live in a separate `prefs.db` (SQLite) with a hybrid logical clock `(wall_ms, counter, node_id)` per field.
2. Merge rule is **field-level Last-Writer-Wins using HLC**, with deterministic tie-break on `node_id`; loser values are retained in a 30-day rollback history.
3. Strict classification: genuine preferences (theme, language, fonts, units, toolbar layout) sync; machine-specific data (absolute paths, drive letters, printer names, hardware-bound shortcuts) is marked `device` scope and **never leaves the device**. Recent-files sync is opt-in (off by default).

## Rationale

- Standard Noise primitives and pinned Ed25519 fingerprints avoid designing custom cryptography and avoid any CA or account infrastructure.
- Out-of-band confirmation defends against both Bluetooth spoofing and LAN impersonation without a trusted server.
- HLC gives deterministic convergence without relying on synchronised wall clocks between offline devices.
- Separating `user` and `device` scope prevents leaking local filesystem structure across machines.

## Rejected Alternatives

| Alternative | Reason for Rejection |
|---|---|
| Bluetooth "Just Works" + trust device name | No MITM protection; device name is attacker-controlled |
| Shared symmetric passphrase only | No forward secrecy, no identity pinning, weak against offline guessing |
| Cloud-based device registry | Violates the zero-cloud / zero-account product promise |
| Full CRDT for preferences | Disproportionate complexity for scalar settings; HLC LWW is deterministic and auditable |

## Consequences

- Requires OS keystore integration on all three platforms and a test-only in-memory keystore behind a compile-time flag for CI.
- Pairing UI must present fingerprints and explicit approve/reject controls on both devices; pairing is a first-class UX flow, not a background handshake.
- Document conflicts remain version-vector based with conflict copies (ADR-015); only preferences merge automatically.

## Current Implementation Status

⬜ Design only; no cryptography, keystore, or pairing implementation has been landed.
