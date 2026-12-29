# ADR-017: Platform-Native TLS and OS Keystore for the SYNC Process

- **Status**: Accepted (owner decision, 2026-12-29). Amends ADR-014 §1 / §4 (U1 mTLS profile) and closes Q9.
- **Date**: 2026-12-29
- **Implementation status (Linux landed)**: `aster::sync::tls_policy` (CORE-safe contract, verdicts,
  conformance vector) and `platform_tls_openssl` (`aster-sync`) implement the Linux backend with
  system OpenSSL 3.x, a `0600` file keystore, ECDSA P-256 self-signed identities, TLS 1.3 mutual
  auth, SPKI SHA-256 TOFU / strict pinning, `pin-mismatch` rejection and no plaintext fallback;
  `tls-contract` / `tls-identity` / `lan-serve-tls` / `lan-send-tls` are covered by unit tests and
  CI. `trust.db` binds the real ECDSA certificate fingerprint and SPKI SHA-256 (`keySource=tls-spki`),
  persists TOFU peers and revocations across restarts, drives `TlsPeerPolicy` trusted/revoked pin
  sets and rejects identity drift, unknown keys and revoked keys. Windows (Schannel/CNG) and macOS
  (Security.framework/Keychain) backends currently fail closed; `libsecret` wiring and the six-pair
  hardware matrix remain.

## Context

S1 requires ECDSA P-256 self-signed certificates, mutual TLS and certificate public-key pinning on
the LAN bearer, with private keys protected by the operating system. Q9 in `docs/adr/README.md`
offered three options: vendored OpenSSL 3.x, platform-native TLS + OS keystore, or an in-tree
minimal ECDSA/TLS 1.3 implementation. The owner selected **platform-native TLS + OS keystore**.

The main trade-off is uniformity: three native TLS stacks can drift in cipher suites, certificate
validation details and error handling, which would weaken U1 ("one mTLS profile") and the
six-platform-pair acceptance matrix. The offsetting benefit is that no third-party crypto library
is vendored into the repository and private keys stay in OS-managed storage.

## Decision

1. **Platform-native TLS and keystore backends, SYNC process only.** All TLS and keystore code
   lives in `aster-sync` (SYNC class under ADR-013); `aster_sync_core` and all document CORE
   targets stay pure data layers with **zero network and zero TLS symbols**.

   | OS | TLS backend | Keystore / private key protection |
   |---|---|---|
   | Windows | Schannel (`InitializeSecurityContext` / `AcceptSecurityContext`, TLS 1.3) | CNG / DPAPI persisted ECDSA P-256 key (`NCryptCreatePersistedKey`) or Current User Certificate Store |
   | macOS | Security.framework `SSLContext` (`SSLSetPeerID`, `SSLSetCertificate`) | Keychain Services (`SecItemAdd` / `SecItemCopyMatching`) with `SecIdentityRef` |
   | Linux | System OpenSSL (libssl/libcrypto) or GnuTLS TLS 1.3 | `libsecret` (Secret Service) with a `0600` file fallback only when no Secret Service provider is available |

2. **U1 refined from "one library" to "one contract + one conformance suite".** There is still
   exactly one application-level mTLS contract across all three desktops:
   - TLS 1.3, ECDSA P-256 self-signed per-device certificate;
   - mutual authentication (both sides present a certificate);
   - certificate public-key SHA-256 pinning (TOFU) persisted in `trust.db` via `TrustStore`;
   - optional 6-digit PIN / Bluetooth OOB fingerprint confirmation for first contact;
   - **no plaintext fallback**; the existing TCP bearer is a transport skeleton and must not be
     treated as a product-grade channel until this contract is enforced.
   Protocol encoding (`protocol-vector`, `DeviceInfo`, `prepare-sync` / `chunk` / `cancel`,
   CAS chunk hashing) stays platform-independent with no `#ifdef` branches; `#ifdef` is confined
   to the TLS/keystore backend selection inside `aster-sync`.
   A single cross-platform conformance suite (cipher suite, certificate validation, pin mismatch,
   revoked peer, wrong PIN, MITM rejection) plus the six-pair hardware matrix enforces U1.

3. **Dependency policy scope.** The "all dependencies vendored" exit criterion of Phase 0 is
   explicitly scoped to the document CORE. Platform-native TLS/keystore libraries are OS-provided
   dependencies of the opt-in SYNC process only, permitted by this ADR. They are recorded in
   `docs/dependencies.md` as platform system libraries, never linked into CORE.

4. **Offline symbol audit.** Platform TLS and keystore APIs are added to the SYNC-only local-link
   allowlist in `tools/offline-check/check_symbols.py`, keyed by target name from
   `offline-targets.json`. CORE targets continue to be scanned strictly with zero network symbols.
   Egress policy (`evaluate_egress`), interface whitelist (`interface_policy`) and bounded
   listeners remain mandatory before any TLS handshake.

5. **Trust ledger continuity (landed on Linux).** `TrustDatabase` (`trust.db`) keeps the local
   identity, PIN-hashed invitations, TOFU pins and revocations. `bind_tls_identity` replaces the
   placeholder device commitments in `LocalIdentity::fingerprint` / `key_hash` with the real ECDSA
   certificate DER SHA-256 and SPKI SHA-256 (`keySource=tls-spki`; legacy databases without
   `keySource` stay readable as `placeholder`), and `create_identity` can no longer downgrade a
   bound identity. `record_tofu_peer` persists verified peers, `trusted_pins()` / `revoked_pins()`
   drive `TlsPeerPolicy` on every subsequent handshake, and `trust-init` / `lan-serve-tls` /
   `lan-send-tls` reject identity drift, unknown keys and revoked keys. `POST /register` stays
   metadata-only until mutual TLS is established.

## Rationale

- OS TLS stacks and keystores are maintained by the OS vendor, avoiding a large vendored crypto
  attack surface and satisfying the owner's dependency preference.
- Private keys can be marked non-extractable / hardware-backed (TPM, Secure Enclave, CNG), which a
  vendored software keystore cannot match.
- U1 is preserved as a *behavioural* contract enforced by a conformance suite rather than by
  sharing one library; the wire format itself remains identical on all three platforms.

## Rejected Alternatives

| Alternative | Reason for Rejection |
|---|---|
| Vendored OpenSSL 3.x (Q9 option A) | Owner selected native stacks; adds ~MBs of vendored crypto in the SYNC process |
| In-tree minimal ECDSA P-256 + TLS 1.3 (Q9 option C) | Highest security/audit risk; not appropriate for the security boundary |

## Consequences

- Three TLS backend implementations plus one shared conformance suite are required before S1 can
  be marked complete; macOS and Windows backends can only be fully validated on physical hardware
  (the six-pair matrix).
- `docs/dependencies.md` and `check_symbols.py` must be updated as each backend lands.
- ADR-014 §1/§4 is amended: the "one mTLS profile" is now defined by this ADR's contract and
  conformance suite rather than by a single library implementation.
