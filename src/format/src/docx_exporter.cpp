#include <aster/format/docx_exporter.hpp>

#include <utility>

namespace aster::format {

base::Result<base::ByteBuffer> export_docx_clean(const DocxImportResult& imported) {
    if (!imported.is_clean()) {
        return base::Error::make(base::ErrorCode::UnsupportedFormat,
                                 "dirty document export is not implemented in v1");
    }
    if (!imported.stats.byte_coverage_complete()) {
        return base::Error::make(base::ErrorCode::CorruptData,
                                 "incomplete span coverage: refusing to write");
    }
    if (imported.package.part_count() == 0 ||
        !imported.package.contains("word/document.xml")) {
        return base::Error::make(base::ErrorCode::InvalidArgument,
                                 "import result has no source OPC package");
    }
    if (!imported.stats.package_coverage_complete() ||
        !imported.package.verify_preserved(imported.bag)) {
        return base::Error::make(base::ErrorCode::CorruptData,
                                 "incomplete package coverage: refusing to write");
    }
    const auto doc_xml = imported.rebuild_document_xml();
    if (!doc_xml) {
        return doc_xml.error();
    }

    OpcPackage out = imported.package;  // 保持条目顺序与全部部件原始字节
    auto* part = out.part("word/document.xml");
    if (part == nullptr) {
        return base::Error::make(base::ErrorCode::Internal, "document.xml vanished");
    }
    if (part->bytes != doc_xml.value()) {
        return base::Error::make(base::ErrorCode::Internal,
                                 "clean rebuild differs from original document.xml");
    }
    return default_opc_container().pack(out);
}

base::Result<base::ByteBuffer> export_docx(const DocxImportResult& imported) {
    if (!imported.stats.byte_coverage_complete()) {
        return base::Error::make(base::ErrorCode::CorruptData,
                                 "incomplete span coverage: refusing to write");
    }
    if (imported.package.part_count() == 0 ||
        !imported.package.contains("word/document.xml")) {
        return base::Error::make(base::ErrorCode::InvalidArgument,
                                 "import result has no source OPC package");
    }
    if (!imported.stats.package_coverage_complete() ||
        !imported.package.verify_preserved(imported.bag)) {
        return base::Error::make(base::ErrorCode::CorruptData,
                                 "incomplete package coverage: refusing to write");
    }
    const auto doc_xml = imported.rebuild_document_xml();
    if (!doc_xml) {
        return doc_xml.error();
    }

    // 脏 span 的字节已局部更新，同步刷新其 Preserve Bag 锚点
    PreserveBag updated_bag;
    for (const auto& span : imported.spans) {
        const auto* entry = imported.bag.find(span.key);
        if (entry == nullptr) {
            return base::Error::make(base::ErrorCode::CorruptData,
                                     "missing preserve entry for span: " + span.key);
        }
        PreserveEntry updated = *entry;
        if (span.patched_bytes.has_value()) {
            updated.raw_bytes = *span.patched_bytes;
            updated.checksum = PreserveBag::fnv1a64(
                base::ByteView{updated.raw_bytes.data(), updated.raw_bytes.size()});
        }
        auto added = updated_bag.add(std::move(updated));
        if (!added) {
            return added.error();
        }
    }
    // 整部件不透明锚点导出时字节不变，原条目直接带入更新后的 Preserve Bag
    for (const auto& name : imported.opaque_parts) {
        const auto* entry = imported.bag.find(name + "#whole");
        if (entry == nullptr) {
            return base::Error::make(base::ErrorCode::CorruptData,
                                     "missing opaque preserve entry: " + name);
        }
        auto added = updated_bag.add(*entry);
        if (!added) return added.error();
    }
    if (!updated_bag.verify_integrity()) {
        return base::Error::make(base::ErrorCode::CorruptData,
                                 "updated Preserve Bag integrity check failed");
    }

    OpcPackage out = imported.package;  // 保持条目顺序与其余部件原始字节
    auto* part = out.part("word/document.xml");
    if (part == nullptr) {
        return base::Error::make(base::ErrorCode::Internal, "document.xml vanished");
    }
    part->bytes = doc_xml.value();
    if (!out.verify_preserved(updated_bag)) {
        return base::Error::make(base::ErrorCode::Internal,
                                 "rebuilt document.xml does not match Preserve Bag spans");
    }
    return default_opc_container().pack(out);
}

} // namespace aster::format
