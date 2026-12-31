#pragma once

#include <aster/edit/writer_session.hpp>
#include <aster/font/font_stack.hpp>
#include <aster/layout/writer_layout.hpp>

#include <QWidget>

class QPaintEvent;
class QKeyEvent;
class QMouseEvent;
class QInputMethodEvent;

/// 纸张式文档视图：按统一排版结果绘制页面、行盒、选区与光标，
/// 所有编辑都经过 WriterSession 的局部字节补丁链路。
class WriterView : public QWidget {
    Q_OBJECT
public:
    WriterView(aster::edit::WriterSession* session, const aster::font::IFontStack* fonts,
               QWidget* parent = nullptr);

    void relayout();
    void set_zoom(double zoom);
    double zoom() const noexcept { return zoom_; }
    aster::edit::WriterCursor cursor() const noexcept { return cursor_; }
    void set_cursor(aster::edit::WriterCursor cursor);
    void select_all();
    bool has_selection() const noexcept {
        return anchor_.paragraph != cursor_.paragraph || anchor_.offset != cursor_.offset;
    }
    QString status_text() const;
    QString fidelity_text() const;

    void undo();
    void redo();
    void insert_paragraph_at_end();
    void delete_current_paragraph();

signals:
    void changed();

protected:
    void paintEvent(QPaintEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void inputMethodEvent(QInputMethodEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;

private:
    struct PageGeometry {
        double x{0.0};
        double y{0.0};
        double width{0.0};
        double height{0.0};
    };

    double px_per_pt() const noexcept { return zoom_ * (96.0 / 72.0); }
    QSizeF content_size() const;
    PageGeometry page_geometry(std::size_t page_index) const;
    QPointF line_origin(const aster::layout::RenderedLine& line, std::size_t page_index) const;
    void draw_cursor(QPainter& painter);
    void draw_selection(QPainter& painter);
    void commit_text(QStringView text);
    void remove_selection();
    void move_cursor(int direction, bool extend, bool by_word = false);
    void ensure_cursor_visible();

    aster::edit::WriterSession* session_;
    const aster::font::IFontStack* fonts_;
    aster::layout::WriterLayoutResult layout_;
    aster::edit::WriterCursor cursor_{0, 0};
    aster::edit::WriterCursor anchor_{0, 0};
    double zoom_{1.0};
};
