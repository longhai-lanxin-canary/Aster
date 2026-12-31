#include "writer_view.hpp"

#include <QScrollArea>
#include <QColor>
#include <QFont>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPen>

#include <algorithm>
#include <cmath>
#include <string>
#include <string_view>
#include <utility>

namespace {

std::size_t char_left(std::string_view text, std::size_t offset) noexcept {
    if (offset == 0) return 0;
    offset = std::min(offset, text.size());
    while (offset > 0 && (static_cast<unsigned char>(text[offset]) & 0xC0u) == 0x80u) --offset;
    return offset > 0 ? offset - 1 : 0;
}

std::size_t char_right(std::string_view text, std::size_t offset) noexcept {
    offset = std::min(offset, text.size());
    while (offset < text.size() && (static_cast<unsigned char>(text[offset]) & 0xC0u) == 0x80u) {
        ++offset;
    }
    if (offset >= text.size()) return text.size();
    std::size_t next = offset + 1;
    while (next < text.size() && (static_cast<unsigned char>(text[next]) & 0xC0u) == 0x80u) {
        ++next;
    }
    return next;
}

bool before(const aster::edit::WriterCursor& a, const aster::edit::WriterCursor& b) noexcept {
    return a.paragraph < b.paragraph || (a.paragraph == b.paragraph && a.offset < b.offset);
}

} // namespace

WriterView::WriterView(aster::edit::WriterSession* session,
                       const aster::font::IFontStack* fonts,
                       QWidget* parent)
    : QWidget(parent), session_(session), fonts_(fonts) {
    setFocusPolicy(Qt::StrongFocus);
    setAttribute(Qt::WA_InputMethodEnabled, true);
    setMouseTracking(true);
}

QSizeF WriterView::content_size() const {
    const double scale = px_per_pt();
    const double page_w = layout_.pages.empty()
        ? aster::layout::to_points(aster::layout::PageSetup{}.page_width)
        : aster::layout::to_points(layout_.pages.front().bounds.width);
    const double page_h = layout_.pages.empty()
        ? aster::layout::to_points(aster::layout::PageSetup{}.page_height)
        : aster::layout::to_points(layout_.pages.front().bounds.height);
    const double pages_h = static_cast<double>(layout_.pages.size()) * page_h * scale +
                           static_cast<double>(layout_.pages.size() > 0 ? layout_.pages.size() - 1 : 0) * 24.0;
    return QSizeF(std::max(page_w * scale + 64.0, 640.0), pages_h + 48.0);
}

WriterView::PageGeometry WriterView::page_geometry(std::size_t page_index) const {
    const double scale = px_per_pt();
    const aster::layout::PageSetup setup;
    const double page_w = layout_.pages.empty()
        ? aster::layout::to_points(setup.page_width) * scale
        : aster::layout::to_points(layout_.pages[page_index].bounds.width) * scale;
    const double page_h = layout_.pages.empty()
        ? aster::layout::to_points(setup.page_height) * scale
        : aster::layout::to_points(layout_.pages[page_index].bounds.height) * scale;
    const double x = width() > page_w + 64.0 ? (static_cast<double>(width()) - page_w) / 2.0 : 32.0;
    const double y = 24.0 + static_cast<double>(page_index) * (page_h + 24.0);
    return PageGeometry{x, y, page_w, page_h};
}

QPointF WriterView::line_origin(const aster::layout::RenderedLine& line, std::size_t page_index) const {
    const auto pg = page_geometry(page_index);
    const double scale = px_per_pt();
    return QPointF{pg.x + line.x_pt * scale, pg.y + (line.y_pt + line.ascent_pt) * scale};
}

void WriterView::relayout() {
    std::vector<aster::layout::FormattedParagraph> paras;
    if (session_ != nullptr) {
        paras.reserve(session_->paragraphs().size());
        for (const auto& p : session_->paragraphs()) {
            aster::layout::FormattedParagraph fp;
            fp.text = p.text;
            fp.font = p.font;
            paras.push_back(std::move(fp));
        }
    }
    layout_ = aster::layout::layout_paragraphs(paras, {}, *fonts_);
    cursor_ = session_ != nullptr ? session_->clamp(cursor_) : aster::edit::WriterCursor{};
    anchor_ = session_ != nullptr ? session_->clamp(anchor_) : aster::edit::WriterCursor{};
    const auto size = content_size();
    resize(QSize(static_cast<int>(std::ceil(size.width())),
                 static_cast<int>(std::ceil(size.height()))));
    emit changed();
}

