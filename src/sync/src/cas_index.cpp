#include <aster/sync/cas_index.hpp>

#include <aster/base/sha256.hpp>
#include <aster/format/opc_package.hpp>
#include <aster/sync/protocol.hpp>

#include <algorithm>
#include <set>

namespace aster::sync {

PackageIndex build_package_index(const format::OpcPackage& package) {
    PackageIndex index;
    for (const auto* part : package.ordered_parts()) {
        if (part == nullptr) continue;
        PartManifest m;
        m.name = part->name;
        m.size = part->bytes.size();
        m.sha256 = base::sha256(reinterpret_cast<const std::uint8_t*>(part->bytes.data()),
                           part->bytes.size()).hex();
        m.compression_method = part->compression_method;
        m.version_made_by = part->version_made_by;
        m.version_needed = part->version_needed;
        m.bit_flag = part->bit_flag;
        m.internal_attr = part->internal_attr;
        m.external_attr = part->external_attr;
        m.mtime = part->mtime;
        m.comment = part->comment;

        std::size_t offset = 0;
        while (offset < part->bytes.size()) {
            const std::size_t size = std::min(kChunkSize, part->bytes.size() - offset);
            ChunkRef ref;
            ref.offset = offset;
            ref.size = size;
            ref.hash = base::sha256(
                reinterpret_cast<const std::uint8_t*>(part->bytes.data() + offset), size).hex();
            m.chunks.push_back(std::move(ref));
            offset += size;
        }
        index.total_bytes += part->bytes.size();
        index.total_chunks += m.chunks.size();
        index.parts.push_back(std::move(m));
    }
    return index;
}

std::vector<std::string> all_chunk_hashes(const PackageIndex& index) {
    std::vector<std::string> out;
    std::set<std::string> seen;
    for (const auto& part : index.parts) {
        for (const auto& chunk : part.chunks) {
            if (seen.insert(chunk.hash).second) out.push_back(chunk.hash);
        }
    }
    return out;
}

std::vector<std::string> missing_chunk_hashes(const PackageIndex& index,
                                              const std::vector<std::string>& available) {
    const std::set<std::string> have(available.begin(), available.end());
    std::vector<std::string> out;
    std::set<std::string> emitted;
    for (const auto& hash : all_chunk_hashes(index)) {
        if (have.count(hash) == 0 && emitted.insert(hash).second) out.push_back(hash);
    }
    return out;
}

} // namespace aster::sync
