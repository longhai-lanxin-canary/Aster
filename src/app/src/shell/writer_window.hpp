#pragma once

#include <aster/edit/writer_session.hpp>
#include <aster/font/font_stack.hpp>

#include <QMainWindow>

#include <memory>
#include <vector>

class QLabel;
class QScrollArea;
class QTabWidget;
class QCloseEvent;
class WriterView;

enum class CommandId {
    New,
    Open,
    Save,
    SaveAs,
    Exit,
    Undo,
    Redo,
    InsertParagraph,
    DeleteParagraph,
    SelectAll,
    ZoomIn,
    ZoomOut,
    ZoomReset,
    About,
};

/// Aster Writer 主窗口：经典桌面三行结构 + 命令总线 + 多文档标签。
/// 所有界面文案使用英文（C locale 基础语言）。
class WriterWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit WriterWindow(const aster::font::IFontStack* fonts, QWidget* parent = nullptr);

    bool open_file(const QString& path);
    bool save_to(const QString& path);
    void new_document();
    WriterView* current_view() const;
    bool run_command(CommandId id);
    void set_zoom(double zoom);
    double zoom() const noexcept { return zoom_; }
    int document_count() const;
    QString current_file() const;

protected:
    void closeEvent(QCloseEvent* event) override;

private:
    struct DocumentTab {
        WriterView* view{nullptr};
        QScrollArea* scroll{nullptr};
        std::unique_ptr<aster::edit::WriterSession> session;
        QString file_path;
        bool modified{false};
    };

    void build_ui();
    bool create_tab_from_bytes(const QByteArray& bytes, const QString& path,
                               const QString& title);
    void add_tab(DocumentTab tab, const QString& title);
    void update_status();
    bool save_current(bool save_as);
    void close_tab(int index);
    int current_index() const;

    const aster::font::IFontStack* fonts_;
    QTabWidget* tabs_{nullptr};
    QLabel* status_left_{nullptr};
    QLabel* status_fidelity_{nullptr};
    QLabel* status_zoom_{nullptr};
    std::vector<DocumentTab> docs_;
    double zoom_{1.0};
};