void WriterView::set_zoom(double zoom) {
    zoom_ = std::clamp(zoom, 0.5, 2.0);
    relayout();
}

void WriterView::set_cursor(aster::edit::WriterCursor cursor) {
    if (session_ == nullptr) return;
    cursor_ = session_->clamp(cursor);
    anchor_ = cursor_;
    ensure_cursor_visible();
    emit changed();
}

void WriterView::select_all() {
    if (session_ == nullptr || session_->paragraphs().empty()) return;
    anchor_ = {0, 0};
    const auto& last = session_->paragraphs().back();
    cursor_ = {session_->paragraphs().size() - 1, last.text.size()};
    emit changed();
}

QString WriterView::status_text() const {
    if (session_ == nullptr || !session_->has_document()) return "No document";
    const auto& paras = session_->paragraphs();
    std::size_t words = 0;
    std::size_t chars = 0;
    for (const auto& p : paras) {
        chars += p.text.size();
        bool in_word = false;
        for (char c : p.text) {
            const bool space = c == ' ' || c == '\t' || c == '\n';
            if (!space && !in_word) ++words;
            in_word = !space;
        }
    }
    return QString("Page 1 / %1   ·   %2 words   ·   %3 chars   ·   Paragraph %4 / %5")
        .arg(std::max<std::size_t>(1, layout_.pages.size()))
        .arg(words)
        .arg(chars)
        .arg(cursor_.paragraph + 1)
        .arg(std::max<std::size_t>(1, paras.size()));
}

QString WriterView::fidelity_text() const {
    if (session_ == nullptr || !session_->has_document()) return "Offline guard on";
    return QString::fromStdString(session_->status_line()) + " · Offline guard on";
}

void WriterView::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.fillRect(rect(), QColor("#EEF1F4"));
    const double scale = px_per_pt();
    const aster::layout::PageSetup setup;

    for (std::size_t pi = 0; pi < layout_.pages.size(); ++pi) {
        const auto& page = layout_.pages[pi];
        const auto pg = page_geometry(pi);
        const QRectF page_rect{pg.x, pg.y, pg.width, pg.height};
        painter.fillRect(page_rect.adjusted(3, 4, 3, 4), QColor("#DDE2E8"));
        painter.fillRect(page_rect, QColor("#FFFFFF"));
        painter.setPen(QPen(QColor("#D5DAE0"), 1.0));
        painter.drawRect(page_rect);

        painter.setPen(QPen(QColor("#DCE1E6"), 0.8, Qt::DashLine));
        painter.drawRect(QRectF{
            pg.x + aster::layout::to_points(setup.margin_left) * scale,
            pg.y + aster::layout::to_points(setup.margin_top) * scale,
            aster::layout::to_points(setup.page_width - setup.margin_left - setup.margin_right) * scale,
            aster::layout::to_points(setup.page_height - setup.margin_top - setup.margin_bottom) * scale});

        draw_selection(painter);

        for (const auto& line : page.lines) {
            const auto origin = line_origin(line, pi);
            const auto& para = session_->paragraphs()[line.paragraph_index];
            QFont font{QString::fromStdString(para.font.family)};
            font.setPointSizeF(static_cast<float>(para.font.size_pt));
            font.setBold(para.font.bold);
            font.setItalic(para.font.italic);
            painter.setFont(font);
            painter.setPen(QColor("#1C2430"));
            painter.drawText(origin, QString::fromStdString(line.text));
        }
        painter.setPen(QColor("#9AA4B0"));
        QFont num_font{"Sans Serif", 8};
        painter.setFont(num_font);
        painter.drawText(QRectF{pg.x, pg.y + pg.height - 26, pg.width, 18}, Qt::AlignCenter,
                         QString::number(pi + 1));
    }
    draw_cursor(painter);
}

