# Aster Writer UI (First Usable Version)

**Default and base language: English (C locale).** All menus, toolbars, status text, dialogs,
keyboard hints and the built-in blank document are English; `QLocale::C` is set before the
`QApplication` is created, and the default font request uses `script="Latn"` with ICU root/C
line-breaking rules. No localized string catalog is required for the baseline.

## Design Intent

Familiar desktop structure, restrained palette, visible reliability. The interface deliberately
avoids gradients, glassmorphism and decorative animation; the visual interest comes from the
paper-on-desk contrast, precise alignment, and exposing Aster's offline/fidelity guarantees in
the status bar.

| Region | Content |
|---|---|
| Menu bar | `File` (New / Open / Save / Save As / Exit), `Edit` (Undo / Redo / Insert Paragraph / Delete Paragraph / Select All), `View` (Zoom In / Out / Reset), `Help` (About) |
| Toolbar | `Offline · C locale · Fidelity` badge, Open, Save, Undo, Redo, `+ Paragraph`, zoom indicator |
| Tab bar | Closable multi-document tabs with a `*` suffix for modified documents |
| Workbench | Cool-grey canvas (`#EEF1F4`) with a centred white A4 sheet, subtle shadow, 1 px border, dashed page-margin guides, corner crop marks and page numbers |
| Status bar | `Page 1 / N · W words · C chars · Paragraph X / Y` \| `Preserve Bag: Dropped=0 · 100% coverage · N paragraph(s) · M preserved · Offline guard on` |

Accent colour is a low-saturation blue (`#2F6FEB`) used only for the caret, selection tint and
active tab highlight. Colors are centralized in `WriterWindow::build_ui()` / `WriterView::paintEvent()`
so a dark theme can be added without touching layout or document logic.

## Editing and Fidelity Path

```
QKeyEvent / QInputMethodEvent (IME commit)
        → WriterView (caret, selection, hit-testing)
        → WriterSession (UTF-8 run-level edits, byte-snapshot undo/redo)
        → DocxEditor (minimal byte patch on the owning span)
        → Preserve Bag export (untouched OPC parts byte-identical)
```

- `WriterSession` holds `DocxEditor` and rejects any document whose package byte coverage is not
  100%. Undo/redo uses saved `.docx` byte snapshots, so every edit is 100% reversible.
- Run-level edits keep neighbouring runs and their styles intact; Enter splits a paragraph at the
  caret (with an atomic history transaction), and `+ Paragraph` appends before `w:sectPr`.
- Unmodelled body elements (tables, fields, SDTs, drawings) remain in the Preserve Bag and are
  counted in `M preserved` in the status bar; they are never silently dropped.

## Layout and Font Stack

`WriterView::relayout()` converts `WriterSession::paragraphs()` into `FormattedParagraph` and
calls `aster::layout::layout_paragraphs`, which uses ICU line-break opportunities and
FreeType/HarfBuzz glyph advances (`1/7200 in` units, 96 DPI display scale). Neither DirectWrite
nor CoreText is used, so layout geometry is independent of the host OS renderer.

## Command Bus

`WriterWindow::run_command(CommandId)` is the single entry point for menus, toolbar buttons and
shortcuts (`Ctrl+N/O/S/Shift+S/Z/Y/A/Enter`, `Ctrl+Plus/Minus/0`). `aster_gui_writer_test`
exercises this path headlessly under `QT_QPA_PLATFORM=offscreen`, including opening an external
`.docx`, typing, splitting paragraphs, undo/redo, saving, re-importing with `Dropped=0`, and
re-opening.

## Current Scope (M1)

Usable for opening, viewing, editing, saving and re-opening `.docx` text at the top-level
paragraph/run level. Table cell editing, floating frames, style panels, TOC/fields, printing and
PDF export remain future milestones; their underlying OOXML bytes are preserved intact.
