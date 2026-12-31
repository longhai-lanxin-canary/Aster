#!/usr/bin/env python3
"""100-document structured synthetic Preserve Bag stress gate (Phase 1 pre-flight).

生成 100 份结构各异的合成 .docx（段落 / Run / 表格 / 合并单元格 / 节属性 / 页眉页脚 /
注释 / 处理指令 / 字段 / SDT / 绘图 / 不透明部件 / ZIP 元数据变体），逐份运行
`asterc docx-import` 与 `asterc docx-roundtrip`，统计：

  - Dropped == 0 与整包字节覆盖率 100%
  - word/document.xml 逐字节等价率（Phase 1 目标 > 95%）
  - OPC 全部件逐字节等价通过率

注意：这是**合成结构变体压测**，用于尽早证伪 Preserve Bag 假设；真实文档语料
仍须登记到 tests/corpus/manifest.csv 并另跑 opc_roundtrip.py --manifest。
"""

from __future__ import annotations

import argparse
import json
import random
import re
import subprocess
import sys
import zipfile
from pathlib import Path

W_NS = "http://schemas.openxmlformats.org/wordprocessingml/2006/main"
R_NS = "http://schemas.openxmlformats.org/officeDocument/2006/relationships"

CONTENT_TYPES = (
    '<?xml version="1.0" encoding="UTF-8" standalone="yes"?>'
    '<Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types">'
    '<Default Extension="rels" ContentType="application/vnd.openxmlformats-package.relationships+xml"/>'
    '<Default Extension="xml" ContentType="application/xml"/>'
    '<Default Extension="bin" ContentType="application/octet-stream"/>'
    '</Types>'
)
ROOT_RELS = (
    '<?xml version="1.0" encoding="UTF-8" standalone="yes"?>'
    '<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships">'
    '<Relationship Id="rId1" Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument" Target="word/document.xml"/>'
    '</Relationships>'
)
DOC_RELS = (
    '<?xml version="1.0" encoding="UTF-8" standalone="yes"?>'
    '<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships">'
    '<Relationship Id="rId2" Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/header" Target="header1.xml"/>'
    '<Relationship Id="rId3" Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/footer" Target="footer1.xml"/>'
    '</Relationships>'
)
SECT_PR = (
    '<w:sectPr><w:headerReference w:type="default" r:id="rId2"/>'
    '<w:footerReference w:type="default" r:id="rId3"/>'
    '<w:type w:val="nextPage"/><w:pgSz w:w="11906" w:h="16838"/>'
    '<w:pgMar w:top="1440" w:right="1800" w:bottom="1440" w:left="1800"'
    ' w:header="720" w:footer="720" w:gutter="0"/>'
    '<w:cols w:num="1" w:space="425"/></w:sectPr>'
)


def esc(text: str) -> str:
    return text.replace("&", "&amp;").replace("<", "&lt;").replace(">", "&gt;")


def paragraph(rng: random.Random, idx: int) -> str:
    ppr = rng.choice([
        "",
        '<w:pPr><w:pStyle w:val="Normal"/></w:pPr>',
        '<w:pPr><w:jc w:val="center"/></w:pPr>',
    ])
    runs = []
    for r in range(rng.randint(1, 4)):
        text = rng.choice([
            f"段落 {idx} / Run {r}：中文 &amp; &lt;标签&gt; \"引号\"",
            f"Paragraph {idx}-{r} with ASCII, entity &#x4E2D;, and a>b attribute test",
            "纯文本 &amp; 字符引用 &#x2014; 与 &lt;w:t&gt; 类似字面量",
        ])
        rpr = rng.choice(["", "<w:rPr><w:b/></w:rPr>", "<w:rPr><w:i/><w:sz w:val=\"24\"/></w:rPr>"])
        runs.append(f"<w:r>{rpr}<w:t xml:space=\"preserve\">{text}</w:t></w:r>")
    if rng.random() < 0.2:
        runs.append("<w:r><w:br/><w:tab/></w:r>")
    return f"<w:p>{ppr}{''.join(runs)}</w:p>"


