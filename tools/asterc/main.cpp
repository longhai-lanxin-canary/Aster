#include <aster/base/logging.hpp>
#include <aster/base/storage.hpp>
#include <aster/edit/command.hpp>
#include <aster/font/font_stack.hpp>
#include <aster/formula/engine.hpp>
#include <aster/format/codec.hpp>
#include <aster/format/preserve_bag.hpp>
#include <aster/layout/engine.hpp>
#include <aster/model/document.hpp>
#include <aster/platform/offline_guard.hpp>
#include <aster/render/display_list.hpp>

#include <cstdio>
#include <string>
#include <string_view>

namespace {

constexpr std::string_view kVersion = "0.1.0-foundation";

void print_help() {
    std::printf(
        "asterc — Aster Office 无头命令行工具 (离线)\n"
        "版本: %.*s\n\n"
        "用法:\n"
        "  asterc --version         显示版本\n"
        "  asterc --help            显示帮助\n"
        "  asterc offline-check     安装离线守卫并报告状态\n"
        "  asterc info              运行核心模块自检\n",
        static_cast<int>(kVersion.size()), kVersion.data());
}

int offline_check() {
    const auto status = aster::platform::install_offline_guard();
    const bool ok = status == aster::platform::OfflineGuardStatus::Installed ||
                    status == aster::platform::OfflineGuardStatus::ViolationDetected;
    std::printf("[offline-check] guard status = %d, probe = %s, violations = %zu\n",
                static_cast<int>(status),
                aster::platform::probe_offline_guard() ? "pass" : "inactive",
                aster::platform::violation_count());
    return ok ? 0 : 1;
}

int info() {
    aster::platform::install_offline_guard();

    aster::model::Document doc;
    const auto para = doc.create_node(aster::model::NodeKind::Paragraph);
    const auto preserved = doc.create_node(aster::model::NodeKind::Unknown,
                                           aster::model::NodeState::Preserved);
    if (!para || !preserved) {
        std::fprintf(stderr, "core self-check failed: create_node\n");
        return 1;
    }
    (void)doc.append(doc.root(), para.value());
    (void)doc.append(doc.root(), preserved.value());
    (void)doc.node(para.value())->set_property("fo:font-size", std::int64_t{1050});

    aster::format::PreserveBag bag;
    const std::string raw = "<w:customXml w:uri=\"urn:example\">raw</w:customXml>";
    const auto bytes = aster::base::as_bytes(raw);
    (void)bag.add({"word/document.xml#fragment-1", "docx:word/document.xml",
                   aster::base::ByteBuffer{bytes.begin(), bytes.end()}, 0});
    (void)doc.node(preserved.value())->set_preserved(
        aster::base::ByteBuffer{bytes.begin(), bytes.end()});

    const auto counts = doc.state_counts();
    aster::formula::FormulaError err = aster::formula::FormulaError::None;
    const auto value = aster::formula::evaluate_numeric("12/4", &err);

    std::printf("asterc %.*s\n", static_cast<int>(kVersion.size()), kVersion.data());
    std::printf("  UDM nodes       : modelled=%zu preserved=%zu dropped=%zu\n",
                counts.modelled, counts.preserved, counts.dropped);
    std::printf("  Preserve Bag    : entries=%zu bytes=%zu integrity=%s\n",
                bag.entry_count(), bag.total_bytes(),
                bag.verify_integrity() ? "ok" : "FAILED");
    std::printf("  Formula 12/4    : %s\n",
                value ? aster::formula::format_excel_number(value.value()).c_str()
                      : "ERROR");
    std::printf("  Offline guard   : %s\n",
                aster::platform::probe_offline_guard() ? "active" : "inactive");
    return bag.verify_integrity() && value ? 0 : 1;
}

} // namespace

int main(int argc, char* argv[]) {
    if (argc < 2) {
        print_help();
        return 0;
    }
    const std::string_view cmd{argv[1]};
    if (cmd == "--version" || cmd == "-v") {
        std::printf("%.*s\n", static_cast<int>(kVersion.size()), kVersion.data());
        return 0;
    }
    if (cmd == "--help" || cmd == "-h") {
        print_help();
        return 0;
    }
    if (cmd == "offline-check") {
        return offline_check();
    }
    if (cmd == "info") {
        return info();
    }
    std::fprintf(stderr, "unknown command: %.*s (use --help)\n",
                 static_cast<int>(cmd.size()), cmd.data());
    return 2;
}
