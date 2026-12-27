#pragma once

#include <aster/base/export.hpp>

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace aster::format {
class OpcPackage;
}

namespace aster::sync {

/// 内容寻址块引用：hash 为原始块字节的 SHA-256（64 字符小写十六进制）
struct ChunkRef {
    std::string hash;
    std::size_t offset{0};
    std::size_t size{0};
};

/// 部件清单：保留 ZIP 元数据，使接收端能重建逐字节一致的 OPC 包
struct PartManifest {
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
    std::vector<ChunkRef> chunks;
};

struct PackageIndex {
    std::vector<PartManifest> parts;
    std::size_t total_bytes{0};
    std::size_t total_chunks{0};
};

/// 从 OPC 包按 128 KiB 切块并建立 CAS 索引（纯数据，不读写文件）
ASTER_API PackageIndex build_package_index(const format::OpcPackage& package);

/// 从索引中取出所有块哈希（去重，保持首次出现顺序）
ASTER_API std::vector<std::string> all_chunk_hashes(const PackageIndex& index);

/// 接收端已知 available 时，返回仍需传输的块哈希
ASTER_API std::vector<std::string> missing_chunk_hashes(
    const PackageIndex& index, const std::vector<std::string>& available);

} // namespace aster::sync