def table(rng: random.Random, idx: int) -> str:
    cols = rng.randint(2, 3)
    rows = rng.randint(1, 4)
    grid = "".join(f'<w:gridCol w:w="{1800 * cols}"/>' for _ in range(cols))
    body = []
    for r in range(rows):
        cells = []
        for c in range(cols):
            span = f'<w:gridSpan w:val="2"/>' if c == 0 and cols == 2 and r == 0 and rng.random() < 0.4 else ""
            cells.append(
                f'<w:tc><w:tcPr><w:tcW w:w="3600" w:type="dxa"/>{span}</w:tcPr>'
                f'<w:p><w:r><w:t>单元格 {idx}-{r}-{c}</w:t></w:r></w:p></w:tc>'
            )
        body.append(f"<w:tr>{''.join(cells)}</w:tr>")
    return (
        '<w:tbl><w:tblPr><w:tblStyle w:val="TableGrid"/><w:tblW w:w="0" w:type="auto"/></w:tblPr>'
        f"<w:tblGrid>{grid}</w:tblGrid>{''.join(body)}</w:tbl>"
    )


def document_xml(rng: random.Random, seed: int) -> str:
    parts = []
    for i in range(rng.randint(2, 12)):
        parts.append(paragraph(rng, i))
        if rng.random() < 0.3:
            parts.append(table(rng, i))
    if rng.random() < 0.5:
        parts.append(
            "<w:p><w:r><w:fldChar w:fldCharType=\"begin\"/></w:r>"
            "<w:r><w:instrText> PAGE </w:instrText></w:r>"
            "<w:r><w:fldChar w:fldCharType=\"end\"/></w:r></w:p>"
        )
    if rng.random() < 0.5:
        parts.append(
            '<w:sdt><w:sdtPr><w:alias w:val="内容控件"/></w:sdtPr>'
            "<w:sdtContent><w:p><w:r><w:t>SDT</w:t></w:r></w:p></w:sdtContent></w:sdt>"
        )
    if rng.random() < 0.5:
        parts.append("<w:p><w:r><w:drawing><w:inline>opaque-drawing-bytes</w:inline></w:drawing></w:r></w:p>")
    if rng.random() < 0.5:
        parts.append("<!-- preserved comment -->")
    if rng.random() < 0.3:
        parts.append("<?aster-preserved processing-instruction?>")
    parts.append(SECT_PR)
    decl = rng.choice([
        '<?xml version="1.0" encoding="UTF-8" standalone="yes"?>',
        '<?xml version="1.0" encoding="UTF-8"?>',
    ])
    return (
        f'{decl}<w:document xmlns:w="{W_NS}" xmlns:r="{R_NS}" '
        f'w14:custom="a>b" xmlns:w14="http://schemas.microsoft.com/office/word/2010/wordml">'
        f"<w:body>{''.join(parts)}</w:body></w:document>"
    )


def build_docx(path: Path, seed: int) -> None:
    rng = random.Random(seed)
    files: dict[str, bytes] = {
        "[Content_Types].xml": CONTENT_TYPES.encode(),
        "_rels/.rels": ROOT_RELS.encode(),
        "word/document.xml": document_xml(rng, seed).encode(),
        "word/_rels/document.xml.rels": DOC_RELS.encode(),
        "word/header1.xml": (
            '<?xml version="1.0" encoding="UTF-8" standalone="yes"?>'
            f'<w:hdr xmlns:w="{W_NS}"><w:p><w:r><w:t>页眉 {seed}</w:t></w:r></w:p></w:hdr>'
        ).encode(),
        "word/footer1.xml": (
            '<?xml version="1.0" encoding="UTF-8" standalone="yes"?>'
            f'<w:ftr xmlns:w="{W_NS}"><w:p><w:r><w:t>页脚 {seed}</w:t></w:r></w:p></w:ftr>'
        ).encode(),
    }
    if rng.random() < 0.6:
        files["docProps/core.xml"] = (
            '<?xml version="1.0" encoding="UTF-8" standalone="yes"?>'
            f"<cp:coreProperties xmlns:cp=\"http://schemas.openxmlformats.org/package/2006/metadata/core-properties\"><dc:title>Doc {seed}</dc:title></cp:coreProperties>"
        ).encode()
    if rng.random() < 0.5:
        files[f"word/media/image{seed % 7}.bin"] = bytes(rng.randrange(256) for _ in range(rng.randint(32, 256)))
    if rng.random() < 0.4:
        files["customXml/item1.xml"] = f"<root><seed>{seed}</seed></root>".encode()

    with zipfile.ZipFile(path, "w") as z:
        for name, data in files.items():
            info = zipfile.ZipInfo(name, date_time=(2020 + seed % 5, 1 + seed % 12, 1 + seed % 28, seed % 24, 0, 0))
            info.compress_type = rng.choice([zipfile.ZIP_STORED, zipfile.ZIP_DEFLATED])
            info.create_system = 3
            info.external_attr = 0o600 << 16
            if rng.random() < 0.2:
                info.comment = f"aster-seed-{seed}".encode()
            z.writestr(info, data)


