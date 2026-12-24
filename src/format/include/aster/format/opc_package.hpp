#pragma once

#include <aster/base/export.hpp>
#include <aster/base/result.hpp>
#include <aster/base/storage.hpp>
#include <aster/format/preserve_bag.hpp>

#include <cstdint>
#include <map>
#include <string>
#include <string_view>

namespace aster::format {

/// OPC 逻辑部件：ZIP 容器解包后的一个 Part，保留原始字节
struct OpcPart {
    std::string name;                       ///< 例如 "word/document.xml"
    base::ByteBuffer bytes;                 ///< 原始字节，不做规范化
    std::uint16_t compression_method{8};    ///< ZIP DEFLATED；0 = STORED
};

/// OPC 包在内存中的表示（纯逻辑层，ZIP 编解码由 IOpcContainer 在 Phase 1 接入）
class ASTER_API OpcPackage {
public:
    base::Result<void> add_part(OpcPart part);
    const OpcPart* part(std::string_view name) const noexcept;
    bool contains(std::string_view name) const noexcept;
    std::size_t part_count() const noexcept { return parts_.size(); }
    std::size_t total_bytes() const noexcept;

    /// 校验 Preserve Bag 中的原始字节均原样存在于对应 OPC 部件中
    /// PreserveEntry::key 使用 "<part-name>#<fragment-id>" 形式
    bool verify_preserved(const PreserveBag& bag) const noexcept;

    auto begin() const noexcept { return parts_.begin(); }
    auto end() const noexcept { return parts_.end(); }

private:
    std::map<std::string, OpcPart, std::less<>> parts_;
};

/// OPC 容器读写接口：Phase 1 由基于 miniz / zlib 的实现填充
class IOpcContainer {
public:
    virtual ~IOpcContainer() = default;
    virtual base::Result<OpcPackage> unpack(base::ByteView bytes) const = 0;
    virtual base::Result<base::ByteBuffer> pack(const OpcPackage& package) const = 0;
};

} // namespace aster::format