void WriterView::draw_cursor(QPainter& painter) {
    if (session_ == nullptr) return;
    const double scale = px_per_pt();
    for (std::size_t pi = 0; pi < layout_.pages.size(); ++pi) {
        for (const auto& line : layout_.pages[pi].lines) {
            if (line.paragraph_index != cursor_.paragraph ||
                cursor_.offset < line.char_begin ||
                cursor_.offset > line.char_begin + line.char_count) {
                continue;
            }
            const auto& para = session_->paragraphs()[cursor_.paragraph];
            const std::string prefix = line.text.substr(0, cursor_.offset - line.char_begin);
            const double advance = fonts_->shape(para.font, prefix).width_pt;
            const auto origin = line_origin(line, pi);
            const double x = origin.x() + advance * scale;
            const double y0 = origin.y() - line.ascent_pt * scale;
            const double y1 = origin.y() - line.descent_pt * scale;
            painter.setPen(QPen(QColor("#2F6FEB"), 1.5));
            painter.drawLine(QPointF{x, y0}, QPointF{x, y1});
            return;
        }
    }
}

void WriterView::draw_selection(QPainter& painter) {
    if (!has_selection() || session_ == nullptr) return;
    const auto begin = before(anchor_, cursor_) ? anchor_ : cursor_;
    const auto end = before(anchor_, cursor_) ? cursor_ : anchor_;
    const double scale = px_per_pt();
    for (std::size_t pi = 0; pi < layout_.pages.size(); ++pi) {
        for (const auto& line : layout_.pages[pi].lines) {
            if (line.paragraph_index < begin.paragraph ||
                line.paragraph_index > end.paragraph) {
                continue;
            }
            const std::size_t line_begin = line.char_begin;
            const std::size_t line_end = line.char_begin + line.char_count;
            const std::size_t sel_begin = std::max(line_begin,
                line.paragraph_index == begin.paragraph ? begin.offset : 0u);
            const std::size_t sel_end = std::min(line_end,
                line.paragraph_index == end.paragraph ? end.offset : line_end);
            if (sel_begin >= sel_end) continue;
            const auto& para = session_->paragraphs()[line.paragraph_index];
            const double x0 = fonts_->shape(para.font, line.text.substr(0, sel_begin - line_begin)).width_pt * scale;
            const double x1 = fonts_->shape(para.font, line.text.substr(0, sel_end - line_begin)).width_pt * scale;
            const auto origin = line_origin(line, pi);
            painter.fillRect(QRectF{origin.x() + x0, origin.y() - line.ascent_pt * scale,
                                    x1 - x0, line.line_height_pt * scale},
                             QColor("#DCE9FF"));
        }
    }
}

void WriterView::remove_selection() {
    if (!has_selection() || session_ == nullptr) return;
    const auto begin = before(anchor_, cursor_) ? anchor_ : cursor_;
    const auto end = before(anchor_, cursor_) ? cursor_ : anchor_;
    for (std::size_t p = end.paragraph + 1; p-- > begin.paragraph;) {
        const std::size_t b = p == begin.paragraph ? begin.offset : 0;
        const std::size_t e = p == end.paragraph
            ? end.offset
            : session_->paragraphs()[p].text.size();
        if (e > b) (void)session_->erase_text({p, b}, e - b, false);
        if (p == 0) break;
    }
    cursor_ = anchor_ = session_->clamp(begin);
}

void WriterView::commit_text(QStringView text) {
    if (session_ == nullptr || !session_->has_document() || text.isEmpty()) return;
    remove_selection();
    const auto res = session_->insert_text(cursor_, text.toString().toStdString());
    if (res) {
        cursor_ = anchor_ = res.value();
        relayout();
        ensure_cursor_visible();
    }
}

void WriterView::undo() {
    if (session_ == nullptr || !session_->can_undo()) return;
    if (session_->undo()) {
        cursor_ = anchor_ = session_->clamp(cursor_);
        relayout();
    }
}

void WriterView::redo() {
    if (session_ == nullptr || !session_->can_redo()) return;
    if (session_->redo()) {
        cursor_ = anchor_ = session_->clamp(cursor_);
        relayout();
    }
}

