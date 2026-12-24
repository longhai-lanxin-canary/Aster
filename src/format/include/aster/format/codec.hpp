#pragma once

#include <aster/base/export.hpp>
#include <aster/base/result.hpp>
#include <aster/base/storage.hpp>
#include <aster/format/preserve_bag.hpp>
#include <aster/model/document.hpp>

#include <string>
#include <string_view>
#include <vector>

namespace aster::format {

/// 保真度报告：每一次编解码都必须产出，供兼容性回归与 Fidelity Matrix 使用
struct FidelityReport {
    std::string format_id;
    std::size_t modelled_nodes{0};
    std::size_t preserved_nodes{0};
    std::size_t dropped_nodes{0};
    std::size_t preserved_bytes{0};
    bool byte_equivalent{false};

    double preserved_ratio() const noexcept {
        const auto total = modelled_nodes + preserved_nodes + dropped_nodes;
        return total == 0 ? 1.0 : static_cast<double>(preserved_nodes) / static_cast<double>(total);
    }
};

struct DecodeResult {
    model::Document document;
    PreserveBag bag;
    FidelityReport report;
};

/// 格式编解码器接口：只通过 UDM 纯数据接口工作，不依赖 UI 与排版
class ICodec {
public:
    virtual ~ICodec() = default;
    virtual std::string_view id() const noexcept = 0;
    virtual std::vector<std::string_view> extensions() const noexcept = 0;
    virtual bool can_decode(base::ByteView bytes) const noexcept = 0;
    virtual base::Result<DecodeResult> decode(base::ByteView bytes) const = 0;
    virtual base::Result<base::ByteBuffer> encode(const DecodeResult& result) const = 0;
};

class ASTER_API CodecRegistry {
public:
    static CodecRegistry& instance() noexcept;
    void register_codec(const ICodec* codec);
    const ICodec* find_by_extension(std::string_view ext) const noexcept;
    const ICodec* detect(base::ByteView bytes) const noexcept;
    std::size_t size() const noexcept { return codecs_.size(); }

private:
    std::vector<const ICodec*> codecs_;
};

} // namespace aster::format
