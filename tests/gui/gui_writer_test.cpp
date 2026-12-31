#include "../../src/app/src/shell/writer_window.hpp"
#include "../../src/app/src/shell/writer_view.hpp"

#include <aster/font/font_stack.hpp>
#include <aster/format/docx_importer.hpp>
#include <aster/platform/offline_guard.hpp>

#include <QApplication>
#include <QByteArray>
#include <QFile>
#include <QKeyEvent>
#include <QLocale>
#include <QMenuBar>
#include <QProcessEnvironment>
#include <QString>

#include <cstdio>
#include <string>
#include <vector>

namespace {

int g_checks = 0;
int g_failures = 0;

#define CHECK(expr) do { \
    ++g_checks; \
    if (!(expr)) { \
        ++g_failures; \
        std::fprintf(stderr, "GUI FAIL %s:%d: %s\n", __FILE__, __LINE__, #expr); \
    } \
} while (0)

void type_text(QWidget* target, const QString& text) {
    QKeyEvent event(QEvent::KeyPress, Qt::Key_Space, Qt::NoModifier, text);
    QApplication::sendEvent(target, &event);
}

void press_key(QWidget* target, Qt::Key key) {
    QKeyEvent event(QEvent::KeyPress, key, Qt::NoModifier);
    QApplication::sendEvent(target, &event);
}

std::string document_text(const aster::format::DocxImportResult& imported) {
    const auto& doc = imported.document;
    const auto* root = doc.node(doc.root());
    if (root == nullptr) return {};
    std::string out;
    for (const auto pid : root->children()) {
        const auto* para = doc.node(pid);
        if (para == nullptr || para->kind() != aster::model::NodeKind::Paragraph) continue;
        for (const auto rid : para->children()) {
            const auto* run = doc.node(rid);
            if (run == nullptr || run->kind() != aster::model::NodeKind::Run) continue;
            if (const auto* prop = run->properties().get("text")) {
                if (const auto* text = std::get_if<std::string>(prop)) out += *text;
            }
        }
        out.push_back('\n');
    }
    return out;
}

} // namespace

int main(int argc, char** argv) {
    QLocale::setDefault(QLocale::C);
    aster::platform::install_offline_guard();
    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("Aster Office"));

    const QString out_path = argc > 1 ? QString::fromLocal8Bit(argv[1])
                                      : QStringLiteral("/tmp/aster-gui-writer.docx");
    const auto fonts = aster::font::make_font_stack();
    CHECK(fonts != nullptr);
    CHECK(QLocale().name() == QStringLiteral("C"));
#if defined(ASTER_HAS_FREETYPE)
    CHECK(fonts->backend_name() == "freetype-harfbuzz-icu");
    const auto shaped = fonts->shape({"sans-serif", 10.5}, "Aster");
    CHECK(!shaped.glyphs.empty() && shaped.width_pt > 0.0);
    CHECK(shaped.line_height_pt > 0.0);
    const auto breaks = fonts->line_break_opportunities("Hello world");
    CHECK(!breaks.empty() && breaks.front() == 0 && breaks.back() == 11);
#endif

    WriterWindow window(fonts.get());
    window.show();
    app.processEvents();
    window.new_document();
    CHECK(window.document_count() == 1);
    auto* view = window.current_view();
    CHECK(view != nullptr);

    const auto menus = window.menuBar()->actions();
    CHECK(menus.size() >= 4);
    if (menus.size() >= 4) {
        CHECK(menus[0]->text() == QStringLiteral("&File"));
        CHECK(menus[1]->text() == QStringLiteral("&Edit"));
        CHECK(menus[2]->text() == QStringLiteral("&View"));
        CHECK(menus[3]->text() == QStringLiteral("&Help"));
    }
    CHECK(view->status_text().contains("Page 1 / 1"));
    CHECK(view->status_text().contains("0 words"));
    CHECK(view->fidelity_text().contains("Dropped=0"));
    CHECK(view->fidelity_text().contains("Offline guard on"));

    type_text(view, QStringLiteral("Hello Aster"));
    CHECK(view->status_text().contains("2 words"));
    press_key(view, Qt::Key_Return);
    CHECK(view->status_text().contains("Paragraph 2 / 2"));
    type_text(view, QStringLiteral("Second paragraph"));
    CHECK(view->status_text().contains("4 words"));

    view->undo();
    CHECK(view->status_text().contains("2 words"));
    view->redo();
    CHECK(view->status_text().contains("4 words"));

    CHECK(window.save_to(out_path));
    QFile saved(out_path);
    CHECK(saved.open(QIODevice::ReadOnly));
    if (saved.isOpen()) {
        const QByteArray bytes = saved.readAll();
        const auto imported = aster::format::import_docx(
            aster::base::ByteView{reinterpret_cast<const aster::base::Byte*>(bytes.data()),
                                  static_cast<std::size_t>(bytes.size())});
        CHECK(imported.has_value());
        if (imported) {
            CHECK(imported.value().stats.dropped == 0);
            CHECK(imported.value().stats.package_coverage_complete());
            const std::string text = document_text(imported.value());
            CHECK(text.find("Hello Aster") != std::string::npos);
            CHECK(text.find("Second paragraph") != std::string::npos);
        }
    }
    CHECK(window.open_file(out_path));
    CHECK(window.document_count() == 2);
    CHECK(window.current_view() != nullptr);
    if (window.current_view() != nullptr) {
        CHECK(window.current_view()->status_text().contains("4 words"));
    }

    if (argc > 2) {
        CHECK(window.open_file(QString::fromLocal8Bit(argv[2])));
        auto* external = window.current_view();
        CHECK(external != nullptr);
        if (external != nullptr) {
            CHECK(external->fidelity_text().contains("Dropped=0"));
            CHECK(external->status_text().contains("Page 1 /"));
            const QString before = external->status_text();
            type_text(external, QStringLiteral("Z"));
            CHECK(external->status_text() != before);
        }
    }

    const QString shot = QProcessEnvironment::systemEnvironment().value("ASTER_UI_SCREENSHOT");
    if (!shot.isEmpty()) {
        window.grab().save(shot);
    }

    std::printf("GUI writer integration: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
