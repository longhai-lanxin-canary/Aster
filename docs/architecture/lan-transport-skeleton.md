# S3 LAN Transport Bearer (Implementation Notes)

Status: landed in the `aster-sync` process only; ADR-013..016 remain **Proposed**.

## What landed

The S3 REST/CAS protocol finally has a real local-link bearer. All socket code lives under
`tools/astersync/` and is compiled exclusively into `aster-sync`, the SYNC-class target of the
offline audit. The document core (`asterc`, `libaster_*`, `aster_sync_core`) still has **zero
network symbols** and unchanged `unshare -n` CI.

| File | Responsibility |
|---|---|
| `lan_socket.hpp/.cpp` | Only socket-API call site: POSIX sockets + Winsock2 in one source, bounded timeouts, no DNS / `getaddrinfo`, egress check before `connect()`, peer check on `accept()` |
| `lan_link.hpp/.cpp` | `LanLinkTransport`, the first real `ILinkTransport` implementation (one local REST round trip per connection) |
| `lan_server.hpp/.cpp` | Opt-in bounded receiver: `GET /info`, `POST /prepare-sync`, `POST /chunk`, `POST /cancel`, `POST /prefs-sync` driven by `SyncSession` / `PrefsSyncExchange`; chunks stored atomically as `chunks/<sha256>` plus `manifest.json` and `received.json` |

`parse_http_response()` was added to `aster_sync_core` (pure string parsing, no network API) and
is covered by unit tests. `check_symbols.py` now applies an explicit local-link symbol allowlist
**only** to SYNC-class binaries from `offline-targets.json`; CORE targets remain strictly scanned.

## Manifest transfer, resume and the fidelity closed loop

The bundle `manifest.json` is transferred **as an ordinary CAS block**: its hash is
`sha256(manifest bytes)` and it is the first entry of `missingHashes` in `prepare-sync`. No new
route, DTO field or `protocol-vector` change was needed, so U1 wire determinism is untouched
(the CI hash pin is `990a0ae3…a106`, updated only when `kRoutePrefsSync` joined the route list). The receiver recognises the first granted hash as the
manifest ticket, stores it as `manifest.json`, and stores the rest under `chunks/<hash>`.

**Idempotent resume**: the sender always submits the complete hash list, which makes the
deterministic `sessionId` (`sha256(sender + hashes)[:16]`) stable across reconnects. On a repeated
`prepare-sync` for the same session the receiver answers with `session_.missing()` in
`grantedHashes` instead of the full ticket list — reusing the existing `PrepareSyncResponse`
fields. The sender then transmits only granted blocks. `lan-send <ip:port> <pack> "" N` simulates a
disconnect after N blocks; a second `lan-send` completes the session and sends `cancel`.

**Receiver-side closed loop**: `lan-repack <out-dir> <out.asterpack>` rebuilds the OPC/ZIP bundle
from `manifest.json` + `chunks/`, re-validates every chunk and part SHA-256 through `read_bundle`,
and then the existing `bundle-apply` → `docx-import` / `docx-roundtrip` → `library-apply` chain
restores a byte-identical docx and promotes it through the fidelity gate. CI asserts that the
received docx matches the source part-for-part, that `manifestHash` matches, that only the missing
blocks were retransmitted (12 requests / 6 chunks / 0 rejected), and that the sync library accepted
the bundle.

## S4 interface whitelist and discovery

`src/sync/interface_policy.*` is pure data logic: it classifies an `InterfaceRecord` by **name
first** (`tun`/`tap`/`wg`/`utun`/`ppp`/`tailscale`/`zt` → `vpn`; `docker`/`veth`/`virbr`/`vmnet`/
`vboxnet`/`bridge*`/`br-`/`vEthernet`/`cni`/`calico` → `container-bridge`) and only then by address
(`127/8` loopback, `169.254/16` link-local, RFC 1918 private LAN, anything else public). Only
**loopback, private-LAN and link-local** are allowed; `interface_usable()` additionally requires
`up`. `bind_address_allowed()` first checks the egress policy, then refuses any address owned by a
disallowed interface, so binding to a VPN or Docker bridge is rejected **before** a socket is
created. `subnet_hosts()` enumerates hosts only for prefixes /24 or narrower (excluding network and
broadcast), preventing broad scans.

Real enumeration lives in `tools/astersync/lan_interface.*` (`getifaddrs` on POSIX,
`GetAdaptersAddresses` on Windows) and is wired into `listen_local()`. New commands:

