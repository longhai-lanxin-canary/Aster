# ADR-015: Content-Addressed, Fidelity-Preserving Document Sync

- **Status**: Proposed
- **Date**: 2026-12-27

## Context

Aster's defining invariant is byte-level fidelity: `Preserve Bag` anchors every byte of `document.xml` via exact spans, unmodelled elements are read-only, and `Dropped` must always be zero. A document export that re-serialises the UDM would destroy unmodelled bytes and invalidate the fidelity gates established in Phase 1. Sync must not become a back door around those guarantees.

## Decision

**Synchronise the original OPC package bytes as content-addressed (SHA-256) chunks, never the UDM.**

1. Build a part manifest from `aster::format::OpcPackage`: part name, size, SHA-256, and ZIP metadata (compression method, timestamp, attributes, entry order).
2. Split each part into 128 KiB fixed-size chunks identified by `sha256(chunk_bytes)`; maintain a local CAS chunk store shared across all documents.
3. On sync, exchange part manifests first, then transmit only chunks the receiver does not already have.
4. Reassemble the OPC package on the receiver using the manifest, verify every chunk hash, and run the existing fidelity gates (`opc-roundtrip`, `docx-import`: `Dropped == 0`, span / other-part / package coverage complete, Preserve Bag integrity `ok`) before atomically promoting the file into the library.
5. Track document convergence with a per-device version vector (device ID → monotonic counter), following the Syncthing BEP model. On divergent edits, **preserve both versions** (`<name>.aster-conflict-<UTC>-<device>.<ext>`); never silently overwrite and never perform automatic byte-level three-way merge. Delete vs. modify resolves in favour of modification with a conflict copy retained.

## Rationale

- **Fidelity-preserving by construction**: the receiver obtains the exact original bytes, then rebuilds its own UDM and Preserve Bag locally. Sync cannot introduce `Dropped` nodes or alter unmodelled spans.
- **Bandwidth-efficient**: a one-paragraph edit in a 10 MiB document transfers roughly one 128 KiB chunk plus the manifest; identical boilerplate and media are deduplicated globally.
- Reuses existing infrastructure (`OpcPackage`, `PreserveBag`, `CodecRegistry`, `asterc` fidelity gates) instead of introducing a second serialisation format.
- Version vectors and conflict-copy semantics are a proven local-first pattern (Syncthing BEP v1); avoiding automatic merge is the correct trade-off when byte fidelity is the product promise.

## Rejected Alternatives

| Alternative | Reason for Rejection |
|---|---|
| Serialise the UDM and sync the model | Loses Preserve Bag bytes or requires shipping the bag anyway; risks corrupting fidelity |
| CRDT over document nodes | Cannot represent arbitrary unmodelled OOXML bytes; conflicts with P2 byte fidelity |
| Whole-file transfer only | Simple, but wastes bandwidth on large documents and media |
| Last-writer-wins overwrite | Silently destroys one device's edits — unacceptable for office documents |

## Consequences

- A local CAS chunk store and part-manifest index must be added to `aster-sync`, with garbage collection reference-counted by the library.
- Chunk-level encryption is not required (the transport is already authenticated and encrypted end-to-end), but chunk hashes are verified on receipt.
- Conflict copies become normal library files and participate in subsequent sync rounds.
- Deletion tombstones require bounded retention (default 90 days) to avoid resurrection on reconnect.

## Current Implementation Status

🟡 **Transport-independent payload layer landed**: `src/sync/cas_index.*` builds a 128 KiB
SHA-256 CAS index over `OpcPackage`; `src/sync/bundle.*` implements `create_bundle` /
`read_bundle` / `apply_bundle` / `repack_bundle` / `missing_bundle_chunks` with a deterministic
JSON `manifest.json` (part metadata, ZIP metadata, version vector, chunk hash list) and one
`chunks/<sha256>` entry per block. Every chunk and reassembled part is SHA-256 verified; corrupted
payloads are rejected. `aster-sync bundle-create` / `bundle-inspect` / `bundle-apply` / `bundle-diff`
close the `docx → bundle → docx` loop, and the receiver passes the existing `opc-roundtrip` and
`docx-import` fidelity gates. A one-paragraph edit produces a **1-chunk delta**. No new dependency
is used (vendored miniz + in-repo SHA-256), and no socket is introduced.

✅ **Receiving library landed** (`src/sync/library_sync.*`): version-vector decisions
(adopt / keep-local / conflict-copy / no-change), conflict copies, delete-vs-modify resolution,
90-day tombstones and a fidelity gate before atomic promotion.

✅ **mTLS transport, chunk resume and receiver auto-promotion landed**: `aster-sync` carries the
CAS chunks over the ADR-017 TLS 1.3 mTLS bearer (`lan-serve-tls` / `lan-send-tls`, SPKI pinning via
`trust.db`), transfers `manifest.json` as an ordinary CAS block, grants only missing chunks on
idempotent `prepare-sync` resume, and can automatically finalise each completed session into
`SyncLibrary` (`[library-root] [doc-name]`). The fidelity gate and version-vector decision run before
any promotion, so concurrent divergent edits yield a conflict copy rather than a silent overwrite.
Bluetooth carries only the OOB identity/bootstrap channel, never bulk document bytes.

⬜ Pending: Windows Schannel/CNG and macOS Security.framework/Keychain backends, Windows/macOS
RFCOMM adapters, six-pair hardware matrix, and 100-document real-corpus validation.
