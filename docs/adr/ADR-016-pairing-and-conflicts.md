# ADR-016: Device Pairing, Identity, and Preference Conflict Resolution

- **Status**: Proposed (revised 2026-12-27 to align with the LocalSend-style mTLS baseline)
- **Date**: 2026-12-27

## Context

Local-only sync between desktop devices has no cloud account or certificate authority to establish trust. IP address, device name, and LAN multicast announcements are trivially spoofable. Self-signed certificates with Trust-On-First-Use (LocalSend's model) are practical and cross-platform, but leave a first-contact MITM window. Preferences additionally need deterministic convergence when two devices edit different settings offline.

## Decision

### Device identity and trust (LocalSend-style mTLS + Bluetooth OOB)

1. Each installation generates a long-term **ECDSA self-signed certificate** on first launch (matching [ADR-014](ADR-014-local-transport-ladder.md)). The private key is stored in OS-protected storage: macOS Keychain (`ThisDeviceOnly`), Windows DPAPI / Credential Manager, Linux Secret Service / libsecret. **Never** in the document or sync directory.
2. `Device ID` = **SHA-256 fingerprint of the certificate public key**, displayed as grouped hex + QR code. Device alias and IP are display-only, never identity.
3. **Mutual TLS** on the LAN baseline: both client and server present certificates; no CA chain. On first contact the peer's public key is pinned in the local device map (TOFU); any subsequent key change requires explicit re-confirmation and aborts the session otherwise.
4. **Bluetooth Classic RFCOMM closes the first-contact TOFU gap**: before the first LAN transfer, the two devices exchange certificate fingerprints out of band over Bluetooth with a 6-digit numeric comparison and display a handshake-derived fingerprint for confirmation on both sides. Bluetooth "Just Works" without MITM protection is rejected for pairing.
5. **Optional PIN** on `prepare-sync` (LocalSend's anti-stranger-delivery model), mandatory on untrusted networks. **No plaintext HTTP mode** and no browser-link fallback.
6. Single active session per device (409 on conflict), nonce LRU anti-replay cache, and explicit `cancel`. A pending pairing that drops can only resume confirmation — **never auto-escalate to trusted**. Revoking a device removes its pinned key from the ACL immediately.

### Preference conflict resolution

1. Preferences live in a separate `prefs.db` (SQLite) with a hybrid logical clock `(wall_ms, counter, node_id)` per field.
2. Merge rule: **field-level Last-Writer-Wins using HLC**, deterministic tie-break on `node_id`; loser values retained in a 30-day rollback history.
3. Strict classification: genuine preferences (theme, language, fonts, units, toolbar layout) sync; machine-specific data (absolute paths, drive letters, printer names, hardware-bound shortcuts) is `device` scope and **never leaves the device**. Recent-files sync is opt-in (off by default).

## Rationale

- mTLS + public-key pinning is a proven, CA-free, cross-platform identity model validated at scale by LocalSend; it avoids account infrastructure entirely.
- Bluetooth OOB + 6-digit comparison + PIN addresses the known TOFU first-contact weakness without introducing a server or CA.
- HLC gives deterministic convergence without relying on synchronised wall clocks between offline devices.
- Separating `user` and `device` scope prevents leaking local filesystem structure across machines.

## Rejected Alternatives

| Alternative | Reason for Rejection |
|---|---|
| Bluetooth "Just Works" + trust device name | No MITM protection; device name is attacker-controlled |
| TOFU only (LocalSend baseline unmodified) | Acceptable for ad-hoc files, leaves a first-contact MITM window for office documents |
| Shared symmetric passphrase only | No forward secrecy or identity pinning; weak against offline guessing |
| Cloud device registry / CA | Violates zero-cloud / zero-account product promise |
| Plaintext HTTP mode for compatibility | Unnecessary for Aster; weakens the offline/security guarantee |
| Full CRDT for preferences | Disproportionate complexity for scalar settings; HLC LWW is deterministic and auditable |

## Consequences

- Requires OS keystore integration on all three platforms and a test-only in-memory keystore behind a compile-time flag for CI.
- Pairing UI must present fingerprints, numeric comparison, PIN, and explicit approve/revoke controls on both devices.
- Document conflicts remain version-vector based with conflict copies (ADR-015); only preferences merge automatically.

## Current Implementation Status

🟡 **Trust/pairing data layer landed (S1, zero sockets)**: `TrustStore` implements TOFU public-key
pinning, one-time 120 s invitations, PIN attempt limits, mutual confirmation before `Active`, atomic
invitation consumption, revocation, and a 200-entry nonce LRU. `SyncSession` implements single-session
(409), deterministic per-chunk tokens, checksum rejection (422) and resume. `http_message` implements
LocalSend-style REST parsing, routing and error responses. `tools/astersync trust-check` /
`session-check` / `http-check` are CI gates; the extended `protocol-vector` SHA-256 encodes the trust
policy for cross-platform verification.


✅ **Receiving library conflict semantics landed** (`src/sync/library_sync.*`, zero sockets):
`SyncLibrary` stores per-document version vectors and hashes in `.aster-sync/state.json`
(deterministic JSON, atomic temp+rename write). `apply_bundle` adopts remote content when the
remote vector dominates, keeps local content when the local vector dominates, merges vectors on
identical content, and on concurrent divergent edits writes a conflict copy
`<stem>.aster-conflict-<UTC>-<device>.<ext>` while leaving the local file untouched (same-second
collisions get a numeric suffix). `accept_remote_delete` lets modification win over deletion when
the local version dominates or is concurrent; `record_local_delete` tombstones for 90 days and
`purge_tombstones` expires them. Promotion is gated by `docx-import` (`Dropped == 0`, whole-package
coverage) and is atomic on POSIX; rejected inputs never touch the library or its state.

✅ **Preferences database landed** (`src/sync/prefs_db.*`, zero sockets): `prefs.db` stores
`user` and `device` entries plus auto-snapshots in deterministic JSON with atomic replace.
Field-level HLC LWW resolves conflicts; deletes become tombstones and propagate through the
deterministic user-scope bundle (`export_user_bundle` / `import_user_bundle`). `device`-scoped
entries are never exported, never merged and never touched by rollback. Every accepted change
snapshots the previous state; snapshots older than 30 days are pruned, and
`rollback(at_ms, now_ms)` restores the newest snapshot at or before `at_ms` using fresh
`(now_ms, device_id)` clocks so the rollback wins subsequent merges.

✅ **Persistent trust ledger landed** (`src/sync/trust_db.*`, zero sockets): `trust.db` stores the local
device identity, TOFU-pinned peers, revocations and unfinished invitations in deterministic JSON with
atomic replace, so pairing state survives restarts and the routerless hotspot wait. Invitations store
only SHA-256 hashes of PIN and PSK (never plaintext); `TrustStore::verify_pin` compares hashes and
persists attempt counts, while the nonce LRU stays volatile across restarts. CLI:
`trust-init` / `trust-show` / `trust-invite` / `trust-pin` / `trust-confirm` / `trust-activate` /
`trust-revoke`, with a mutual two-device pairing self-check in CI. Fingerprints / key hashes are
deterministic placeholder commitments until Q9 selects the certificate / keystore strategy.

✅ **Preferences sync over mTLS landed (S2)**: `PrefsSyncExchange` (CORE, socket-free) handles
`POST /api/aster/v1/prefs-sync` in one bidirectional round trip: the sender's user-scope bundle
(with HLC clocks and tombstones) is atomically imported into the receiver's `prefs.db`, and the
receiver's own user-scope bundle is returned and imported by the sender, yielding deterministic
field-level LWW convergence without a second connection. A bundle entry carrying a non-`user`
`scope` field is rejected, so a remote peer cannot induce a `device`-scoped setting into the
sync set; `device` entries never enter either direction of the exchange. The bearer is the
ADR-017 TLS 1.3 mTLS + `trust.db` SPKI pinning channel (`prefs-sync-tls` and the optional
trailing `prefs.db` on `lan-serve-tls`); TOFU persistence, strict pinning, pin-mismatch and
revocation apply identically to preference and document traffic. CLI `prefs-set` accepts an
optional `[user|device]` scope so machine-specific settings such as absolute paths and printers
can be created and verified locally.

⬜ Pending: Windows Schannel/CNG and macOS Security.framework/Keychain TLS/keystore backends
(per owner-approved [ADR-017](ADR-017-platform-native-tls-and-keystore.md); Linux uses system
OpenSSL 3.x + a `0600` file keystore, libsecret wiring pending), Windows/macOS RFCOMM adapters,
device PIN / rollback UI, and six-pair hardware verification.