```bash
aster-sync lan-interfaces                          # classification + preferred advertise address
aster-sync lan-discover 127.0.0.1:53317           # explicit target(s), manual-IP fallback
aster-sync lan-discover --scan 192.168.1.0/24 53317  # bounded scan on a whitelisted subnet
aster-sync lan-register 127.0.0.1:53317 "My Laptop" fp-device
aster-sync lan-guide                              # identical hotspot text on Win / macOS / Linux
```

`POST /register` now accepts a `DeviceInfo` body (U1 DTO, no new fields) and records metadata only —
no trust is granted; pairing remains gated on S1 certificates + PIN / Bluetooth OOB. A repeated
register with the same alias and fingerprint is counted but not duplicated.

## Command surface

```bash
aster-sync lan-check
aster-sync lan-serve 127.0.0.1 53317 /tmp/aster-lan-recv 128 &
aster-sync lan-send 127.0.0.1:53317 sample.asterpack "" 3   # 模拟断连
aster-sync lan-send 127.0.0.1:53317 sample.asterpack /tmp/aster-lan-recv   # 幂等续传
aster-sync lan-repack /tmp/aster-lan-recv received.asterpack
aster-sync bundle-apply received.asterpack received.docx
```

`lan-send` performs `info → prepare-sync → chunk* → cancel`, verifies that every token equals
`sha256(sessionId:hash)[:16]` (U1 determinism), and checks that the receiver-side manifest and
chunks are byte-identical to the bundle. `lan-check` proves a globally routable destination is
denied before any socket is created, and that only IPv4 literals are accepted.

## Guarantees and scope

- **Zero Internet, Zero Cloud, Zero Ambient Listening**: opt-in commands only; binding requires an
  explicit local address (`evaluate_egress` must allow it); multicast binds are refused; accepted
  peers are checked with the same policy; every listener has a bounded request count and short I/O
  timeouts.
- **No plaintext fallback**: this bearer carries the LocalSend-style REST messages over local TCP.
  It is a transport skeleton, not a product-grade mTLS channel. There is no code path that falls
  back from mTLS to plaintext; mTLS remains gated on the S1 certificate / keystore decision.
- **No new dependency**: OS socket APIs only; `dependencies.md` is unchanged. No OpenSSL/Qt Network
  was introduced, so the vendored-only rule holds.

## Bounded UDP multicast discovery (S4)

LocalSend-style `224.0.0.167:53317` announcements are now available as two **explicit, bounded**
commands — no persistent listener and no automatic discovery (ADR-013 "Zero Ambient Listening"):

```bash
aster-sync lan-listen 127.0.0.1 4000 &                 # 有界发现窗口，最长 30 s
aster-sync lan-announce 127.0.0.1 "Aster Desk" fp-1 3 # 最多 10 个数据报，TTL=1
```

The datagram is `ASTER/1\n` + the existing `DeviceInfo` DTO (pure data layer
`aster::sync::multicast`, CORE class, no socket), so U1 wire determinism and `protocol-vector`
stay unchanged. Decoding rejects wrong magic, oversized datagrams, wrong protocol version, empty
fingerprints and zero ports. Socket work stays in `aster-sync` (SYNC class): the sender is bound
to a whitelisted local interface via `IP_MULTICAST_IF`, TTL is 1, and the listener joins the group
with `IP_ADD_MEMBERSHIP` **on that interface only**, with `SO_RCVTIMEO` bounding the whole window.
Peers are re-checked against `evaluate_egress` before an announcement is accepted.

CI checks the data layer in `lan-check`, unit tests, and a best-effort loopback e2e; runners that
disable multicast loopback skip the e2e (the six-pair hardware matrix remains open).

## Native mTLS bearer (ADR-017)

`lan-serve-tls` / `lan-send-tls` run the same REST routes and `SyncSession` over TLS 1.3 mutual
authentication. The Linux build links system OpenSSL 3.x inside `aster-sync` only and keeps the
ECDSA P-256 identity in a `0600` file keystore; the peer is trusted by SPKI SHA-256 pinning, either
as TOFU first contact (`tofu`) or against a pre-shared pin, and `pin-mismatch` / `revoked` /
malformed pins terminate the handshake before any HTTP byte is exchanged. Plaintext clients cannot
talk to a TLS listener (verified in CI), and CORE targets are audited to contain zero TLS symbols.
`tls-contract` prints the deterministic contract vector (JSON + SHA-256, digest pinned in CI);
`tls-identity` prints the certificate fingerprint and SPKI pin to compare out of band. An optional
trailing `trust.db` binds the real certificate/SPKI identity (`keySource=tls-spki`), persists TOFU
pins on both sides, drives the trusted/revoked pin sets for subsequent handshakes, and rejects
identity drift, unknown keys and revoked keys. Windows
(Schannel/CNG) and macOS (Security.framework/Keychain) backends are still pending and fail closed.

