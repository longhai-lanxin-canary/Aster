# ADR-014: Unified Two-Tier Local Transport Baseline (Bluetooth + Same-LAN)

- **Status**: Proposed (revised 2026-12-27 to enforce cross-platform uniformity)
- **Date**: 2026-12-27

## Context

The requirement is to synchronise documents and preferences between desktop devices over Bluetooth and local Wi-Fi, with **all three desktop platforms unified** — identical flows, protocol, capabilities, and release gates on Windows, macOS, and Linux.

Verified 2026 platform capabilities:

| Capability | Windows | macOS | Linux | Shared by all? |
|---|---|---|---|---|
| Bluetooth Classic (RFCOMM) via Qt Bluetooth | ✅ | ✅ | ✅ (BlueZ 5.x) | **Yes** |
| BLE Central via Qt Bluetooth | ✅ | ✅ | ✅ | Yes |
| BLE Peripheral via Qt Bluetooth | ❌ Qt unsupported | ✅ | ✅ | No |
| Wi-Fi Direct P2P third-party API | ⚠️ WinRT `Windows.Devices.WiFiDirect` + `WfdsSvc` + WFD driver + `wiFiDirect` capability | ❌ **No third-party API** (AirDrop/AirPrint only; Bluetooth+Wi-Fi hybrid is Apple-ecosystem-only) | ✅ NetworkManager / `wpa_supplicant` D-Bus | No |
| Same-LAN mDNS/DNS-SD + TLS 1.3 | ✅ | ✅ | ✅ | **Yes** |

`WlanAPI.h` does not expose P2P discovery or GO Negotiation on Windows. Any baseline that includes Wi-Fi Direct or BLE Peripheral necessarily creates a platform-specific feature split, violating the unification constraint.

## Decision

**The unified baseline has exactly two transports, both using the same protocol on all three platforms:**

1. **Bluetooth Classic RFCOMM** — discovery, out-of-band pairing bootstrap (Noise `IKpsk2` + numeric comparison + fingerprint), and small preference payloads. Avoid BLE Peripheral so Windows is never a second-class platform.
2. **Same-LAN direct (mDNS/DNS-SD + TLS 1.3 with pinned device certificates)** — **all document CAS chunks**, identical on Windows, macOS, and Linux.

**Routerless direct sync without platform divergence**: when no shared LAN exists, all three platforms show the same user guide to enable a temporary hotspot (Windows Mobile Hotspot / macOS Internet Sharing / Linux `nmcli dev wifi hotspot` / phone hotspot). The transport layer is agnostic to whether the LAN originates from a router or a hotspot, so no platform-specific code path or UI state is introduced. Bluetooth pairing state is retained while waiting.

**Uniformity contract**:
- U1: one wire protocol, one chunk format, one Noise/TLS profile, one conflict rule; no `#ifdef` branches in protocol encoding
- U2: one UI flow and identical capability set on all platforms
- U3: no platform-exclusive API in the baseline
- U4: all six platform pairs (Win↔Win, Win↔macOS, Win↔Linux, mac↔mac, mac↔Linux, Linux↔Linux) pass the same S0–S5 exit criteria before release

**Wi-Fi Direct is an optional post-baseline accelerator (S6)** behind the same `ILinkTransport` interface on Linux and capable Windows. It must use the identical protocol, fall back transparently to the baseline, and never introduce a UI state or capability unavailable on macOS. It is excluded from the unified release gate.

## Rationale

- Achieves genuine cross-desktop unification: the only transports in the release contract are ones all three OSes support natively through Qt + standard local networking.
- Delivers routerless high-speed sync through a user-provided hotspot rather than a platform-fragmented P2P API — identical UX and identical bandwidth characteristics everywhere.
- Bluetooth's ~2.1 Mbps is appropriate for discovery and preference sync, not multi-megabyte office documents; same-LAN Wi-Fi provides full local throughput.
- All bulk links carry TLS 1.3 with pinned identity keys; no link technology is trusted for confidentiality.

## Rejected Alternatives

| Alternative | Reason for Rejection |
|---|---|
| Wi-Fi Direct as a baseline tier | Broken on macOS; driver-dependent on Windows; violates unification |
| BLE Peripheral as baseline | Qt does not support it on Windows |
| Bluetooth only | Too slow for real document libraries |
| Separate per-OS sync protocols / UI flows | Explicitly forbidden by the unification constraint |
| macOS MultipeerConnectivity | Apple-ecosystem only; unavailable on Windows/Linux |

## Consequences

- `aster-sync` needs two baseline transport adapters (Bluetooth Classic, same-LAN) plus a shared `ILinkTransport` contract; platform code is confined to OS adapters below that interface.
- S4 delivers one identical hotspot / shared-LAN setup guide across all three platforms, with localised text only.
- Six-pair hardware acceptance matrix is a release gate; CI can test the state machine with mock adapters, but real Bluetooth/Wi-Fi interoperability requires physical device testing.
- Windows Wi-Fi Direct adapter (S6) must not require WinRT when the optional accelerator is disabled.

## Current Implementation Status

⬜ Design only.
