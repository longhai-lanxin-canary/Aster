# compatcheck · Round-Trip Fidelity Verification Framework

Supports [ADR-005 Preserve Bag](../../docs/adr/ADR-005-preserve-bag.md) and the
[Phase 1 exit criteria](../../docs/roadmap.md#phase-1--format-core):

> **Open — unchanged — save `.docx`: > 95% byte-identical `document.xml`**

This is the falsification tool for the project's biggest technical assumption. **Before writing the
first line of business code, run a baseline on 100 real documents.**

## Metrics

| Metric | Definition | Threshold |
|---|---|---|
| `document.xml` byte-equivalence rate | Documents that are byte-for-byte identical / documents containing `word/document.xml` | **> 95%** |
| Part byte equivalence | Every OPC part is byte-identical after unpack → unchanged → repack | Expected 100% |
| Part metadata equivalence | ZIP entry `compress_type` / `date_time` / `flag_bits` / `external_attr` / `extra` / `comment` match | Diagnostic |
| Whole-package byte equivalence | Original file and repacked file are byte-identical | Diagnostic (may differ across compressors) |

Any divergence reports the **first differing offset + surrounding context + attribution class**
(`xml_declaration_only` / `whitespace_only` / `minor_ordering_or_escaping` /
`content_or_structure_changed` / `binary_or_encoding_changed`). Nothing is silently dropped.

## Usage

### 1. Framework self-test (synthetic sample, not a real corpus)

```bash
python3 tools/compatcheck/opc_roundtrip.py --self-test
python3 tools/compatcheck/make_synthetic_sample.py /tmp/aster-e2e.docx
./build/tools/asterc/asterc docx-import /tmp/aster-e2e.docx
./build/tools/asterc/asterc docx-roundtrip /tmp/aster-e2e.docx /tmp/aster-e2e.rt.docx
./build/tools/asterc/asterc docx-set-text /tmp/aster-e2e.docx 2 "Table cell edit" /tmp/aster-e2e.table.docx
./build/tools/asterc/asterc docx-set-text /tmp/aster-e2e.docx 4 "Header edit" /tmp/aster-e2e.header.docx
./build/tools/asterc/asterc docx-insert-run /tmp/aster-e2e.docx 0 1 "Inserted run" /tmp/aster-e2e.ins.docx
./build/tools/asterc/asterc docx-set-run-style /tmp/aster-e2e.ins.docx 0 1 fo:i true /tmp/aster-e2e.style.docx
./build/tools/asterc/asterc docx-erase-run /tmp/aster-e2e.style.docx 0 0 /tmp/aster-e2e.final.docx
./build/tools/asterc/asterc docx-insert-paragraph /tmp/aster-e2e.docx 1 "Inserted paragraph" /tmp/aster-e2e.para.docx
./build/tools/asterc/asterc docx-erase-paragraph /tmp/aster-e2e.docx 1 /tmp/aster-e2e.paraerase.docx
./build/tools/asterc/asterc docx-table-edit /tmp/aster-e2e.docx 0 insert-row 1 2 /tmp/aster-e2e.tbl.docx
./build/tools/asterc/asterc docx-table-edit /tmp/aster-e2e.docx 0 set-cell-span 0 0 2 /tmp/aster-e2e.tblspan.docx
./build/tools/asterc/asterc docx-table-edit /tmp/aster-e2e.docx 0 insert-cell-paragraph 0 0 1 "Paragraph in cell" /tmp/aster-e2e.cp.docx
```

Only verifies that the tooling itself is correct — **not compatibility evidence**.

### 2. Single-file diagnosis

```bash
python3 tools/compatcheck/opc_roundtrip.py --input sample.docx --output sample.roundtrip.docx
```

### 3. Batch validation on 100 real documents

```bash
# Register real documents in tests/corpus/manifest.csv per tests/corpus/README.md
python3 tools/compatcheck/opc_roundtrip.py \
  --manifest tests/corpus/manifest.csv \
  --corpus-root tests/corpus \
  --report build/compat-report.json \
  --markdown build/compat-report.md
```

The SHA-256 of every document in `manifest.csv` is strictly verified to prevent accidental corruption
or path mismatches.

## Current Status and Boundaries

- ✅ Done: OPC unpack/repack preserving ZIP metadata, per-part byte comparison, divergence attribution, batch manifest verification, JSON/Markdown reports
- ✅ C++ integration: vendored miniz 2.2.0 provides real OPC container I/O; `asterc opc-roundtrip <file.docx>` performs equivalent checks; the Python framework provides batch statistics, divergence location, and attribution reports, and the two cross-validate each other
- ✅ C++ UDM v1 docx importer + incremental re-serializer (`src/format/docx_importer.cpp` / `docx_editor.cpp` / `docx_exporter.cpp`): XML span scanning → conservative modelling / Preserve Bag anchoring → byte-exact reconstruction of `document.xml`. Use `asterc docx-import <file.docx>` for tri-state statistics and byte coverage, `asterc docx-roundtrip <file.docx>` for the import–export loop, and `asterc docx-set-text <file.docx> <para-index> <text> <out.docx>` for local editing. Synthetic samples come from `make_synthetic_sample.py` (not real corpora)
- ✅ Dirty-path incremental re-serialisation: only the target span is marked dirty; using `(xml:para-index, xml:run-index)` composite anchors, minimal byte patches are generated (text replacement / `w:rPr` property updates / `<w:r>` insertion and deletion), while all other spans and OPC parts are written back verbatim; unsupported operations and Preserved-node edits are explicitly rejected and rolled back — never silently emitting a corrupted document
- ✅ Table tree modelling and in-cell paragraph editing: whitelisted `w:tbl` builds `Table → TableRow → TableCell → Paragraph`; `docx-set-text` paragraph indices include cell paragraphs in document order; tables with unknown descendants such as `w:tblPrEx` or nested tables still demote entirely to `Preserved`
- ✅ Section properties and whole-package coverage: `w:sectPr` builds a `Section` node and resolves header/footer references via `.rels`; `docx-import` reports `Spans` / `Other parts` / `Package` coverage and returns non-zero on any incomplete coverage or unresolved reference
- ✅ Multi-part span anchoring: referenced parts with `w:hdr` / `w:ftr` root containers produce `HeaderFooter` subtrees and spans at part-local offsets, editable individually; unreferenced or unmodellable parts remain `<name>#whole` opaque anchors. `docx-set-text` indices cover body / table cells / headers and footers in document order and verify that only parts owning dirty spans changed
- ✅ Run-level structural editing: `docx-insert-run` / `docx-erase-run` / `docx-set-run-style` support Run insertion/deletion and `fo:b` / `fo:i` / `fo:u` / `fo:font-size` / `fo:font-family` across body, table cells, and headers/footers; idempotent edits may leave dirty parts unchanged
- ✅ Paragraph-level structural editing: `docx-insert-paragraph` / `docx-erase-paragraph` use zero-length synthetic spans and empty patches respectively; inserted paragraphs stay editable/removable and only top-level paragraphs are accepted
- ✅ Table-level structural editing: `docx-table-edit` supports `insert-row` / `erase-row` / `insert-cell` / `erase-cell` / `set-cell-span` via `(xml:row-index, xml:cell-index)` anchors; structural patches and Run content patches are merged in one pass over the original span bytes
- ✅ In-cell paragraph structural editing: `insert-cell-paragraph` / `erase-cell-paragraph` use `xml:para-index` anchors and reject deletion of a cell's last paragraph
- ⬜ Pending Phase 1: baseline measurement on 100 independent third-party real docx files, and a real Word (COM automation) per-page pixel diff < 0.05% comparator

> Corpus source requirements are in [tests/corpus/README.md](../../tests/corpus/README.md):
> independent third-party real documents only, never self-generated.
