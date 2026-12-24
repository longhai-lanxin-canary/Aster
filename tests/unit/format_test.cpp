#include "test_framework.hpp"

#include <aster/format/codec.hpp>
#include <aster/format/preserve_bag.hpp>

namespace {

class FakeCodec final : public aster::format::ICodec {
public:
    std::string_view id() const noexcept override { return "fake"; }
    std::vector<std::string_view> extensions() const noexcept override { return {".fke", "fke"}; }
    bool can_decode(aster::base::ByteView bytes) const noexcept override {
        return bytes.size >= 4 && aster::base::as_string({bytes.data, 4}) == "FAKE";
    }
    aster::base::Result<aster::format::DecodeResult> decode(
        aster::base::ByteView) const override {
        return aster::format::DecodeResult{aster::model::Document{},
                                           aster::format::PreserveBag{}, {}};
    }
    aster::base::Result<aster::base::ByteBuffer> encode(
        const aster::format::DecodeResult&) const override {
        return aster::base::ByteBuffer{};
    }
};

} // namespace

void test_format() {
    using namespace aster::format;
    using aster::base::ByteBuffer;
    using aster::base::Byte;
    using aster::base::as_bytes;

    PreserveBag bag;
    const std::string raw = "<w:sdt>unmodelled bytes</w:sdt>";
    const auto view = as_bytes(raw);
    ASTER_CHECK(bag.add({"part#1", "docx:word/document.xml",
                         ByteBuffer{view.begin(), view.end()}, 0}).has_value());
    ASTER_CHECK(bag.entry_count() == 1);
    ASTER_CHECK(bag.total_bytes() == raw.size());
    ASTER_CHECK(bag.verify_integrity());
    ASTER_CHECK(!bag.add({"part#1", "docx", {}, 0}).has_value());
    ASTER_CHECK(bag.find("part#2") == nullptr);

    const auto expected = PreserveBag::fnv1a64(view);
    ASTER_CHECK(bag.find("part#1") != nullptr);
    ASTER_CHECK(bag.find("part#1")->checksum == expected);
    // 同一字节序列的哈希必须稳定
    ASTER_CHECK(PreserveBag::fnv1a64(view) == expected);

    FakeCodec codec;
    CodecRegistry::instance().register_codec(&codec);
    ASTER_CHECK(CodecRegistry::instance().find_by_extension(".FKE") == &codec);
    ASTER_CHECK(CodecRegistry::instance().detect(as_bytes("FAKE1234")) == &codec);
    ASTER_CHECK(CodecRegistry::instance().detect(as_bytes("XXXX")) == nullptr);
}