void WriterView::insert_paragraph_at_end() {
    if (session_ == nullptr || !session_->has_document()) return;
    const auto res = session_->append_paragraph("");
    if (res) {
        cursor_ = anchor_ = res.value();
        relayout();
        ensure_cursor_visible();
    }
}

void WriterView::delete_current_paragraph() {
    if (session_ == nullptr || !session_->has_document()) return;
    const auto res = session_->erase_paragraph(cursor_.paragraph);
    if (res) {
        cursor_ = anchor_ = res.value();
        relayout();
    }
}

void WriterView::move_cursor(int direction, bool extend, bool by_word) {
    if (session_ == nullptr || session_->paragraphs().empty()) return;
    const auto& paras = session_->paragraphs();
    aster::edit::WriterCursor next = cursor_;
    if (direction == Qt::Key_Left || direction == Qt::Key_Right) {
        const bool left = direction == Qt::Key_Left;
        const auto& text = paras[cursor_.paragraph].text;
        std::size_t off = cursor_.offset;
        if (by_word) {
            while (left && off > 0 && text[off - 1] == ' ') off = char_left(text, off);
            while (!left && off < text.size() && text[off] == ' ') off = char_right(text, off);
        }
        if (left) {
            if (off > 0) off = char_left(text, off);
            else if (cursor_.paragraph > 0) {
                next.paragraph = cursor_.paragraph - 1;
                off = paras[next.paragraph].text.size();
            }
        } else {
            if (off < text.size()) off = char_right(text, off);
            else if (cursor_.paragraph + 1 < paras.size()) {
                next.paragraph = cursor_.paragraph + 1;
                off = 0;
            }
        }
        next.offset = off;
    } else if (direction == Qt::Key_Up || direction == Qt::Key_Down) {
        const bool up = direction == Qt::Key_Up;
        const std::size_t target = up
            ? (cursor_.paragraph > 0 ? cursor_.paragraph - 1 : 0)
            : (cursor_.paragraph + 1 < paras.size() ? cursor_.paragraph + 1 : paras.size() - 1);
        next.paragraph = target;
        next.offset = std::min(cursor_.offset, paras[target].text.size());
    } else if (direction == Qt::Key_Home) {
        next.offset = 0;
    } else if (direction == Qt::Key_End) {
        next.offset = paras[cursor_.paragraph].text.size();
    }
    cursor_ = session_->clamp(next);
    if (!extend) anchor_ = cursor_;
    ensure_cursor_visible();
    emit changed();
}

void WriterView::ensure_cursor_visible() {
    auto* area = qobject_cast<QScrollArea*>(parentWidget());
    if (area == nullptr) return;
    const double scale = px_per_pt();
    double x = 0.0;
    double y = 24.0;
    for (std::size_t pi = 0; pi < layout_.pages.size(); ++pi) {
        for (const auto& line : layout_.pages[pi].lines) {
            if (line.paragraph_index == cursor_.paragraph &&
                cursor_.offset >= line.char_begin &&
                cursor_.offset <= line.char_begin + line.char_count) {
                const auto& para = session_->paragraphs()[cursor_.paragraph];
                const double adv = fonts_->shape(
                    para.font, line.text.substr(0, cursor_.offset - line.char_begin)).width_pt;
                const auto origin = line_origin(line, pi);
                x = origin.x() + adv * scale;
                y = origin.y();
                area->ensureVisible(static_cast<int>(x), static_cast<int>(y), 48, 48);
                return;
            }
        }
    }
    (void)y;
}

