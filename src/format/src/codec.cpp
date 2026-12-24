#include <aster/format/codec.hpp>

#include <algorithm>
#include <cctype>

namespace aster::format {

CodecRegistry& CodecRegistry::instance() noexcept {
    static CodecRegistry registry;
    return registry;
}

void CodecRegistry::register_codec(const ICodec* codec) {
    if (codec == nullptr) {
        return;
    }
    const auto it = std::find(codecs_.begin(), codecs_.end(), codec);
    if (it == codecs_.end()) {
        codecs_.push_back(codec);
    }
}

const ICodec* CodecRegistry::find_by_extension(std::string_view ext) const noexcept {
    std::string normalized{ext};
    if (!normalized.empty() && normalized.front() == '.') {
        normalized.erase(normalized.begin());
    }
    std::transform(normalized.begin(), normalized.end(), normalized.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

    for (const auto* codec : codecs_) {
        for (const auto candidate : codec->extensions()) {
            std::string c{candidate};
            if (!c.empty() && c.front() == '.') {
                c.erase(c.begin());
            }
            std::transform(c.begin(), c.end(), c.begin(),
                           [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
            if (c == normalized) {
                return codec;
            }
        }
    }
    return nullptr;
}

const ICodec* CodecRegistry::detect(base::ByteView bytes) const noexcept {
    if (bytes.empty()) {
        return nullptr;
    }
    for (const auto* codec : codecs_) {
        if (codec->can_decode(bytes)) {
            return codec;
        }
    }
    return nullptr;
}

} // namespace aster::format
