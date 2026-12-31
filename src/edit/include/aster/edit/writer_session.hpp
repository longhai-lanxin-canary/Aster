#pragma once

#include <aster/base/export.hpp>
#include <aster/base/result.hpp>
#include <aster/base/storage.hpp>
#include <aster/font/font_stack.hpp>
#include <aster/format/docx_editor.hpp>

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace aster::edit {

/// 光标位置：paragraph 为顶层建模段落索引，offset 为该段落 UTF-8 字节偏移
struct WriterCursor {
    std::size_t paragraph{0};
    std::size_t offset{0};
};

struct ParagraphView {
    std::string text;
    font::FontRequest font;
    base::NodeId node_id{0};
};

/// Writer 文档会话：把 UI 级编辑映射为 DocxEditor 的局部字节补丁，
/// 用文档字节快照实现 100% 可逆的撤销/重做，并始终维持 Preserve Bag 保真。
class ASTER_API WriterSession {
public:
    WriterSession();

    base::Result<void> load(base::ByteView docx_bytes);
    base::Result<base::ByteBuffer> save() const;

    const std::vector<ParagraphView>& paragraphs() const noexcept { return paragraphs_; }
    const format::ImportStats& stats() const noexcept;
    bool has_document() const noexcept { return editor_.has_value(); }
    bool dirty() const noexcept;
    WriterCursor clamp(WriterCursor at) const noexcept;
    bool can_undo() const noexcept { return !undo_stack_.empty(); }
    bool can_redo() const noexcept { return !redo_stack_.empty(); }
    std::string status_line() const;

    /// 在给定光标处插入 UTF-8 文本，返回插入后的光标
    base::Result<WriterCursor> insert_text(WriterCursor at, std::string_view text);
    /// 删除光标附近指定 UTF-8 字节数（按字符边界对齐）；backward=true 表示退格
    base::Result<WriterCursor> erase_text(WriterCursor at, std::size_t byte_count,
                                          bool backward = false);
    /// 在指定顶层段落之前插入新段落
    base::Result<WriterCursor> insert_paragraph_before(std::size_t paragraph_index,
                                                       std::string_view text);
    /// 在文末追加新段落（位于 w:sectPr 之前）
    base::Result<WriterCursor> append_paragraph(std::string_view text);
    /// 在光标处断行：拆分为两个段落（Enter 键语义）
    base::Result<WriterCursor> split_paragraph(WriterCursor at);
    /// 删除指定顶层段落（至少保留一个段落）
    base::Result<WriterCursor> erase_paragraph(std::size_t paragraph_index);

    base::Result<void> undo();
    base::Result<void> redo();

private:
    struct RunPiece {
        base::NodeId id{0};
        std::string text;
        std::size_t begin{0};
        std::size_t end{0};
    };

    void rebuild_paragraphs();
    std::vector<RunPiece> runs_of(std::size_t paragraph_index) const;
    void push_history();
    base::Result<void> restore(base::ByteView bytes);

    std::optional<format::DocxEditor> editor_;
    std::vector<ParagraphView> paragraphs_;
    base::ByteBuffer initial_bytes_;
    std::vector<base::ByteBuffer> undo_stack_;
    std::vector<base::ByteBuffer> redo_stack_;
    bool in_transaction_{false};
};

} // namespace aster::edit
