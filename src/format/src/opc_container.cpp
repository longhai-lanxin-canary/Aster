#include <aster/format/opc_package.hpp>

#include <miniz.h>

#include <cstring>

namespace aster::format {
namespace {

/// 基于 vendored miniz 2.2.0 的纯内存 OPC/ZIP 容器实现（无 stdio、无网络）
class MinizOpcContainer final : public IOpcContainer {
public:
    base::Result<OpcPackage> unpack(base::ByteView bytes) const override {
        if (bytes.empty() || bytes.data == nullptr) {
            return base::Error::make(base::ErrorCode::InvalidArgument, "empty opc archive");
        }
        mz_zip_archive zip{};
        if (!mz_zip_reader_init_mem(&zip, bytes.data, bytes.size, 0)) {
            return base::Error::make(base::ErrorCode::CorruptData,
                                     "mz_zip_reader_init_mem failed");
        }
        struct Guard {
            mz_zip_archive* z;
            ~Guard() { mz_zip_reader_end(z); }
        } guard{&zip};

        OpcPackage package;
        const mz_uint count = mz_zip_reader_get_num_files(&zip);
        for (mz_uint i = 0; i < count; ++i) {
            mz_zip_archive_file_stat stat{};
            if (!mz_zip_reader_file_stat(&zip, i, &stat)) {
                return base::Error::make(base::ErrorCode::CorruptData,
                                         "failed to read opc entry stat");
            }
            if (stat.m_is_encrypted || !stat.m_is_supported) {
                return base::Error::make(base::ErrorCode::UnsupportedFormat,
                                         "encrypted or unsupported zip entry: " +
                                             std::string(stat.m_filename));
            }
            std::size_t extracted_size = 0;
            void* extracted = mz_zip_reader_extract_to_heap(&zip, i, &extracted_size, 0);
            if (extracted == nullptr) {
                return base::Error::make(base::ErrorCode::CorruptData,
                                         "failed to extract opc entry: " +
                                             std::string(stat.m_filename));
            }
            OpcPart part;
            part.name = stat.m_filename;
            const auto* raw = reinterpret_cast<const base::Byte*>(extracted);
            part.bytes.assign(raw, raw + extracted_size);
            mz_free(extracted);

            part.compression_method = static_cast<std::uint16_t>(stat.m_method);
            part.version_made_by = stat.m_version_made_by;
            part.version_needed = stat.m_version_needed;
            part.bit_flag = stat.m_bit_flag;
            part.internal_attr = stat.m_internal_attr;
            part.external_attr = stat.m_external_attr;
#ifndef MINIZ_NO_TIME
            part.mtime = static_cast<std::int64_t>(stat.m_time);
#endif
            part.comment.assign(stat.m_comment, stat.m_comment + stat.m_comment_size);

            auto result = package.add_part(std::move(part));
            if (!result) {
                return result.error();
            }
        }
        return package;
    }

    base::Result<base::ByteBuffer> pack(const OpcPackage& package) const override {
        mz_zip_archive zip{};
        if (!mz_zip_writer_init_heap(&zip, 0, 0)) {
            return base::Error::make(base::ErrorCode::Internal,
                                     "mz_zip_writer_init_heap failed");
        }
        struct Guard {
            mz_zip_archive* z;
            bool active{true};
            ~Guard() { if (active) { mz_zip_writer_end(z); } }
            void release() noexcept { active = false; }
        } guard{&zip};

        for (const auto* part : package.ordered_parts()) {
            const mz_uint level = part->compression_method == 0
                                      ? 0U
                                      : static_cast<mz_uint>(MZ_DEFAULT_LEVEL);
            MZ_TIME_T mtime = static_cast<MZ_TIME_T>(part->mtime);
            MZ_TIME_T* mtime_ptr = part->mtime != 0 ? &mtime : nullptr;
            const char* comment = part->comment.empty() ? nullptr : part->comment.data();
            const auto comment_size = static_cast<mz_uint16>(part->comment.size());

            const mz_bool ok = mz_zip_writer_add_mem_ex_v2(
                &zip, part->name.c_str(), part->bytes.data(), part->bytes.size(),
                comment, comment_size, level, 0, 0, mtime_ptr,
                nullptr, 0, nullptr, 0);
            if (!ok) {
                return base::Error::make(base::ErrorCode::Internal,
                                         "failed to write opc entry: " + part->name);
            }
        }

        void* output = nullptr;
        std::size_t output_size = 0;
        if (!mz_zip_writer_finalize_heap_archive(&zip, &output, &output_size)) {
            return base::Error::make(base::ErrorCode::Internal,
                                     "mz_zip_writer_finalize_heap_archive failed");
        }
        const auto* raw = reinterpret_cast<const base::Byte*>(output);
        base::ByteBuffer bytes(raw, raw + output_size);
        mz_free(output);
        guard.release();
        mz_zip_writer_end(&zip);
        return bytes;
    }
};

} // namespace

const IOpcContainer& default_opc_container() noexcept {
    static const MinizOpcContainer container;
    return container;
}

} // namespace aster::format
