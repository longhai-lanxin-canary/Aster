#include <aster/platform/offline_guard.hpp>

#include <QApplication>
#include <QLabel>
#include <QMainWindow>

#include <QString>

int main(int argc, char* argv[]) {
    aster::platform::install_offline_guard();

    QApplication app(argc, argv);
    QApplication::setApplicationName(QStringLiteral("Aster Office"));
    QApplication::setApplicationVersion(QStringLiteral("0.1.0-foundation"));

    QMainWindow window;
    window.setWindowTitle(QStringLiteral("Aster Office · Foundation"));
    window.resize(960, 640);
    auto* label = new QLabel(
        QStringLiteral("Aster Office 工程地基\n\n"
                       "当前为架构骨架阶段，尚不可用于文档编辑。\n"
                       "核心库与无头 CLI 可使用 asterc 命令体验。"));
    label->setAlignment(Qt::AlignCenter);
    window.setCentralWidget(label);
    window.show();

    return QApplication::exec();
}
