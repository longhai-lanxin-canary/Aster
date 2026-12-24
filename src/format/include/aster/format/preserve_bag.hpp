#pragma once

#include <aster/base/export.hpp>
#include <aster/base/result.hpp>
#include <aster/base/storage.hpp>
#include <aster/base/types.hpp>

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace aster::format {

/// 保真条目：保存未建模片段的原始字节，以及它在文档树中的锚点位置
struct PreserveEntry {
    std::string key;                 ///< 例如 "word/document.xml#fragment-17"
    std::string origin;              ///< 来源格式与部件，例如 "docx:word/document.xml"
    base::ByteBuffer raw_bytes;      ///< 原始字节，逐字节写回，不做规范化
    std::uint64_t checksum{0};       ///< FNV-1a 64，用于往返完整性校验
};

/// Preserve Bag：三态保真机制的载体
///
/// 规则：
///   1. 能建模的片段进入 UDM，状态 Modelled，可编辑；
///   2. 不能建模的片段进入 Preserve Bag，状态 Preserved，只读且原样字节写回；
///   3. 任何 Dropped 都必须显式记录在 Fidelity Matrix 中，禁止静默丢弃。
class ASTER_API PreserveBag {
public:
    base::Result<void> add(PreserveEntry entry);
    const PreserveEntry* find(std::string_view key) const noexcept;
    bool verify_integrity() const noexcept;
    std::size_t entry_count() const noexcept { return entries_.size(); }
    std::size_t total_bytes() const noexcept;

    auto begin() const noexcept { return entries_.begin(); }
    auto end() const noexcept { return entries_.end(); }

    static std::uint64_t fnv1a64(base::ByteView bytes) noexcept;

private:
    std::map<std::string, PreserveEntry, std::less<>> entries_;
};

} // namespace aster::format
