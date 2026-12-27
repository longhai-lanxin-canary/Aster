# Third-Party Dependency Manifest (All Vendored)

> Corresponds to the [Phase 0 exit criteria](roadmap.md#phase-0--foundation): **all dependencies vendored, buildable offline**.
> Any new dependency must be registered here and pass the `OFFLINE_AUDIT` workflow.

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
| OpenSSL / Qt Network for S1 mTLS | Not yet vendored; the vendoring / minimal-PKI decision is still open (see ADR-010 and ADR-014) |

The S3 LAN bearer uses only OS socket APIs (POSIX sockets / Winsock2) inside the separate
`aster-sync` process; it introduces no new third-party dependency and no symbol in any CORE target.
