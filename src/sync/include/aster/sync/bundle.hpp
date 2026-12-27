#pragma once

#include <aster/base/export.hpp>
#include <aster/base/result.hpp>
#include <aster/base/storage.hpp>
#include <aster/sync/cas_index.hpp>
#include <aster/sync/protocol.hpp>
#include <aster/sync/version_vector.hpp>

#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace aster::format {
class OpcPackage;
}

namespace aster::sync {

inline constexpr std::string_view kBundleManifestName = "manifest.json";
inline constexpr std::string_view kBundleChunkPrefix = "chunks/";

/// 同步载荷中的部件元数据（含 ZIP 元数据，保证重组装逐字节一致）
struct BundlePart {
    std::string name;
    std::size_t size{0};
    std::string sha256;
    std::uint16_t compression_method{8};
    std::uint16_t version_made_by{20};
    std::uint16_t version_needed{20};
    std::uint16_t bit_flag{0};
    std::uint16_t internal_attr{0};
    std::uint32_t external_attr{0};
    std::int64_t mtime{0};
    std::string comment;
    std::vector<std::string> chunk_hashes;
};

struct BundleManifest {
    std::string protocol_version{ kProtocolVersion };
    std::string device_id;
    std::vector<std::pair<std::string, std::uint64_t>> version_vector;
    std::vector<BundlePart> parts;
};

/// 已校验的同步载荷视图：每个块的 SHA-256 均已核对
struct BundleView {
    BundleManifest manifest;
    std::map<std::string, base::ByteBuffer, std::less<>> chunks;
    std::size_t total_bytes{0};
};

/// 由 OPC 包生成传输无关同步载荷（载荷本身也是一个 ZIP/OPC 包）。
/// 只用 vendored miniz + 本仓库 SHA-256，不需要任何新的第三方依赖或网络 API。
ASTER_API base::Result<base::ByteBuffer> create_bundle(
    const format::OpcPackage& document, VersionVector version, std::string_view device_id);

/// 解析并逐块校验同步载荷；任何校验和不符、清单缺失或协议版本不匹配均返回错误
ASTER_API base::Result<BundleView> read_bundle(base::ByteView bytes);

/// 与接收端已有 CAS 块比对，得出仍需传输的块（差量同步的核心）
ASTER_API std::vector<std::string> missing_bundle_chunks(
    const BundleView& bundle, const std::vector<std::string>& available);

/// 按清单重组装为 OPC 包，保留部件顺序与 ZIP 元数据；供后续 pack 与保真门禁使用
ASTER_API base::Result<format::OpcPackage> apply_bundle(const BundleView& bundle);

/// 从 BundleView 构造载荷字节（用于差量裁剪后的再分发）
ASTER_API base::Result<base::ByteBuffer> repack_bundle(const BundleView& bundle);

} // namespace aster::sync
