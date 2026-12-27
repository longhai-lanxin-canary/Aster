# ADR-014: Three-Tier Local Transport Ladder (Bluetooth / Wi-Fi Direct / Same-LAN)

- **Status**: Proposed
- **Date**: 2026-12-27

## Context

The requirement is to sync documents and preferences via Bluetooth and Wi-Fi Direct. Verified 2026 platform capabilities show that neither technology is universally available to a cross-platform desktop application:

| Capability | Windows | macOS | Linux |
|---|---|---|---|
| Bluetooth Classic / BLE Central | ✅ | ✅ | ✅ |
| BLE Peripheral | ❌ (Qt does not support it) | ✅ | ✅ |
| Wi-Fi Direct (802.11 P2P) | ⚠️ WinRT `Windows.Devices.WiFiDirect`, requires C++/WinRT + `WfdsSvc` + WFD driver + `wiFiDirect` capability | ❌ **No third-party API** (restricted to AirDrop / AirPrint) | ✅ NetworkManager / `wpa_supplicant` D-Bus |
| Same-LAN mDNS + TLS 1.3 | ✅ | ✅ | ✅ |

`WlanAPI.h` on Windows does not expose P2P discovery or GO Negotiation. Making Wi-Fi Direct mandatory would leave macOS and many Windows machines permanently unable to sync.

## Decision

Adopt a **three-tier transport ladder** with a universal baseline:

1. **Bluetooth (Classic RFCOMM or BLE)** — discovery, out-of-band pairing bootstrap (Noise `IKpsk2` + numeric comparison + fingerprint), and small preference payloads. Never the default bulk channel.
2. **Wi-Fi Direct P2P** — opportunistic high-throughput channel for CAS document chunks when both peers and their OS expose it (Linux NetworkManager D-Bus, Windows WinRT).
3. **Same-LAN direct (mDNS/DNS-SD + TLS 1.3 with pinned device certificates)** — the **guaranteed, universally available bulk baseline** on all three desktop platforms.

Selection rules:
- Bluetooth discovers and authenticates; bulk transfer upgrades to Wi-Fi Direct if available, otherwise to same-LAN direct.
- If neither bulk path is available, preferences still sync over Bluetooth; document chunks are deferred with an explicit UI message.
- Transport choice is surfaced in the UI and must reflect the actual link (never label same-LAN TCP as "Wi-Fi Direct").
- A security failure aborts the session without downgrade; only capability absence triggers a fallback.

## Rationale

- Honest cross-platform coverage: macOS is a first-class target in Aster's architecture, and this is the only design that works there.
- Bluetooth's low bandwidth (~2.1 Mbps Classic, 1–3 Mbps BLE) makes it suitable for discovery and preference sync, not multi-megabyte office documents.
- Wi-Fi Direct provides routerless high throughput where supported, satisfying the user's intent without becoming a hard dependency.
- All bulk links carry TLS 1.3 / Noise encryption with pinned identity keys; the link technology is never trusted for confidentiality.

## Rejected Alternatives

| Alternative | Reason for Rejection |
|---|---|
| Wi-Fi Direct only | Broken on macOS; driver-dependent on Windows |
| Bluetooth only | Too slow for real document libraries (a single 10 MiB docx takes minutes) |
| USB cable / local AP only | Either requires extra hardware or hijacks the user's Wi-Fi interface |
| Ad-hoc Wi-Fi without mDNS baseline | Unreliable on Windows/macOS and provides no universal fallback |

## Consequences

- `aster-sync` needs three transport adapters behind a single `ILinkTransport` interface and a capability-negotiation step.
- macOS ships with Bluetooth + same-LAN only; Linux and capable Windows machines gain the Wi-Fi Direct accelerator.
- Windows adapter requires C++/WinRT and runtime detection of `WfdsSvc` + WFD driver support; the core CMake build must not require WinRT when the adapter is absent.
- CI can test the transport state machine with mock adapters; real Wi-Fi Direct / Bluetooth interoperability requires physical device matrix testing (not automatable in CI).

## Current Implementation Status

⬜ Design only.
