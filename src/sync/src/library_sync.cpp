#include <aster/sync/library_sync.hpp>

#include <aster/base/sha256.hpp>
#include <aster/format/docx_importer.hpp>
#include <aster/format/opc_package.hpp>
#include <aster/sync/json.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <system_error>
#include <utility>

namespace aster::sync {
namespace {

using base::ByteBuffer;
using base::ByteView;
using base::Error;
using base::ErrorCode;
using base::Result;

namespace fs = std::filesystem;

constexpr std::int64_t kStateSchema = 1;
constexpr std::int64_t kMsPerDay = 24LL * 3600 * 1000;

// ---------------------------------------------------------------------------
// 小工具
// ---------------------------------------------------------------------------

fs::path state_path(const std::string& root) {
    return fs::path{root} / fs::path{std::string{kSyncStateFile}};
}

fs::path document_path(const std::string& root, std::string_view name) {
    return fs::path{root} / fs::path{std::string{name}};
}

Result<void> write_atomic(const fs::path& target, ByteView bytes) {
    std::error_code ec;
    if (!target.parent_path().empty()) {
        fs::create_directories(target.parent_path(), ec);
        if (ec) {
            return Error::make(ErrorCode::Internal, "cannot create directory: " + ec.message());
        }
    }
    fs::path tmp = target;
    tmp += ".aster-tmp";
    {
        std::ofstream out{tmp, std::ios::binary | std::ios::trunc};
        if (!out) return Error::make(ErrorCode::Internal, "cannot open temp file for writing");
        out.write(reinterpret_cast<const char*>(bytes.data),
                  static_cast<std::streamsize>(bytes.size));
        out.flush();
        if (!out.good()) {
            out.close();
            std::error_code ignored;
            fs::remove(tmp, ignored);
            return Error::make(ErrorCode::Internal, "write failed");
        }
    }
    // POSIX：rename 覆盖目标是原子操作；Windows 目标存在时 rename 失败，退化为先删后改名
    fs::rename(tmp, target, ec);
    if (ec) {
        std::error_code ignored;
        fs::remove(target, ignored);
        ec.clear();
        fs::rename(tmp, target, ec);
    }
    if (ec) {
        std::error_code ignored;
        fs::remove(tmp, ignored);
        return Error::make(ErrorCode::Internal, "atomic rename failed: " + ec.message());
    }
    return {};
}

bool read_text_file(const fs::path& path, std::string& out) {
    std::ifstream in{path, std::ios::binary};
    if (!in) return false;
    out.assign(std::istreambuf_iterator<char>{in}, std::istreambuf_iterator<char>{});
    return in.good() || in.eof();
}

std::string sha256_hex(ByteView bytes) {
    return base::sha256(reinterpret_cast<const std::uint8_t*>(bytes.data), bytes.size).hex();
}

std::string lower_ascii(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (const char c : s) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    return out;
}

bool is_valid_name(std::string_view name) {
    if (name.empty() || name == "." || name == "..") return false;
    if (name.front() == '.') return false;  // 包括 .aster-sync 与隐藏文件
    if (name.find('/') != std::string_view::npos) return false;
    if (name.find('\\') != std::string_view::npos) return false;
    if (name.find('\0') != std::string_view::npos) return false;
    return true;
}

Result<void> validate_name(std::string_view name) {
    if (!is_valid_name(name)) {
        return Error::make(ErrorCode::InvalidArgument, "invalid library file name");
    }
    const auto lower = lower_ascii(name);
    if (lower.size() <= 5 || lower.substr(lower.size() - 5) != ".docx") {
        return Error::make(ErrorCode::UnsupportedFormat, "library sync only accepts .docx");
    }
    return {};
}

std::string sanitize_device(std::string_view device) {
    std::string out;
    for (const char c : device) {
        const auto uc = static_cast<unsigned char>(c);
        if (std::isalnum(uc) != 0 || c == '-' || c == '_') {
            out.push_back(c);
        } else {
            out.push_back('-');
        }
        if (out.size() >= 24) break;
    }
    if (out.empty()) out = "device";
    return out;
}

struct UtcParts {
    int year{1970};
    int month{1};
    int day{1};
    int hour{0};
    int minute{0};
    int second{0};
};

/// 毫秒时间戳 → UTC 日历字段（Howard Hinnant 的 civil_from_days，无平台依赖）
UtcParts utc_from_ms(std::int64_t ms) {
    std::int64_t secs = ms / 1000;
    if (ms % 1000 < 0) --secs;
    std::int64_t days = secs / 86400;
    std::int64_t rem = secs % 86400;
    if (rem < 0) {
        rem += 86400;
        --days;
    }
    const std::int64_t z = days + 719468;
    const std::int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    const unsigned doe = static_cast<unsigned>(z - era * 146097);
    const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const std::int64_t y = static_cast<std::int64_t>(yoe) + era * 400;
    const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const unsigned mp = (5 * doy + 2) / 153;
    const unsigned d = doy - (153 * mp + 2) / 5 + 1;
    const unsigned m = mp < 10 ? mp + 3 : mp - 9;
    const std::int64_t year = y + (m <= 2 ? 1 : 0);

    UtcParts p;
    p.year = static_cast<int>(year);
    p.month = static_cast<int>(m);
    p.day = static_cast<int>(d);
    p.hour = static_cast<int>(rem / 3600);
    p.minute = static_cast<int>((rem % 3600) / 60);
    p.second = static_cast<int>(rem % 60);
    return p;
}

std::string format_utc(std::int64_t ms) {
    const UtcParts p = utc_from_ms(ms);
    std::array<char, 32> buf{};
    std::snprintf(buf.data(), buf.size(), "%04d%02d%02d-%02d%02d%02d", p.year, p.month, p.day,
                  p.hour, p.minute, p.second);
    return std::string{buf.data()};
}

VersionVector merge_versions(const VersionVector& a, const VersionVector& b) {
    VersionVector out = a;
    for (const auto& [device, counter] : b) {
        auto it = out.find(device);
        if (it == out.end()) {
            out.emplace(device, counter);
        } else if (counter > it->second) {
            it->second = counter;
        }
    }
    return out;
}

// ---------------------------------------------------------------------------
// 状态编解码（确定性 JSON）
// ---------------------------------------------------------------------------

std::string encode_state(const std::map<std::string, LibraryEntry, std::less<>>& entries) {
    Json list = Json::array_value();
    for (const auto& [name, e] : entries) {
        Json vv = Json::array_value();
        for (const auto& [device, counter] : e.version) {
            Json item = Json::object_value();
            item.set("counter", Json::int_value(static_cast<std::int64_t>(counter)));
            item.set("device", Json::string_value(device));
            vv.push(std::move(item));
        }
        Json j = Json::object_value();
        j.set("deleted", Json::boolean_value(e.deleted));
        j.set("deletedAt", Json::int_value(e.deleted_at_ms));
        j.set("name", Json::string_value(name));
        j.set("origin", Json::string_value(e.origin_device));
        j.set("sha256", Json::string_value(e.sha256));
        j.set("updatedAt", Json::int_value(e.updated_at_ms));
        j.set("version", std::move(vv));
        list.push(std::move(j));
    }
    Json root = Json::object_value();
    root.set("entries", std::move(list));
    root.set("schema", Json::int_value(kStateSchema));
    return root.encode();
}

std::optional<std::int64_t> non_negative_int(const Json* node) {
    if (node == nullptr || node->type() != JsonType::Int || node->as_int() < 0) return std::nullopt;
    return node->as_int();
}

std::optional<LibraryEntry> parse_entry(const Json& j) {
    if (j.type() != JsonType::Object) return std::nullopt;
    const Json* name = j.find("name");
    const Json* sha = j.find("sha256");
    const Json* origin = j.find("origin");
    const Json* deleted = j.find("deleted");
    if (name == nullptr || name->type() != JsonType::Str || !is_valid_name(name->as_string())) {
        return std::nullopt;
    }
    if (sha == nullptr || sha->type() != JsonType::Str) return std::nullopt;
    if (deleted == nullptr || deleted->type() != JsonType::Bool) return std::nullopt;

    LibraryEntry e;
    e.name = name->as_string();
    e.sha256 = sha->as_string();
    e.deleted = deleted->as_bool();
    e.origin_device = origin != nullptr && origin->type() == JsonType::Str ? origin->as_string() : "";
    const auto deleted_at = non_negative_int(j.find("deletedAt"));
    const auto updated_at = non_negative_int(j.find("updatedAt"));
    if (!deleted_at || !updated_at) return std::nullopt;
    e.deleted_at_ms = *deleted_at;
    e.updated_at_ms = *updated_at;

    const Json* vv = j.find("version");
    if (vv == nullptr || vv->type() != JsonType::Array) return std::nullopt;
    for (const auto& item : vv->as_array()) {
        if (item.type() != JsonType::Object) return std::nullopt;
        const Json* device = item.find("device");
        const auto counter = non_negative_int(item.find("counter"));
        if (device == nullptr || device->type() != JsonType::Str || device->as_string().empty() ||
            !counter) {
            return std::nullopt;
        }
        e.version.emplace(device->as_string(), static_cast<std::uint64_t>(*counter));
    }
    return e;
}

} // namespace

// ---------------------------------------------------------------------------
// SyncLibrary
// ---------------------------------------------------------------------------

SyncLibrary::SyncLibrary(std::string root) : root_(std::move(root)) {}

const LibraryEntry* SyncLibrary::find(std::string_view name) const noexcept {
    const auto it = entries_.find(name);
    return it == entries_.end() ? nullptr : &it->second;
}

Result<void> SyncLibrary::load() {
    entries_.clear();
    const fs::path path = state_path(root_);
    std::error_code ec;
    if (!fs::exists(path, ec)) return {};

    std::string text;
    if (!read_text_file(path, text)) {
        return Error::make(ErrorCode::Internal, "cannot read sync state");
    }
    const auto parsed = Json::parse(text);
    if (!parsed || parsed->type() != JsonType::Object) {
        return Error::make(ErrorCode::CorruptData, "sync state is not a valid JSON object");
    }
    const Json* schema = parsed->find("schema");
    if (schema == nullptr || schema->type() != JsonType::Int || schema->as_int() != kStateSchema) {
        return Error::make(ErrorCode::CorruptData, "unsupported sync state schema");
    }
    const Json* list = parsed->find("entries");
    if (list == nullptr || list->type() != JsonType::Array) {
        return Error::make(ErrorCode::CorruptData, "sync state has no entries array");
    }
    for (const auto& item : list->as_array()) {
        auto entry = parse_entry(item);
        if (!entry) return Error::make(ErrorCode::CorruptData, "malformed sync state entry");
        const std::string key = entry->name;
        auto [it, inserted] = entries_.emplace(key, std::move(*entry));
        if (!inserted) return Error::make(ErrorCode::CorruptData, "duplicate sync state entry");
    }
    return {};
}

Result<void> SyncLibrary::save() const {
    const std::string text = encode_state(entries_);
    return write_atomic(state_path(root_), ByteView{
        reinterpret_cast<const base::Byte*>(text.data()), text.size()});
}

Result<LibraryEntry> SyncLibrary::record_local_change(std::string_view name, std::string_view sha256,
                                                      std::string_view device,
                                                      std::int64_t now_ms) {
    auto valid = validate_name(name);
    if (!valid) return valid.error();
    if (sha256.empty() || device.empty()) {
        return Error::make(ErrorCode::InvalidArgument, "sha256 and device are required");
    }
    auto it = entries_.find(name);
    if (it == entries_.end()) {
        LibraryEntry e;
        e.name = std::string{name};
        it = entries_.emplace(e.name, e).first;
    }
    LibraryEntry& e = it->second;
    e.version = advance(std::move(e.version), device);
    e.sha256 = std::string{sha256};
    e.deleted = false;
    e.deleted_at_ms = 0;
    e.updated_at_ms = now_ms;
    e.origin_device = std::string{device};
    const auto saved = save();
    if (!saved) return saved.error();
    return e;
}

std::string SyncLibrary::conflict_name(std::string_view original, std::string_view device,
                                       std::int64_t now_ms) {
    const fs::path p{std::string{original}};
    const std::string stem = p.stem().string();
    const std::string ext = p.extension().string();
    return stem + ".aster-conflict-" + format_utc(now_ms) + "-" + sanitize_device(device) + ext;
}

Result<ApplyOutcome> SyncLibrary::apply_bundle(const BundleView& bundle, std::string_view file_name,
                                               std::int64_t now_ms) {
    auto valid = validate_name(file_name);
    if (!valid) return valid.error();

    auto pkg = aster::sync::apply_bundle(bundle);
    if (!pkg) return pkg.error();
    auto docx = format::default_opc_container().pack(pkg.value());
    if (!docx) return docx.error();
    const ByteBuffer& bytes = docx.value();

    // 入库前保真门禁：与接收端既有门禁同口径（Dropped == 0 且整包覆盖完整）
    auto imported = format::import_docx(ByteView{bytes.data(), bytes.size()});
    if (!imported || imported.value().stats.dropped != 0 ||
        !imported.value().stats.package_coverage_complete()) {
        return Error::make(ErrorCode::CorruptData, "receiver fidelity gate failed");
    }

    const std::string hash = sha256_hex(ByteView{bytes.data(), bytes.size()});
    VersionVector remote;
    for (const auto& [device, counter] : bundle.manifest.version_vector) {
        remote.emplace(device, counter);
    }
    const std::string& remote_device = bundle.manifest.device_id;

    ApplyOutcome out;
    out.file_name = std::string{file_name};
    out.sha256 = hash;
    out.updated_at_ms = now_ms;

    auto promote = [&](std::string_view target, const VersionVector& version,
                       std::string_view origin) -> Result<void> {
        const fs::path path = document_path(root_, target);
        auto written = write_atomic(path, ByteView{bytes.data(), bytes.size()});
        if (!written) return written.error();
        LibraryEntry e;
        e.name = std::string{target};
        e.sha256 = hash;
        e.version = version;
        e.deleted = false;
        e.deleted_at_ms = 0;
        e.updated_at_ms = now_ms;
        e.origin_device = std::string{origin};
        entries_[e.name] = std::move(e);
        return {};
    };

    const auto it = entries_.find(file_name);
    if (it == entries_.end() || it->second.deleted || it->second.sha256 != hash) {
        // 新文档 / 本地已删除（修改胜出）/ 内容不同 → 走版本判定
        bool adopt = true;
        if (it != entries_.end() && !it->second.deleted) {
            const LibraryEntry& local = it->second;
            switch (resolve_sync(local.version, remote, local.sha256, hash)) {
                case ConflictResolution::AdoptRemote:
                    adopt = true;
                    break;
                case ConflictResolution::KeepLocal:
                    out.action = LibraryAction::KeepLocal;
                    return out;
                case ConflictResolution::PreserveBoth:
                    adopt = false;
                    break;
                case ConflictResolution::FastForward:
                    adopt = true;  // 哈希相同已在上面分支处理；此处仅作防御
                    break;
            }
        }
        if (adopt) {
            // 采纳远端内容时保留本地已有计数器（例如墓碑推进过的本机计数），版本向量单调不回退
            const VersionVector version =
                it != entries_.end() ? merge_versions(it->second.version, remote) : remote;
            auto promoted = promote(file_name, version, remote_device);
            if (!promoted) return promoted.error();
            out.action = LibraryAction::AdoptRemote;
            const auto saved = save();
            if (!saved) return saved.error();
            return out;
        }

        // 并发冲突：保留本地文件，另存远端版本为冲突副本
        std::string name = conflict_name(file_name, remote_device, now_ms);
        for (int suffix = 2; entries_.contains(name) || fs::exists(document_path(root_, name));
             ++suffix) {
            const fs::path p{std::string{file_name}};
            name = p.stem().string() + ".aster-conflict-" + format_utc(now_ms) + "-" +
                   sanitize_device(remote_device) + "-" + std::to_string(suffix) +
                   p.extension().string();
        }
        auto promoted = promote(name, remote, remote_device);
        if (!promoted) return promoted.error();
        out.action = LibraryAction::ConflictCopy;
        out.conflict_name = name;
        const auto saved = save();
        if (!saved) return saved.error();
        return out;
    }

    // 内容一致：只合并版本向量（快进状态），不写文档
    LibraryEntry& e = it->second;
    VersionVector merged = merge_versions(e.version, remote);
    out.action = LibraryAction::NoChange;
    if (merged != e.version) {
        e.version = std::move(merged);
        e.updated_at_ms = now_ms;
        const auto saved = save();
        if (!saved) return saved.error();
    }
    return out;
}

Result<bool> SyncLibrary::accept_remote_delete(std::string_view name,
                                               const VersionVector& remote_version,
                                               std::int64_t now_ms) {
    auto valid = validate_name(name);
    if (!valid) return valid.error();

    const fs::path path = document_path(root_, name);
    const auto it = entries_.find(name);
    if (it != entries_.end() && !it->second.deleted) {
        const VersionRelation rel = compare_versions(it->second.version, remote_version);
        if (rel == VersionRelation::Dominates || rel == VersionRelation::Concurrent) {
            return false;  // 修改胜出：本地更新保留，删除被拒绝
        }
    }

    LibraryEntry e;
    if (it != entries_.end()) e = it->second;
    e.name = std::string{name};
    e.version = merge_versions(e.version, remote_version);
    e.deleted = true;
    e.deleted_at_ms = now_ms;
    e.updated_at_ms = now_ms;
    entries_[e.name] = std::move(e);

    std::error_code ec;
    fs::remove(path, ec);  // 文件不存在不是错误
    const auto saved = save();
    if (!saved) return saved.error();
    return true;
}

Result<void> SyncLibrary::record_local_delete(std::string_view name, std::string_view device,
                                              std::int64_t now_ms) {
    auto valid = validate_name(name);
    if (!valid) return valid.error();
    if (device.empty()) return Error::make(ErrorCode::InvalidArgument, "device is required");

    auto it = entries_.find(name);
    if (it == entries_.end()) {
        LibraryEntry e;
        e.name = std::string{name};
        it = entries_.emplace(e.name, std::move(e)).first;
    }
    LibraryEntry& e = it->second;
    e.version = advance(std::move(e.version), device);
    e.deleted = true;
    e.deleted_at_ms = now_ms;
    e.updated_at_ms = now_ms;

    std::error_code ec;
    fs::remove(document_path(root_, name), ec);
    const auto saved = save();
    if (!saved) return saved.error();
    return {};
}

std::size_t SyncLibrary::purge_tombstones(std::int64_t now_ms) {
    std::size_t purged = 0;
    for (auto it = entries_.begin(); it != entries_.end();) {
        const LibraryEntry& e = it->second;
        if (e.deleted && e.deleted_at_ms > 0 && now_ms >= e.deleted_at_ms &&
            now_ms - e.deleted_at_ms >= kTombstoneRetentionMs) {
            it = entries_.erase(it);
            ++purged;
        } else {
            ++it;
        }
    }
    if (purged > 0) {
        (void)save();
    }
    return purged;
}

} // namespace aster::sync
