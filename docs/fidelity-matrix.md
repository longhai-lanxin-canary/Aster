# Fidelity Matrix

> Compatibility is measured by numbers, not impressions. This matrix publicly records how each format
> construct is handled in Aster and is updated continuously alongside corpus regression runs.

## Tri-State Definitions

| State | Meaning | Editable | Round-trip Behaviour |
|---|---|---|---|
| **Modelled** | Modelled into the UDM | ✅ | Structured parse → edit → structured write |
| **Preserved** | Unmodelled, original bytes kept | ❌ (read-only) | Byte-identical write-back via the Preserve Bag |
| **Dropped** | Confirmed safe to discard | — | Must be explicitly registered in this matrix; **silent drops are forbidden** |

Code-level enforcement: calling `set_property()` on a `NodeState::Preserved` node returns
`ErrorCode::PreservedOnly` (see `src/model` and `tests/unit/model_test.cpp`). `DocxEditor` generates
minimal byte patches using `(xml:para-index, xml:run-index)` composite anchors — supporting text
replacement, Run style property updates, Run insertion/deletion, and top-level paragraph
insertion/deletion via zero-length synthetic spans / empty patches, and table row/cell/paragraph
insertion/deletion plus cell merge attributes via `(xml:row-index, xml:cell-index)` and
`xml:para-index` anchors.
Unsupported style keys, paragraph-level operations on non-top-level paragraphs, and operations on
Preserved nodes return `UnsupportedFormat` / `PreservedOnly` and roll back the UDM
(see `tests/unit/docx_structural_test.cpp`, `tests/unit/docx_paragraph_test.cpp`,
`tests/unit/docx_table_structural_test.cpp`, `tests/unit/docx_cell_paragraph_test.cpp`,
`tests/unit/docx_edit_test.cpp`, `tests/unit/docx_table_test.cpp`).

## Four Layers of Compatibility Defence

1. **Real Word (COM automation)**: identical page count + per-page pixel diff < 0.05%
2. **LibreOffice as independent referee**: per-line bbox + pixel ratchet
3. **External corpus**: never self-certifying — independent third-party real documents only
4. **Fuzzy / Schema / unit tests**: XSD validation, OPC validity, unit tests

## Feature Matrix (UDM v1 Importer Implementation Status)

The "Status" column records the **actual behaviour of the current code path**, not measured ratios on
real corpora; measured figures will be filled in after the Phase 1 100-document / 500-document
round-trip experiments.

| Format | Feature | Status | Implementation & Notes | Verification |
|---|---|---|---|---|
| docx | Paragraphs / runs / `w:pStyle` / `w:jc` / basic `w:rPr` / `w:t` / `w:br` / `w:tab` | Modelled | `validate_paragraph` whitelist must pass completely before `model_paragraph` builds the tree; XML entity decoding | `tests/unit/docx_import_test.cpp` |
| docx | Tables `w:tbl` → `w:tr` → `w:tc` → `w:p`; `w:tblPr` / `w:tblGrid` / `w:trPr` / `w:tcPr` / `w:gridSpan` / `w:vMerge` | Modelled | `validate_table` recursively validates, then `model_table` builds the UDM tree; table properties written to PropertyBag; paragraphs inside cells are locally editable too | `tests/unit/docx_table_test.cpp`, `make_synthetic_sample.py` |
| docx | Section properties `w:sectPr`: `w:pgSz` / `w:pgMar` / `w:cols` / `w:type` / `w:docGrid` / `w:pgNumType` / `w:headerReference` / `w:footerReference` | Modelled | `validate_section` then `model_section` builds a `Section` node; references resolved via `.rels` to real part names and checked for existence | `tests/unit/docx_section_test.cpp`, `make_synthetic_sample.py` |
| docx | Nested tables / `w:tblPrEx` / `w:pgBorders` / fields / content controls / drawings / comments / revisions | Preserved | Any unknown descendant demotes the **entire top-level element**; original bytes enter the Preserve Bag, read-only | `tests/unit/docx_import_test.cpp`, `tests/unit/docx_table_test.cpp`, `tests/unit/docx_section_test.cpp`, `make_synthetic_sample.py` |
| docx | XML declaration, namespaces, inter-element whitespace and comments | Preserved | Kept verbatim as Prolog / Gap / Epilog spans, guaranteeing 100% byte coverage of `document.xml` | `tests/unit/docx_import_test.cpp` |
| docx | Header/footer part content `w:hdr` / `w:ftr` → `w:p` / `w:r` / basic styles | Modelled | Referenced parts produce a `HeaderFooter` subtree with spans at part-local offsets; locally editable, modifying only that part | `tests/unit/docx_multipart_test.cpp`, `make_synthetic_sample.py` |
| docx | Relationships / content types / custom XML / unreferenced or unmodellable parts | Preserved | Each registered as a `<part-name>#whole` opaque anchor and written back verbatim; together with all modelled parts' spans, covers 100% of decompressed package bytes | `tests/unit/docx_section_test.cpp`, `tests/unit/docx_multipart_test.cpp`, `tests/unit/format_test.cpp` |
| docx | Printer-private settings | — | **Currently not dropped**; kept verbatim with their containing part; future discards must be explicitly registered | — |
| xlsx | Formulas / cell styles | Modelled | Phase 3 | TBD |
| pptx | Masters / shapes | Modelled | Phase 4 | TBD |

> **Not yet validated**: only synthetic samples have been used to verify conservative demotion,
> multi-part span anchoring, whole-package coverage, and clean/dirty round-trips. `Dropped` is always
> 0, but modelled coverage and byte-equivalence rates on real corpora have not been measured; register
> independent third-party real documents per [tests/corpus/README.md](../tests/corpus/README.md)
> to generate a report. `docx-import`'s exit code enforces per-part span coverage, whole-package
> coverage, Preserve Bag integrity, and section-reference resolution.
