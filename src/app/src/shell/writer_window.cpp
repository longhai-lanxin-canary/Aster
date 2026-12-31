#include "writer_window.hpp"
#include "writer_view.hpp"

#include <aster/base/storage.hpp>

#include <QAction>
#include <QByteArray>
#include <QCloseEvent>
#include <QFile>
#include <QFileDialog>
#include <QFrame>
#include <QKeySequence>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QScrollArea>
#include <QWidget>
#include <QSizePolicy>
#include <QStatusBar>
#include <QTabWidget>
#include <QToolBar>
#include <QToolButton>

#include <algorithm>
#include <cmath>
#include <utility>

namespace {

QString file_name_of(const QString& path) {
    const int slash = static_cast<int>(std::max(path.lastIndexOf('/'), path.lastIndexOf('\\')));
    return slash >= 0 ? path.mid(slash + 1) : path;
}

} // namespace

WriterWindow::WriterWindow(const aster::font::IFontStack* fonts, QWidget* parent)
    : QMainWindow(parent), fonts_(fonts) {
    setWindowTitle("Aster Office · Fully Offline");
    resize(1120, 760);
    build_ui();
}

void WriterWindow::build_ui() {
    setStyleSheet(R"(
        QMainWindow { background: #EEF1F4; }
        QMenuBar { background: #FFFFFF; border-bottom: 1px solid #E2E6EB; }
        QToolBar { background: #FFFFFF; border-bottom: 1px solid #E2E6EB; spacing: 4px; padding: 5px 10px; }
        QToolButton { border: 1px solid transparent; border-radius: 4px; padding: 4px 8px; }
        QToolButton:hover { background: #E8EEF7; border-color: #D3E1F8; }
        QToolButton:pressed { background: #D8E5FA; }
        QTabWidget::pane { border: none; background: #EEF1F4; }
        QTabBar::tab { background: #E7EBEF; color: #4A5563; padding: 7px 16px;
                       border: 1px solid #D5DAE0; border-bottom: none; }
        QTabBar::tab:selected { background: #FFFFFF; color: #1C2430; }
        QStatusBar { background: #FFFFFF; border-top: 1px solid #E2E6EB; }
    )");

    auto* menu = menuBar();
    auto bind = [this](QAction* action, CommandId id) {
        connect(action, &QAction::triggered, this, [this, id]() { (void)run_command(id); });
        return action;
    };

    auto* file_menu = menu->addMenu("&File");
    bind(file_menu->addAction("&New", QKeySequence::New), CommandId::New);
    bind(file_menu->addAction("&Open…", QKeySequence::Open), CommandId::Open);
    bind(file_menu->addAction("&Save", QKeySequence::Save), CommandId::Save);
    bind(file_menu->addAction("Save &As…", QKeySequence::SaveAs), CommandId::SaveAs);
    file_menu->addSeparator();
    bind(file_menu->addAction("E&xit", QKeySequence::Quit), CommandId::Exit);

    auto* edit_menu = menu->addMenu("&Edit");
    bind(edit_menu->addAction("&Undo", QKeySequence::Undo), CommandId::Undo);
    bind(edit_menu->addAction("&Redo", QKeySequence::Redo), CommandId::Redo);
    edit_menu->addSeparator();
    bind(edit_menu->addAction("Insert &Paragraph", QKeySequence(Qt::CTRL | Qt::Key_Return)),
         CommandId::InsertParagraph);
    bind(edit_menu->addAction("Delete Paragraph", QKeySequence()), CommandId::DeleteParagraph);
    bind(edit_menu->addAction("Select &All", QKeySequence::SelectAll), CommandId::SelectAll);

    auto* view_menu = menu->addMenu("&View");
    bind(view_menu->addAction("Zoom &In", QKeySequence::ZoomIn), CommandId::ZoomIn);
    bind(view_menu->addAction("Zoom &Out", QKeySequence::ZoomOut), CommandId::ZoomOut);
    bind(view_menu->addAction("Reset Zoom", QKeySequence(Qt::CTRL | Qt::Key_0)),
         CommandId::ZoomReset);

    auto* help_menu = menu->addMenu("&Help");
    bind(help_menu->addAction("&About Aster Office"), CommandId::About);

    auto* toolbar = addToolBar("Standard");
    toolbar->setMovable(false);
    auto* badge = new QLabel("Offline · C locale · Fidelity");
    badge->setStyleSheet("color:#5A6675; padding:0 12px; font-size:11px;");
    toolbar->addWidget(badge);
    toolbar->addSeparator();
    auto* btn_open = new QToolButton(toolbar);
    btn_open->setText("Open");
    connect(btn_open, &QToolButton::clicked, this, [this]() { (void)run_command(CommandId::Open); });
    toolbar->addWidget(btn_open);
    auto* btn_save = new QToolButton(toolbar);
    btn_save->setText("Save");
    connect(btn_save, &QToolButton::clicked, this, [this]() { (void)run_command(CommandId::Save); });
    toolbar->addWidget(btn_save);
    toolbar->addSeparator();
    auto* btn_undo = new QToolButton(toolbar);
    btn_undo->setText("Undo");
    connect(btn_undo, &QToolButton::clicked, this, [this]() { (void)run_command(CommandId::Undo); });
    toolbar->addWidget(btn_undo);
    auto* btn_redo = new QToolButton(toolbar);
    btn_redo->setText("Redo");
    connect(btn_redo, &QToolButton::clicked, this, [this]() { (void)run_command(CommandId::Redo); });
    toolbar->addWidget(btn_redo);
    toolbar->addSeparator();
    auto* btn_para = new QToolButton(toolbar);
    btn_para->setText("+ Paragraph");
    connect(btn_para, &QToolButton::clicked, this,
            [this]() { (void)run_command(CommandId::InsertParagraph); });
    toolbar->addWidget(btn_para);
    auto* spacer = new QWidget(toolbar);
    spacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    toolbar->addWidget(spacer);
    status_zoom_ = new QLabel("100%", toolbar);
    status_zoom_->setStyleSheet("color:#5A6675; font-size:11px;");
    toolbar->addWidget(status_zoom_);

    tabs_ = new QTabWidget(this);
    tabs_->setTabsClosable(true);
    tabs_->setDocumentMode(true);
    connect(tabs_, &QTabWidget::tabCloseRequested, this, [this](int index) { close_tab(index); });
    connect(tabs_, &QTabWidget::currentChanged, this, [this](int) { update_status(); });
    setCentralWidget(tabs_);

    status_left_ = new QLabel("Page 1 / 1   ·   0 words", this);
    status_fidelity_ = new QLabel("Offline guard on", this);
    statusBar()->addWidget(status_left_, 1);
    statusBar()->addPermanentWidget(status_fidelity_, 2);
}

int WriterWindow::current_index() const {
    return tabs_ == nullptr ? -1 : tabs_->currentIndex();
}

WriterView* WriterWindow::current_view() const {
    const int idx = current_index();
    if (idx < 0 || static_cast<std::size_t>(idx) >= docs_.size()) return nullptr;
    return docs_[static_cast<std::size_t>(idx)].view;
}

int WriterWindow::document_count() const {
    return tabs_ == nullptr ? 0 : tabs_->count();
}

QString WriterWindow::current_file() const {
    const int idx = current_index();
    if (idx < 0 || static_cast<std::size_t>(idx) >= docs_.size()) return {};
    return docs_[static_cast<std::size_t>(idx)].file_path;
}

bool WriterWindow::create_tab_from_bytes(const QByteArray& bytes, const QString& path,
                                         const QString& title) {
    auto session = std::make_unique<aster::edit::WriterSession>();
    const auto loaded = session->load(
        aster::base::ByteView{reinterpret_cast<const aster::base::Byte*>(bytes.data()),
                              static_cast<std::size_t>(bytes.size())});
    if (!loaded) {
        QMessageBox::warning(this, "Open failed",
                             QString::fromStdString(loaded.error().message));
        return false;
    }
    auto* view = new WriterView(session.get(), fonts_);
    auto* scroll = new QScrollArea(tabs_);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidget(view);
    view->set_zoom(zoom_);
    DocumentTab tab;
    tab.view = view;
    tab.scroll = scroll;
    tab.session = std::move(session);
    tab.file_path = path;
    add_tab(std::move(tab), title);
    return true;
}

bool WriterWindow::open_file(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        QMessageBox::warning(this, "Open failed", "Cannot read " + path);
        return false;
    }
    return create_tab_from_bytes(file.readAll(), path, file_name_of(path));
}

void WriterWindow::new_document() {
    QFile file(":/blank.docx");
    if (!file.open(QIODevice::ReadOnly)) return;
    (void)create_tab_from_bytes(file.readAll(), {}, "Untitled.docx");
}

void WriterWindow::add_tab(DocumentTab tab, const QString& title) {
    const int index = tabs_->addTab(tab.scroll, title);
    tabs_->setCurrentIndex(index);
    WriterView* view = tab.view;
    docs_.push_back(std::move(tab));
    connect(view, &WriterView::changed, this, [this, view]() {
        for (auto& doc : docs_) {
            if (doc.view == view) {
                doc.modified = doc.session->dirty();
                const int idx = tabs_->indexOf(doc.scroll);
                const QString base = doc.file_path.isEmpty() ? QString("Untitled.docx")
                                                             : file_name_of(doc.file_path);
                if (idx >= 0) tabs_->setTabText(idx, doc.modified ? base + " *" : base);
                break;
            }
        }
        update_status();
    });
    view->relayout();
    update_status();
}

void WriterWindow::update_status() {
    auto* view = current_view();
    status_left_->setText(view ? view->status_text() : "No document");
    status_fidelity_->setText(view ? view->fidelity_text() : "Offline guard on");
    status_zoom_->setText(QString("%1%").arg(std::lround(zoom_ * 100.0)));
}

bool WriterWindow::save_to(const QString& path) {
    const int idx = current_index();
    if (idx < 0 || static_cast<std::size_t>(idx) >= docs_.size()) return false;
    auto& tab = docs_[static_cast<std::size_t>(idx)];
    const auto bytes = tab.session->save();
    if (!bytes) {
        QMessageBox::warning(this, "Save failed",
                             QString::fromStdString(bytes.error().message));
        return false;
    }
    QFile out(path);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        QMessageBox::warning(this, "Save failed", "Cannot write " + path);
        return false;
    }
    out.write(reinterpret_cast<const char*>(bytes.value().data()),
              static_cast<qint64>(bytes.value().size()));
    out.close();
    tab.file_path = path;
    tab.modified = false;
    tabs_->setTabText(idx, file_name_of(path));
    update_status();
    return true;
}

bool WriterWindow::save_current(bool save_as) {
    const int idx = current_index();
    if (idx < 0 || static_cast<std::size_t>(idx) >= docs_.size()) return false;
    QString path = docs_[static_cast<std::size_t>(idx)].file_path;
    if (path.isEmpty() || save_as) {
        path = QFileDialog::getSaveFileName(this, "Save Document", "Untitled.docx",
                                            "Word documents (*.docx)");
        if (path.isEmpty()) return false;
        if (!path.endsWith(".docx", Qt::CaseInsensitive)) path += ".docx";
    }
    return save_to(path);
}

void WriterWindow::close_tab(int index) {
    if (index < 0 || static_cast<std::size_t>(index) >= docs_.size()) return;
    auto& tab = docs_[static_cast<std::size_t>(index)];
    if (tab.modified) {
        const auto answer = QMessageBox::question(
            this, "Unsaved changes",
            "Save changes to " + file_name_of(tab.file_path.isEmpty() ? "Untitled.docx"
                                                                      : tab.file_path) + "?",
            QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel);
        if (answer == QMessageBox::Cancel) return;
        if (answer == QMessageBox::Save) {
            tabs_->setCurrentIndex(index);
            if (!save_current(false)) return;
        }
    }
    DocumentTab moved = std::move(docs_[static_cast<std::size_t>(index)]);
    docs_.erase(docs_.begin() + index);
    tabs_->removeTab(index);
    delete moved.scroll;  // 删除视图；moved.session 在 moved 析构时释放
    update_status();
}

void WriterWindow::set_zoom(double zoom) {
    zoom_ = std::clamp(zoom, 0.5, 2.0);
    for (auto& doc : docs_) doc.view->set_zoom(zoom_);
    update_status();
}

bool WriterWindow::run_command(CommandId id) {
    auto* view = current_view();
    switch (id) {
        case CommandId::New: new_document(); return true;
        case CommandId::Open: {
            const QString path = QFileDialog::getOpenFileName(
                this, "Open Document", {}, "Word documents (*.docx)");
            return path.isEmpty() ? false : open_file(path);
        }
        case CommandId::Save: return save_current(false);
        case CommandId::SaveAs: return save_current(true);
        case CommandId::Exit: close(); return true;
        case CommandId::Undo: if (view) view->undo(); return view != nullptr;
        case CommandId::Redo: if (view) view->redo(); return view != nullptr;
        case CommandId::InsertParagraph: if (view) view->insert_paragraph_at_end(); return view != nullptr;
        case CommandId::DeleteParagraph: if (view) view->delete_current_paragraph(); return view != nullptr;
        case CommandId::SelectAll: if (view) view->select_all(); return view != nullptr;
        case CommandId::ZoomIn: set_zoom(zoom_ + 0.1); return true;
        case CommandId::ZoomOut: set_zoom(zoom_ - 0.1); return true;
        case CommandId::ZoomReset: set_zoom(1.0); return true;
        case CommandId::About:
            QMessageBox::information(this, "About Aster Office",
                "Aster Office 0.1.0-foundation\n\n"
                "Fully offline, open-source document suite.\n"
                "Default language: English (C locale).\n"
                "Unified font stack and Preserve Bag fidelity.");
            return true;
    }
    return false;
}

void WriterWindow::closeEvent(QCloseEvent* event) {
    for (std::size_t i = 0; i < docs_.size(); ++i) {
        if (!docs_[i].modified) continue;
        const auto answer = QMessageBox::question(
            this, "Unsaved changes",
            "Save changes before closing Aster Office?",
            QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel);
        if (answer == QMessageBox::Cancel) {
            event->ignore();
            return;
        }
        if (answer == QMessageBox::Save) {
            tabs_->setCurrentIndex(static_cast<int>(i));
            if (!save_current(false)) {
                event->ignore();
                return;
            }
        }
    }
    event->accept();
}
