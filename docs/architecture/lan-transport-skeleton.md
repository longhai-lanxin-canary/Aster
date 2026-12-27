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
| `lan_server.hpp/.cpp` | Opt-in bounded receiver: `GET /info`, `POST /prepare-sync`, `POST /chunk`, `POST /cancel` driven by `SyncSession`; chunks stored atomically as `chunks/<sha256>` plus `received.json` |

`parse_http_response()` was added to `aster_sync_core` (pure string parsing, no network API) and
is covered by unit tests. `check_symbols.py` now applies an explicit local-link symbol allowlist
**only** to SYNC-class binaries from `offline-targets.json`; CORE targets remain strictly scanned.

## Command surface

```bash
aster-sync lan-check
aster-sync lan-serve 127.0.0.1 53317 /tmp/aster-lan-recv 64 &
aster-sync lan-send 127.0.0.1:53317 sample.asterpack /tmp/aster-lan-recv
```

`lan-send` performs `info → prepare-sync → chunk* → cancel`, verifies that every token equals
`sha256(sessionId:hash)[:16]` (U1 determinism), and checks that receiver-side chunks are
byte-identical to the bundle's CAS chunks. `lan-check` proves a globally routable destination is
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

## Still open

1. S1 ECDSA P-256 self-signed certificates + OS keystores, then real mTLS and TOFU pinning on this
   bearer (`POST /register` is deliberately not implemented yet).
2. UDP multicast discovery, subnet scan, manual-IP fallback and Bluetooth OOB on real hardware.
3. Transport of the bundle `manifest.json` plus chunk resume, so a receiver can call
   `apply_bundle` / `SyncLibrary` and pass the `opc-roundtrip` + `docx-import` fidelity gates
   end-to-end over the network.
4. S4 interface whitelist (VPN / Docker bridge exclusion) and the six-platform-pair matrix.
