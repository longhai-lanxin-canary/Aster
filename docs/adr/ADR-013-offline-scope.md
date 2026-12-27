# ADR-013: Scoped Offline Guarantee for Local-Only Sync

- **Status**: Proposed (supersedes the scope of [ADR-009](ADR-009-offline-by-construction.md); requires approval)
- **Date**: 2026-12-27

## Context

ADR-009 defines "offline is a build artifact" as **zero network capability at compile time**: all binaries must be free of `socket` / `connect` / `getaddrinfo` / `QtNetwork` symbols, and CI runs everything under `unshare -n`. The new requirement to synchronise documents and preferences between devices over Bluetooth and Wi-Fi Direct is impossible under that literal rule, because any local link transport requires sockets or OS Bluetooth APIs.

We must not simply weaken ADR-009 — that would destroy the verifiable property that makes Aster credible in government, enterprise, and classified-intranet deployments.

## Decision

Refine the product guarantee to **"Zero Internet, Zero Cloud, Zero Ambient Listening"** and enforce it by process isolation:

1. **The document core (L1–L5, format adaptation, `asterc`, document workers) keeps ADR-009 unchanged**: zero network symbols, no Qt Network, `unshare -n` CI, runtime abort on any socket creation.
2. **Sync lives in a separate `aster-sync` executable**, never linked into core targets. Communication with the document process uses local IPC only (socketpair / named pipe) carrying `ExportPackage`, `ImportPackage`, and `PrefsDiff` messages.
3. **`aster-sync` is policy-scoped to local transports only**: allowed destinations are loopback, link-local (`169.254.0.0/16`, `fe80::/10`), local LAN interfaces, Bluetooth addresses, and local multicast discovery; **any globally routable IPv4/IPv6 destination, WAN DNS, or HTTP proxy is refused by a pre-`connect()` destination check and enforced by seccomp-bpf (Linux) / WFP (Windows) / network policy (macOS)**.
4. **CI gains an egress-denial test**: `aster-sync` runs in a network namespace containing `lo` plus a dummy globally routable route and must fail to reach the latter. Symbol scanning of document targets is unchanged.
5. Sync is **opt-in**: no persistent background listener or automatic discovery; discovery windows are bounded and user-initiated.

## Rationale

- Preserves the original security property where it matters (the document engine and its parsers, which are the attack surface for untrusted files).
- Makes the new local-only egress boundary machine-verifiable rather than a coding convention.
- Matches the multi-process isolation model already planned in ADR-008 (document worker crash isolation) — adding a second sandboxed helper process is architecturally consistent.
- Satisfies the user's requirement without introducing a cloud account, relay, or internet dependency.

## Rejected Alternatives

| Alternative | Reason for Rejection |
|---|---|
| Link Qt Network / Bluetooth into the main application | Pollutes every binary with network symbols; invalidates the existing CI gate and enlarges the untrusted-file attack surface |
| Add a runtime "offline mode" toggle | A toggle can be switched off by mistake; the capability remains in the binary (already rejected in ADR-009) |
| Rely on OS firewall rules alone | A property of the deployment environment, not of the software itself |
| Keep ADR-009 literally and decline sync | Does not meet the stated product requirement |

## Consequences

- ADR-009 remains valid for all document targets; its text is **not** rewritten (ADRs are immutable), but its scope is explicitly narrowed by this ADR.
- A new build target, IPC protocol, and scoped network policy must be maintained and audited.
- `tools/offline-check/check_symbols.py` and `check_network.sh` need a target-classification mode so document targets keep the strict gate while `aster-sync` gets the scoped gate.
- `install_offline_guard()` needs two policies: strict deny-all in the document process, local-only allow-list in `aster-sync`.

## Current Implementation Status

✅ **S0 landed**: `aster-sync` is a separate opt-in executable; `aster_sync_core` is a pure-data library
with zero network symbols. `cmake/OfflineVerify.cmake` writes `build/offline-targets.json` with CORE / SYNC
classification; `tools/offline-check/check_symbols.py` supports `--class-file` and a `SYNC_LOCAL_ALLOWLIST`
(currently empty). `aster-sync egress-check` enforces the pre-`connect()` destination policy (public DENY,
local ALLOW), and `check_network.sh` runs the sync helper under `unshare -n`. CI asserts a deterministic
`protocol-vector` SHA-256 for cross-platform uniformity.

⬜ Pending S1: real socket interception (seccomp-bpf / WFP / macOS policy), local transport adapters,
the IPC bridge to the document process, and the local-API allow-list entries.