void WriterView::keyPressEvent(QKeyEvent* event) {
    if (session_ == nullptr || !session_->has_document()) {
        QWidget::keyPressEvent(event);
        return;
    }
    const auto modifiers = event->modifiers();
    if (modifiers & Qt::ControlModifier) {
        switch (event->key()) {
            case Qt::Key_Z:
                if (modifiers & Qt::ShiftModifier) redo(); else undo();
                event->accept();
                return;
            case Qt::Key_Y: redo(); event->accept(); return;
            case Qt::Key_A: select_all(); event->accept(); return;
            case Qt::Key_Return:
                (void)session_->split_paragraph(cursor_);
                cursor_ = session_->clamp(cursor_);
                relayout();
                ensure_cursor_visible();
                event->accept();
                return;
            default: break;
        }
    }
    switch (event->key()) {
        case Qt::Key_Backspace:
            if (has_selection()) {
                remove_selection();
                relayout();
            } else {
                const auto& text = session_->paragraphs()[cursor_.paragraph].text;
                const std::size_t begin = char_left(text, cursor_.offset);
                const auto res = session_->erase_text({cursor_.paragraph, begin},
                                                      cursor_.offset - begin, false);
                if (res) cursor_ = anchor_ = res.value();
                relayout();
            }
            ensure_cursor_visible();
            event->accept();
            return;
        case Qt::Key_Delete:
            if (has_selection()) {
                remove_selection();
                relayout();
            } else {
                const auto& text = session_->paragraphs()[cursor_.paragraph].text;
                const std::size_t end = char_right(text, cursor_.offset);
                const auto res = session_->erase_text(cursor_, end - cursor_.offset, false);
                if (res) cursor_ = anchor_ = res.value();
                relayout();
            }
            event->accept();
            return;
        case Qt::Key_Return:
        case Qt::Key_Enter: {
            const auto res = session_->split_paragraph(cursor_);
            if (res) {
                cursor_ = anchor_ = res.value();
                relayout();
                ensure_cursor_visible();
            }
            event->accept();
            return;
        }
        case Qt::Key_Left:
        case Qt::Key_Right:
        case Qt::Key_Up:
        case Qt::Key_Down:
        case Qt::Key_Home:
        case Qt::Key_End:
            move_cursor(event->key(), modifiers & Qt::ShiftModifier,
                        modifiers & Qt::ControlModifier);
            event->accept();
            return;
        default: break;
    }
    if (!event->text().isEmpty() && !(modifiers & Qt::ControlModifier) &&
        !(modifiers & Qt::AltModifier)) {
        commit_text(event->text());
        event->accept();
        return;
    }
    QWidget::keyPressEvent(event);
}

void WriterView::inputMethodEvent(QInputMethodEvent* event) {
    if (!event->commitString().isEmpty()) commit_text(event->commitString());
    event->accept();
}

void WriterView::mousePressEvent(QMouseEvent* event) {
    const QPointF pos = event->position();
    const double scale = px_per_pt();
    setFocus();
    for (std::size_t pi = 0; pi < layout_.pages.size(); ++pi) {
        for (const auto& line : layout_.pages[pi].lines) {
            const auto origin = line_origin(line, pi);
            const double top = origin.y() - line.ascent_pt * scale;
            const double bottom = origin.y() - line.descent_pt * scale;
            if (pos.y() < top || pos.y() > bottom) continue;
            const auto& para = session_->paragraphs()[line.paragraph_index];
            std::size_t best = line.char_begin;
            double best_dist = std::abs(pos.x() - origin.x());
            for (std::size_t off = line.char_begin + 1;
                 off <= line.char_begin + line.char_count;) {
                const double adv = fonts_->shape(
                    para.font, line.text.substr(0, off - line.char_begin)).width_pt;
                const double x = origin.x() + adv * scale;
                const double dist = std::abs(pos.x() - x);
                if (dist < best_dist) {
                    best_dist = dist;
                    best = off;
                }
                const std::size_t next = char_right(line.text, off - line.char_begin) + line.char_begin;
                off = next > off ? next : off + 1;
            }
            cursor_ = anchor_ = session_->clamp({line.paragraph_index, best});
            emit changed();
            event->accept();
            return;
        }
    }
    QWidget::mousePressEvent(event);
}

void WriterView::mouseMoveEvent(QMouseEvent* event) {
    if (event->buttons() & Qt::LeftButton) {
        const QPointF pos = event->position();
        const double scale = px_per_pt();
        for (std::size_t pi = 0; pi < layout_.pages.size(); ++pi) {
            for (const auto& line : layout_.pages[pi].lines) {
                const auto origin = line_origin(line, pi);
                if (pos.y() >= origin.y() - line.ascent_pt * scale &&
                    pos.y() <= origin.y() - line.descent_pt * scale) {
                    cursor_ = session_->clamp({line.paragraph_index, line.char_begin});
                    emit changed();
                    return;
                }
            }
        }
    }
    QWidget::mouseMoveEvent(event);
}