def run(asterc: Path, cmd: str, *args: str) -> str:
    p = subprocess.run([str(asterc), cmd, *args], capture_output=True, text=True, check=False)
    if p.returncode != 0:
        raise RuntimeError(f"{cmd} failed ({p.returncode}): {p.stdout}\n{p.stderr}")
    return p.stdout


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--asterc", type=Path, default=Path("build/tools/asterc/asterc"))
    ap.add_argument("--count", type=int, default=100)
    ap.add_argument("--report", type=Path, default=Path("build/compat-report-synthetic100.json"))
    ap.add_argument("--work", type=Path, default=Path("/tmp/aster-stress100"))
    args = ap.parse_args()

    args.work.mkdir(parents=True, exist_ok=True)
    results = []
    for seed in range(1, args.count + 1):
        src = args.work / f"doc-{seed:03d}.docx"
        rt = args.work / f"doc-{seed:03d}.rt.docx"
        build_docx(src, seed)
        imported = run(args.asterc, "docx-import", str(src))
        roundtrip = run(args.asterc, "docx-roundtrip", str(src), str(rt))
        dropped = int(re.search(r"dropped=(\d+)", imported).group(1))
        coverage = "Package        :" in imported and "complete" in imported.split("Package        :")[1].splitlines()[0]
        docx_equal = "document.xml   : 字节级等价" in roundtrip
        opc_equal = "部件字节级等价, PASS" in roundtrip
        with zipfile.ZipFile(src) as a, zipfile.ZipFile(rt) as b:
            names_ok = a.namelist() == b.namelist()
            bytes_ok = names_ok and all(a.read(n) == b.read(n) for n in a.namelist())
        ok = dropped == 0 and coverage and docx_equal and opc_equal and bytes_ok
        results.append({
            "seed": seed,
            "dropped": dropped,
            "coverage_complete": coverage,
            "document_xml_byte_identical": docx_equal,
            "opc_parts_byte_identical": opc_equal and bytes_ok,
            "pass": ok,
        })
        if not ok:
            print(f"FAIL seed={seed}: {results[-1]}", file=sys.stderr)

    passed = sum(1 for r in results if r["pass"])
    docx_rate = sum(1 for r in results if r["document_xml_byte_identical"]) / len(results)
    report = {
        "kind": "structured-synthetic-stress",
        "disclaimer": "synthetic structural variants only; real-corpus validation still required",
        "count": len(results),
        "passed": passed,
        "dropped_zero": sum(1 for r in results if r["dropped"] == 0),
        "coverage_complete": sum(1 for r in results if r["coverage_complete"]),
        "document_xml_byte_identical_rate": docx_rate,
        "results": results,
    }
    args.report.parent.mkdir(parents=True, exist_ok=True)
    args.report.write_text(json.dumps(report, ensure_ascii=False, indent=2))
    print(
        f"Preserve Bag stress ({len(results)} synthetic structural variants): "
        f"{passed}/{len(results)} PASS, dropped=0 on {report['dropped_zero']}, "
        f"document.xml byte-identical {docx_rate:.1%}"
    )
    return 0 if passed == len(results) and docx_rate > 0.95 else 1


if __name__ == "__main__":
    raise SystemExit(main())
