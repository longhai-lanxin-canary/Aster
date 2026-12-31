#include "writer_window.hpp"

#include <aster/font/font_stack.hpp>
#include <aster/platform/offline_guard.hpp>

#include <QApplication>
#include <QLocale>
#include <QStringList>

int main(int argc, char* argv[]) {
    // 默认语言与基础语言：English (C locale)
    QLocale::setDefault(QLocale::C);
    aster::platform::install_offline_guard();

    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("Aster Office"));
    QApplication::setApplicationVersion(QStringLiteral("0.1.0-foundation"));

    const auto fonts = aster::font::make_font_stack();
    WriterWindow window(fonts.get());
    const QStringList args = QApplication::arguments();
    if (args.size() > 1 && !args.at(1).startsWith('-')) {
        (void)window.open_file(args.at(1));
    } else {
        window.new_document();
    }
    window.show();
    return QApplication::exec();
}
