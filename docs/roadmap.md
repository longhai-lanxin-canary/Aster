# Roadmap: Exit-Criteria Driven

> No calendar deadlines, but **exit criteria must be measurable**. A phase is complete when all its
> exit criteria are satisfied — not when time runs out.
> Current status: **Phase 0 · Foundation (in progress)**; the repository has a cloneable, buildable,
> testable, offline-auditable engineering foundation.

---

## Phase 0 · Foundation

| Deliverable | Exit Criteria | Current Status |
|---|---|---|
| Build system (CMake + vcpkg/conan + CI) | Nightly builds pass on all three platforms; all dependencies vendored; CI passes under `unshare -n` | 🟡 CMake + CI in place, dependency vendoring pending |
| Qt 6.12 LTS integration + pluggable UI skeleton | Main window, menu bar, command bus, and multi-document tabs usable | 🟡 Qt window skeleton in place, command bus pending |
| Unified font stack (HarfBuzz + ICU + FreeType) | For the same document across all three platforms, glyph outlines and advances are **bit-identical** (automated assertion) | 🟡 Abstract interface in place, real backend pending |
| Offline verifier | Symbol scanner + network-namespace CI + runtime assertions all in place | ✅ In place; runtime socket interception to be hardened |
| IPC framework + document worker process | Crash-isolation test: deliberately crash a worker process and verify the main process survives | ⬜ Not started |
| Platform abstraction layer | One implementation each for file / path / clipboard / printing / IME across platforms | ⬜ Not started |

---

## Phase 1 · Format Core

| Deliverable | Exit Criteria |
|---|---|
| OPC container + relationship graph + incremental ZIP writing | 1,000 real docx/xlsx/pptx files unpacked and repacked with 100% OPC validity |
| UDM v1 (paragraphs / inline / styles / sections / tables) | UDM covers 80% of common Word constructs |
| **Preserve Bag mechanism** | Open — unchanged — save `.docx`: **> 95% byte-identical `document.xml`** |
| docx importer | 100% import success on a 500-document corpus, zero crashes |
| docx exporter | Output passes official XSD validation; Word opens with 0 errors and 0 "repair" prompts |
| Layout engine v1 (Measure / Break) | Line-box bbox difference vs. LibreOffice < 2% of lines |

> **Front-load the key risk**: the Preserve Bag byte-equivalence assumption is the lifeline of the
> entire architecture. Before writing the first line of business code, falsify or confirm it with
> 100 real documents — this is the first experiment that must be run.

---

## Phase 2 · Writer Core

| Deliverable | Exit Criteria |
|---|---|
| Paginator + table layout + floating frames | Page-count agreement with Word > 90% (excluding the known divergence set) |
| EditEngine (caret / selection / undo / IME) | CJK / Latin input passes on all three platforms; undo/redo 100% reversible |
| Style system + style panel + themes | Style round-trip causes no direct-formatting accumulation (normalisation assertion passes) |
| Field system (TOC / PAGE / SEQ / REF) | Field update results match Word |
| Print pipeline + PDF export | Exported PDF is pixel-identical to screen rendering |
| Revisions and comments | Revisions round-trip (Word ↔ Aster) without loss |

---

## Phase 3 · Calc Core

| Deliverable | Exit Criteria |
|---|---|
| Formula engine + 400 functions | 100% pass on Excel behaviour specification suite; 1M-cell full recalc < 3 s |
| Grid rendering (million-row virtualisation) | 100k-row scrolling ≥ 60 fps |
| Chart engine (15 types) | Charts render identically in Writer / Impress / PDF |
| Conditional formatting / data validation / frozen panes | Round-trip fidelity |
| xlsx import/export | Bidirectional fidelity with real Excel (counts + formula results + styles) |

---

## Phase 4 · Impress Core

| Deliverable | Exit Criteria |
|---|---|
| Slide model + masters / layouts | Correct master inheritance chain; pptx round-trip fidelity |
| Shape and text-box editing | Alignment / snapping / distribution; in-text-box layout |
| Presentation mode (Qt Quick) | 60 fps; correct animation timeline; video/audio playback |
| Presenter view + notes | Working across displays |
| PDF / image export | Consistent with screen rendering |

---

## Phase 5 · Ecosystem and Polish

| Deliverable | Exit Criteria |
|---|---|
| PDF module (read / annotate / forms / conversion) | 1,000 PDFs imported without crash; faithful export |
| Plugin API + scripting layer | Third-party "hello world" plugin tutorial completable in < 30 minutes |
| Local AI (optional) | Summarisation / rewriting / translation / table Q&A, fully offline, bounded footprint |
| Optional LAN collaboration (CRDT) | Two clients editing concurrently 1,000 times with zero divergence |
| Internationalisation (12 languages) | UI + spelling dictionaries + date/number formatting localised |
| Accessibility (WCAG 2.1 AA target) | Screen reader can complete all core flows |
| Performance targets | All performance baselines met and guarded by CI ratchet regression |
