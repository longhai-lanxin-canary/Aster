# ADR-009: Build-Time and Runtime Enforcement of Offline Guarantees

- **Status**: Proposed (partially landed in the foundation phase)
- **Date**: 2026-12-23

## Context

If "works offline" remains only a product claim or a coding convention, one accidentally introduced
HTTP request, telemetry SDK, or remote font fetch breaks it. In government, enterprise, and classified
intranet scenarios, this is not a functional defect but a security incident.

## Decision

**Offline is a build artifact, not a promise.** Four layers of enforcement:

1. **Dependency pruning**: core libraries do not link Qt Network / libcurl or other networking modules; Qt is limited to required components such as Widgets
2. **Link-time symbol scanning**: `tools/offline-check/check_symbols.py` scans undefined symbols in binaries and fails on `socket` / `connect` / `getaddrinfo` / `QtNetwork`
3. **CI network-namespace verification**: `tools/offline-check/check_network.sh` runs `asterc` and unit tests under `unshare -n`
4. **Runtime assertions**: `aster::platform::install_offline_guard()` installs a policy at process startup; seccomp-bpf / NetworkExtension deny-all / WFP to follow

## Rationale

- Blocking at build time is far cheaper than post-release audits
- Symbol scanning and `unshare -n` are automatable and reproducible, serving as required CI gates
- External resource fetches during document parsing (remote images, external stylesheets, font URLs) are likewise forbidden, see [SECURITY.md](../../SECURITY.md)

## Rejected Alternatives

| Alternative | Reason for Rejection |
|---|---|
| Runtime "offline mode" toggle | The toggle can be switched off by mistake, and networking code remains in the binary |
| Code review only | Not automatable and cannot provide verifiable evidence |
| Firewall rules | A property of the deployment environment, not of the software itself |

## Current Implementation Status

✅ Symbol scanning, `unshare -n` CI, and the runtime assertion skeleton are in place; 11 binaries verified locally with zero network symbols.
⬜ Real socket interception (seccomp-bpf, etc.) to be hardened in the remainder of Phase 0.
