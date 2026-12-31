#include <aster/edit/writer_session.hpp>

#include <aster/model/node.hpp>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <utility>

namespace aster::edit {
namespace {

const char* property_text(const model::DocumentNode* node, std::string_view key) {
    const auto* prop = node->properties().get(key);
    if (prop == nullptr) return nullptr;
    if (const auto* text = std::get_if<std::string>(prop); text != nullptr) return text->c_str();
    return nullptr;
}

bool truthy(const char* value) noexcept {
    return value != nullptr && std::string_view{value} != "false" &&
           std::string_view{value} != "0" && std::string_view{value} != "off";
}

std::size_t floor_char_boundary(std::string_view text, std::size_t offset) noexcept {
    offset = std::min(offset, text.size());
    while (offset > 0 && (static_cast<unsigned char>(text[offset]) & 0xC0u) == 0x80u) --offset;
    return offset;
}

std::size_t ceil_char_boundary(std::string_view text, std::size_t offset) noexcept {
    offset = std::min(offset, text.size());
    while (offset < text.size() && (static_cast<unsigned char>(text[offset]) & 0xC0u) == 0x80u) {
        ++offset;
    }
    return offset;
}

} // namespace

WriterSession::WriterSession() = default;

base::Result<void> WriterSession::load(base::ByteView docx_bytes) {
    auto imported = format::import_docx(docx_bytes);
    if (!imported) return imported.error();
    if (!imported.value().stats.package_coverage_complete()) {
        return base::Error::make(base::ErrorCode::CorruptData,
                                 "package coverage incomplete; refusing to edit");
    }
    editor_.emplace(std::move(imported.value()));
    initial_bytes_.assign(docx_bytes.begin(), docx_bytes.end());
    rebuild_paragraphs();
    return {};
}

base::Result<base::ByteBuffer> WriterSession::save() const {
    if (!editor_) {
        return base::Error::make(base::ErrorCode::InvalidArgument, "no document loaded");
    }
    return editor_->save();
}

const format::ImportStats& WriterSession::stats() const noexcept {
    return editor_->result().stats;
}

bool WriterSession::dirty() const noexcept {
    if (!editor_) return false;
    const auto current = save();
    return !current || current.value() != initial_bytes_;
}

std::string WriterSession::status_line() const {
    if (!editor_) return "No document";
    const auto& s = stats();
    return "Preserve Bag: Dropped=" + std::to_string(s.dropped) +
           " · " + (s.package_coverage_complete() ? "100%" : "incomplete") +
           " coverage · " + std::to_string(paragraphs_.size()) + " paragraph(s)" +
           " · " + std::to_string(s.preserved_elements) + " preserved";
}

void WriterSession::rebuild_paragraphs() {
    paragraphs_.clear();
    if (!editor_) return;
    const auto& doc = editor_->document();
    const auto* root = doc.node(doc.root());
    if (root == nullptr) return;
    for (const auto child : root->children()) {
        const auto* node = doc.node(child);
        if (node == nullptr || node->kind() != model::NodeKind::Paragraph ||
            node->state() != model::NodeState::Modelled) {
            continue;
        }
        ParagraphView view;
        view.node_id = child;
        for (const auto rid : node->children()) {
            const auto* run = doc.node(rid);
            if (run == nullptr || run->kind() != model::NodeKind::Run) continue;
            if (const char* t = property_text(run, "text"); t != nullptr) view.text += t;
        }
        view.font = font::FontRequest{};
        for (const auto rid : node->children()) {
            const auto* run = doc.node(rid);
            if (run == nullptr || run->kind() != model::NodeKind::Run) continue;
            if (const char* sz = property_text(run, "fo:font-size"); sz != nullptr) {
                const double half_pts = std::strtod(sz, nullptr);
                if (half_pts > 0.0) view.font.size_pt = half_pts / 2.0;
            }
            if (const char* fam = property_text(run, "fo:font-family"); fam != nullptr &&
                fam[0] != '\0') {
                view.font.family = fam;
            }
            view.font.bold = view.font.bold || truthy(property_text(run, "fo:b"));
            view.font.italic = view.font.italic || truthy(property_text(run, "fo:i"));
            break;
        }
        paragraphs_.push_back(std::move(view));
    }
}

std::vector<WriterSession::RunPiece> WriterSession::runs_of(
    std::size_t paragraph_index) const {
    std::vector<RunPiece> out;
    if (!editor_ || paragraph_index >= paragraphs_.size()) return out;
    const auto& doc = editor_->document();
    const auto* para = doc.node(paragraphs_[paragraph_index].node_id);
    if (para == nullptr) return out;
    std::size_t cursor = 0;
    for (const auto rid : para->children()) {
        const auto* run = doc.node(rid);
        if (run == nullptr || run->kind() != model::NodeKind::Run) continue;
        RunPiece piece;
        piece.id = rid;
        if (const char* t = property_text(run, "text"); t != nullptr) piece.text = t;
        piece.begin = cursor;
        piece.end = cursor + piece.text.size();
        cursor = piece.end;
        out.push_back(std::move(piece));
    }
    return out;
}

WriterCursor WriterSession::clamp(WriterCursor at) const noexcept {
    if (paragraphs_.empty()) return {};
    at.paragraph = std::min(at.paragraph, paragraphs_.size() - 1);
    at.offset = floor_char_boundary(paragraphs_[at.paragraph].text, at.offset);
    return at;
}

void WriterSession::push_history() {
    if (!editor_) return;
    if (in_transaction_ && !undo_stack_.empty()) return;
    const auto snapshot = save();
    if (snapshot) undo_stack_.push_back(std::move(snapshot.value()));
    redo_stack_.clear();
}

base::Result<void> WriterSession::restore(base::ByteView bytes) {
    auto imported = format::import_docx(bytes);
    if (!imported) return imported.error();
    editor_.emplace(std::move(imported.value()));
    rebuild_paragraphs();
    return {};
}

base::Result<WriterCursor> WriterSession::insert_text(WriterCursor at, std::string_view text) {
    if (!editor_) return base::Error::make(base::ErrorCode::InvalidArgument, "no document");
    at = clamp(at);
    const auto& full = paragraphs_[at.paragraph].text;
    const std::size_t offset = ceil_char_boundary(full, at.offset);
    if (text.empty()) return WriterCursor{at.paragraph, offset};

    auto runs = runs_of(at.paragraph);
    std::size_t target = runs.size();
    for (std::size_t i = 0; i < runs.size(); ++i) {
        if (offset <= runs[i].end) {
            target = i;
            break;
        }
    }
    push_history();
    if (target < runs.size()) {
        const auto local = offset - runs[target].begin;
        std::string updated = runs[target].text;
        updated.insert(local, text);
        const auto res = editor_->set_run_text(runs[target].id, updated);
        if (!res) {
            (void)undo();
            return res.error();
        }
    } else {
        const auto res = editor_->append_run(paragraphs_[at.paragraph].node_id, text);
        if (!res) {
            (void)undo();
            return res.error();
        }
    }
    rebuild_paragraphs();
    return WriterCursor{at.paragraph, offset + text.size()};
}

base::Result<WriterCursor> WriterSession::erase_text(WriterCursor at, std::size_t byte_count,
                                                     bool backward) {
    if (!editor_) return base::Error::make(base::ErrorCode::InvalidArgument, "no document");
    at = clamp(at);
    const auto& full = paragraphs_[at.paragraph].text;
    const std::size_t begin = backward
        ? floor_char_boundary(full, at.offset >= byte_count ? at.offset - byte_count : 0)
        : ceil_char_boundary(full, at.offset);
    const std::size_t end = backward ? at.offset : ceil_char_boundary(full, at.offset + byte_count);
    if (begin >= end || begin >= full.size()) return WriterCursor{at.paragraph, begin};

    auto runs = runs_of(at.paragraph);
    push_history();
    for (const auto& run : runs) {
        if (run.end <= begin || run.begin >= end) continue;
        const std::size_t local_begin = begin > run.begin ? begin - run.begin : 0;
        const std::size_t local_end = std::min(run.text.size(), end - run.begin);
        std::string updated = run.text;
        updated.erase(local_begin, local_end - local_begin);
        const auto res = editor_->set_run_text(run.id, updated);
        if (!res) {
            (void)undo();
            return res.error();
        }
    }
    rebuild_paragraphs();
    return WriterCursor{at.paragraph, begin};
}

base::Result<WriterCursor> WriterSession::insert_paragraph_before(
    std::size_t paragraph_index, std::string_view text) {
    if (!editor_) return base::Error::make(base::ErrorCode::InvalidArgument, "no document");
    if (paragraph_index > paragraphs_.size()) {
        return base::Error::make(base::ErrorCode::NotFound, "paragraph index out of range");
    }
    push_history();
    const auto inserted = editor_->insert_paragraph(paragraph_index, text);
    if (!inserted) {
        (void)undo();
        return inserted.error();
    }
    rebuild_paragraphs();
    return WriterCursor{paragraph_index, text.size()};
}

base::Result<WriterCursor> WriterSession::erase_paragraph(std::size_t paragraph_index) {
    if (!editor_) return base::Error::make(base::ErrorCode::InvalidArgument, "no document");
    if (paragraph_index >= paragraphs_.size()) {
        return base::Error::make(base::ErrorCode::NotFound, "paragraph index out of range");
    }
    if (paragraphs_.size() == 1) {
        // 保留至少一个段落：清空文本而非删除节点
        return erase_text({0, 0}, paragraphs_[0].text.size(), false);
    }
    push_history();
    const auto res = editor_->erase_paragraph(paragraphs_[paragraph_index].node_id);
    if (!res) {
        (void)undo();
        return res.error();
    }
    rebuild_paragraphs();
    return WriterCursor{std::min(paragraph_index, paragraphs_.size() - 1), 0};
}

base::Result<WriterCursor> WriterSession::append_paragraph(std::string_view text) {
    if (!editor_) return base::Error::make(base::ErrorCode::InvalidArgument, "no document");
    push_history();
    const auto res = editor_->append_paragraph(text);
    if (!res) {
        (void)undo();
        return res.error();
    }
    rebuild_paragraphs();
    return WriterCursor{paragraphs_.size() - 1, text.size()};
}

base::Result<WriterCursor> WriterSession::split_paragraph(WriterCursor at) {
    if (!editor_) return base::Error::make(base::ErrorCode::InvalidArgument, "no document");
    at = clamp(at);
    const std::string tail = paragraphs_[at.paragraph].text.substr(at.offset);
    in_transaction_ = true;
    const auto erased = erase_text(at, tail.size(), false);
    if (!erased) {
        in_transaction_ = false;
        (void)undo();
        return erased.error();
    }
    std::optional<base::Result<WriterCursor>> inserted;
    if (at.paragraph + 1 < paragraphs_.size()) {
        inserted = insert_paragraph_before(at.paragraph + 1, tail);
    } else {
        inserted = append_paragraph(tail);
    }
    in_transaction_ = false;
    if (!inserted->has_value()) {
        (void)undo();
        return inserted->error();
    }
    return WriterCursor{inserted->value().paragraph, 0};
}

base::Result<void> WriterSession::undo() {
    if (undo_stack_.empty() || !editor_) {
        return base::Error::make(base::ErrorCode::InvalidArgument, "nothing to undo");
    }
    const auto current = save();
    if (current) redo_stack_.push_back(std::move(current.value()));
    const auto previous = std::move(undo_stack_.back());
    undo_stack_.pop_back();
    return restore(base::ByteView{previous.data(), previous.size()});
}

base::Result<void> WriterSession::redo() {
    if (redo_stack_.empty() || !editor_) {
        return base::Error::make(base::ErrorCode::InvalidArgument, "nothing to redo");
    }
    const auto current = save();
    if (current) undo_stack_.push_back(std::move(current.value()));
    const auto next = std::move(redo_stack_.back());
    redo_stack_.pop_back();
    return restore(base::ByteView{next.data(), next.size()});
}

} // namespace aster::edit
