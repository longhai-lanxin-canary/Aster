#pragma once

#include <aster/base/export.hpp>
#include <aster/base/result.hpp>
#include <aster/base/storage.hpp>
#include <aster/format/preserve_bag.hpp>

#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace aster::format {

/// OPC 逻辑部件：ZIP 容器解包后的一个 Part，保留原始字节与 ZIP 元数据
struct OpcPart {
    std::string name;                       ///< 例如 "word/document.xml"
    base::ByteBuffer bytes;                 ///< 原始字节，不做规范化
    std::uint16_t compression_method{8};    ///< ZIP DEFLATED；0 = STORED
    std::uint16_t version_made_by{20};
    std::uint16_t version_needed{20};
    std::uint16_t bit_flag{0};
    std::uint16_t internal_attr{0};
    std::uint32_t external_attr{0};
    std::int64_t mtime{0};                  ///< DOS/ZIP 时间戳转换后的 time_t
    std::string comment;
};

/// OPC 包在内存中的表示（纯逻辑层，ZIP 编解码由 IOpcContainer 在 Phase 1 接入）
class ASTER_API OpcPackage {
public:
    base::Result<void> add_part(OpcPart part);
    const OpcPart* part(std::string_view name) const noexcept;
    OpcPart* part(std::string_view name) noexcept;
    bool contains(std::string_view name) const noexcept;
    std::size_t part_count() const noexcept { return parts_.size(); }
    std::size_t total_bytes() const noexcept;

    /// 校验 Preserve Bag 中的原始字节均原样存在于对应 OPC 部件中
    /// PreserveEntry::key 使用 "<part-name>#<fragment-id>" 形式
    bool verify_preserved(const PreserveBag& bag) const noexcept;

    auto begin() const noexcept { return parts_.begin(); }
    auto end() const noexcept { return parts_.end(); }

    /// 按原始 ZIP 条目顺序返回部件指针，用于整包字节级往返
    std::vector<const OpcPart*> ordered_parts() const noexcept;

private:
    std::map<std::string, OpcPart, std::less<>> parts_;
    std::vector<std::string> order_;
};

/// OPC 容器读写接口，由 vendored miniz 实现
class IOpcContainer {
public:
    virtual ~IOpcContainer() = default;
    virtual base::Result<OpcPackage> unpack(base::ByteView bytes) const = 0;
    virtual base::Result<base::ByteBuffer> pack(const OpcPackage& package) const = 0;
};

/// 获取默认 OPC 容器实现（进程内单例，无状态、线程安全）
ASTER_API const IOpcContainer& default_opc_container() noexcept;

} // namespace aster::format