## Preferences sync over mTLS (S2 / ADR-016)

`POST /api/aster/v1/prefs-sync` carries a deterministic user-scope `prefs.db` interchange bundle
(entries + HLC clocks + tombstones, no `device` scope). `PrefsSyncExchange` in `aster_sync_core`
is socket-free: it atomically imports the request into the receiver's `prefs.db` and returns the
receiver's own user-scope bundle, so **one mTLS round trip converges both devices** under field-level
HLC LWW. A bundle carrying a `scope` field other than `user` is rejected before any merge.

`lan-serve-tls` accepts an optional trailing `prefs.db` argument (after the optional `trust.db`),
and `prefs-sync-tls <keystore> <device-id> <alias> <ip:port> <prefs.db> [peer-pin|tofu] [trust.db]`
sends the bundle over the same TLS 1.3 mutual-auth channel as document CAS chunks. TOFU-pinned
peers, strict pinning, `pin-mismatch` and revocation behave identically for both document and
preference traffic; there is no plaintext preference channel. CI verifies bidirectional convergence,
`device`-scope isolation (absolute paths and printers stay local), mutual `trust.db` TOFU
persistence, strict reconnection, rogue-key rejection and revocation.

## Receiver auto-promotion (S5 / ADR-015)

`lan-serve-tls` takes two further optional trailing arguments `[library-root] [doc-name]`. When
both are supplied, `finalize_library()` runs at the end of every completed CAS session: it rebuilds
the bundle from `manifest.json` and verified `chunks/<sha256>` files, calls `read_bundle` for
chunk/part integrity, then `SyncLibrary::apply_bundle` for the `docx-import` fidelity gate and
version-vector decision (`adopt-remote` / `keep-local` / `conflict-copy` / `no-change`). Concurrent
divergent edits produce `<stem>.aster-conflict-<UTC>-<device>.<ext>` while the local document stays
byte-identical; a dominating version is promoted atomically. All of this happens inside `aster-sync`
over the same mTLS channel — no plaintext fallback, no protocol-vector change.
`bundle-create` accepts optional `[device-id] [dev:count[,dev2:count]]` so CI can construct
concurrent and dominating version vectors deterministically.

## Bluetooth Classic RFCOMM OOB (ADR-014)

`oob_pairing` (CORE) implements the two-phase OOB contract: first exchange real ECDSA identity
offers (`deviceId`, `alias`, certificate fingerprint, SPKI SHA-256 pin, 128-bit nonce), then exchange
the 6-digit code derived symmetrically from both SPKI pins and the nonce. The code is compared in
constant time; offer/confirm phase confusion, nonce mismatch, same-identity copies, malformed frames
and tampered codes are rejected. `bluetooth_oob_linux` carries these frames over BlueZ Classic
RFCOMM (`AF_BLUETOOTH` / `BTPROTO_RFCOMM`, channel 12 by default, no bluez dev headers required);
Windows and macOS stubs fail closed. `oob-contract` publishes the deterministic contract vector
pinned by digest in CI, `bt-oob-info` prints the active backend, `oob-check` runs the full mutual
exchange and `trust.db` persistence loop over a concurrent in-memory duplex without hardware, and
`bt-oob-serve` / `bt-oob-connect` persist the peer SPKI pin into `trust.db` only after the 6-digit
comparison succeeds. No document bulk bytes travel over Bluetooth.

## Still open

1. S1 Windows Schannel/CNG and macOS Security.framework/Keychain backends, `libsecret` wiring, and
   the six-pair hardware matrix for the native mTLS bearer (Linux is landed and CI-verified).
2. Windows / macOS Bluetooth Classic RFCOMM adapters and real-hardware acceptance of UDP multicast
   announcements on `224.0.0.167:53317` and Bluetooth OOB.
3. ✅ **Done later in S3**: manifest transfer, idempotent chunk resume and the
   `lan-repack` → `bundle-apply` → `docx-import` → `library-apply` fidelity closed loop (see above).
4. ✅ **Done in S4**: interface whitelist (VPN / container-bridge / public excluded, enforced on
   bind), real interface enumeration, `/info` probe + `/24`-bounded subnet scan, metadata-only
   `POST /register`, and one identical `lan-guide` hotspot text.
5. ✅ **Done**: pairing-state persistence across the hotspot wait (`trust.db`). Remaining S4: the
   six-platform-pair matrix.
