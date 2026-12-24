#include "test_framework.hpp"

#include <aster/format/codec.hpp>
#include <aster/format/opc_package.hpp>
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

    // OPC 部件与 Preserve Bag 联动校验
    OpcPackage pkg;
    const std::string doc_xml = "<?xml version=\"1.0\"?><w:document>" + raw + "</w:document>";
    const auto dview = as_bytes(doc_xml);
    OpcPart doc_part;
    doc_part.name = "word/document.xml";
    doc_part.bytes.assign(dview.begin(), dview.end());
    doc_part.compression_method = 8;
    ASTER_CHECK(pkg.add_part(doc_part).has_value());
    ASTER_CHECK(!pkg.add_part(doc_part).has_value());
    ASTER_CHECK(pkg.part_count() == 1);
    ASTER_CHECK(pkg.total_bytes() == doc_xml.size());
    ASTER_CHECK(pkg.contains("word/document.xml"));
    PreserveBag anchored_bag;
    (void)anchored_bag.add({"word/document.xml#fragment-1", "docx:word/document.xml",
                            ByteBuffer{view.begin(), view.end()}, 0});
    ASTER_CHECK(pkg.verify_preserved(anchored_bag));  // raw_bytes 原样存在于 document.xml

    PreserveBag bad_bag;
    const std::string foreign = "not-in-package";
    const auto fview = as_bytes(foreign);
    (void)bad_bag.add({"word/document.xml#fragment-2", "docx",
                       ByteBuffer{fview.begin(), fview.end()}, 0});
    ASTER_CHECK(!pkg.verify_preserved(bad_bag));

    // miniz OPC 容器：pack → unpack 往返（真实 ZIP 字节）
    const auto& container = default_opc_container();
    const auto packed = container.pack(pkg);
    ASTER_CHECK(packed.has_value());
    if (packed.has_value()) {
        const aster::base::ByteView zview{packed.value().data(), packed.value().size()};
        const auto unpacked = container.unpack(zview);
        ASTER_CHECK(unpacked.has_value());
        if (unpacked.has_value()) {
            ASTER_CHECK(unpacked.value().part_count() == 1);
            const auto* doc = unpacked.value().part("word/document.xml");
            ASTER_CHECK(doc != nullptr);
            ASTER_CHECK(doc->bytes == pkg.part("word/document.xml")->bytes);
            ASTER_CHECK(unpacked.value().verify_preserved(anchored_bag));
        }
        // 二次打包的解压结果必须与首次一致
        const auto repacked = container.pack(unpacked.value());
        ASTER_CHECK(repacked.has_value());
        if (repacked.has_value()) {
            const auto twice = container.unpack(
                aster::base::ByteView{repacked.value().data(), repacked.value().size()});
            ASTER_CHECK(twice.has_value());
            if (twice.has_value()) {
                ASTER_CHECK(twice.value().part("word/document.xml")->bytes ==
                            pkg.part("word/document.xml")->bytes);
            }
        }
    }
    const std::string garbage = "not a zip archive";
    ASTER_CHECK(!container.unpack(as_bytes(garbage)).has_value());
}
