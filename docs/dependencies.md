# Third-Party Dependency Manifest (CORE: All Vendored)

> Corresponds to the [Phase 0 exit criteria](roadmap.md#phase-0--foundation): **all dependencies vendored, buildable offline**.
> Any new dependency must be registered here and pass the `OFFLINE_AUDIT` workflow.
> The vendoring criterion is scoped to the document CORE; OS-provided TLS/keystore libraries used by
> the opt-in `aster-sync` process are recorded separately below (ADR-017).

| Dependency | Version | License | Purpose | Path | Network Symbols |
|---|---|---|---|---|---|
| **miniz** | 2.2.0 | MIT | In-memory ZIP/OPC unpack and repack (DEFLATE/INFLATE) | `third_party/miniz/` | None (`MINIZ_NO_STDIO` at compile time) |

## miniz Adaptation Notes

- Upstream: `https://github.com/richgel999/miniz` tag `2.2.0`
- Full license text: `third_party/miniz/LICENSE`
- Upstream generates `miniz_export.h` via CMake; this repository provides a static-library adaptation
  (`#define MINIZ_EXPORT` empty), see `third_party/miniz/miniz_export.h`
- Built as an independent static library `aster_miniz`, without Aster's strict warning flags / `-Werror`
- Only the in-memory API is used (`mz_zip_reader_init_mem` / `mz_zip_writer_init_heap`); stdio is
  disabled; there are no networking APIs

## License Compatibility

| Layer | License | Upstream Compatibility |
|---|---|---|
| Core library `libaster` (linking `aster_miniz`) | MPL-2.0 | MIT is compatible with MPL-2.0; upstream copyright and license notices are retained |
| Application layer | Apache-2.0 | MIT-compatible |

## Explicitly Excluded Dependencies

| Dependency | Reason for Exclusion |
|---|---|
| Qt Network / libcurl | Violates P1 "offline by construction" |
| HyperFormula 4.x | Switched to a proprietary license on 2026-12-02, breaking the all-open-source requirement |
| Aspose / Spire | Commercial licensing, incompatible with all-open-source |
| System dynamically linked zlib / libzip | Inconsistent versions across three platforms; fails the vendored exit criterion |
| OpenSSL, Qt Network or any TLS stack linked into a CORE target | The document core stays a pure data layer and is audited for zero TLS symbols; TLS lives only in `aster-sync` (ADR-017) |
| Qt Network / libcurl in any target | Violates P1 "offline by construction" |

## SYNC-Process Platform Libraries (Not Vendored, ADR-017)

The "all dependencies vendored" exit criterion applies to the document CORE. The opt-in
`aster-sync` process uses OS-provided TLS and keystore libraries only; none is linked into a CORE
target, and `tools/offline-check/check_symbols.py` fails the audit if any CORE binary carries a
TLS symbol.

| Platform | Library | Purpose | Keystore / private key | Status |
|---|---|---|---|---|
| Linux | System OpenSSL 3.x (`libssl`, `libcrypto`) | TLS 1.3 mutual auth, ECDSA P-256 keygen, self-signed X.509, SPKI SHA-256 pin | `0600` file keystore under the configured directory (libsecret fallback path not yet wired) | Implemented, CI-verified |
| Windows | Schannel + CNG / DPAPI | TLS 1.3 mutual auth, persisted ECDSA P-256 key | CNG persisted key / Current User certificate store | Pending; backend fails closed |
| macOS | Security.framework `SSLContext` + Keychain Services | TLS 1.3 mutual auth, `SecIdentityRef` | Keychain | Pending; backend fails closed |

The S3 LAN bearer, the ADR-017 TLS bearer and the ADR-014 Bluetooth Classic RFCOMM OOB adapter
use only OS socket APIs (POSIX sockets / Winsock2, Linux `AF_BLUETOOTH` / `BTPROTO_RFCOMM`) and the
platform TLS library inside the separate `aster-sync` process; they introduce no vendored
third-party dependency, no bluez development headers and no symbol in any CORE target.
