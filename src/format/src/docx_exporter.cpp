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

} // namespace aster::format
