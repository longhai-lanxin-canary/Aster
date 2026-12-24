#!/usr/bin/env python3
"""OPC / Preserve Bag 往返保真验证框架（Phase 1 前置实验）。

度量口径（对应 docs/roadmap.md Phase 1 出口准则）：
  1. OPC 部件逐字节等价：解包 → 不改 → 重打包，每个部件的字节必须完全一致
  2. word/document.xml 字节级等价率 > 95%（100 份真实文档基线）
  3. 任何差异必须给出首次差异位置与归因分类，禁止静默丢弃

用法:
  python3 tools/compatcheck/opc_roundtrip.py --self-test
  python3 tools/compatcheck/opc_roundtrip.py --input a.docx --output a.roundtrip.docx
  python3 tools/compatcheck/opc_roundtrip.py --manifest tests/corpus/manifest.csv \\
      --report build/compat-report.json --markdown build/compat-report.md

注意：--self-test 使用内建合成样例，仅用于验证框架自身正确性，
      不得作为真实文档兼容性证据。真实语料须从 tests/corpus/ 登记。
"""

from __future__ import annotations

import argparse
import csv
import datetime as dt
import difflib
import hashlib
import json
import os
import shutil
import sys
import tempfile
import xml.etree.ElementTree as ET
import zipfile
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any

SCHEMA_VERSION = "1.0"
DOCUMENT_XML = "word/document.xml"
EQUIVALENCE_THRESHOLD = 0.95


@dataclass
class OpcPart:
    """一个 OPC 部件及其 ZIP 元数据（保真验证需要同时比较字节与元数据）。"""

    name: str
    data: bytes
    compress_type: int = zipfile.ZIP_DEFLATED
    date_time: tuple[int, int, int, int, int, int] = (1980, 1, 1, 0, 0, 0)
    create_system: int = 3
    create_version: int = 20
    extract_version: int = 20
    flag_bits: int = 0
    external_attr: int = 0
    internal_attr: int = 0
    comment: bytes = b""
    extra: bytes = b""

    @property
    def sha256(self) -> str:
        return hashlib.sha256(self.data).hexdigest()


@dataclass
class PartDiff:
    name: str
    status: str  # equal | byte_mismatch | missing | added | metadata_mismatch
    original_size: int = 0
    roundtrip_size: int = 0
    first_diff_offset: int | None = None
    original_context: str = ""
    roundtrip_context: str = ""
    classification: str = ""
    metadata_changes: list[str] = field(default_factory=list)


@dataclass
class FileReport:
    path: str
    sha256: str
    size: int
    part_count: int
    document_xml_present: bool
    document_xml_equivalent: bool
    all_parts_equivalent: bool
    whole_zip_equivalent: bool
    diffs: list[PartDiff] = field(default_factory=list)
    error: str | None = None


# ---------------------------------------------------------------------------
# OPC 读写（保持 ZIP 条目元数据，不做任何规范化）
# ---------------------------------------------------------------------------

def read_opc(path: Path) -> list[OpcPart]:
    parts: list[OpcPart] = []
    with zipfile.ZipFile(path, "r") as zf:
        for info in zf.infolist():
            parts.append(
                OpcPart(
                    name=info.filename,
                    data=zf.read(info),
                    compress_type=info.compress_type,
                    date_time=info.date_time,
                    create_system=info.create_system,
                    create_version=info.create_version,
                    extract_version=info.extract_version,
                    flag_bits=info.flag_bits,
                    external_attr=info.external_attr,
                    internal_attr=info.internal_attr,
                    comment=info.comment,
                    extra=info.extra,
                )
            )
    return parts


def write_opc(parts: list[OpcPart], path: Path) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(path, "w") as zf:
        for p in parts:
            info = zipfile.ZipInfo(filename=p.name, date_time=p.date_time)
            info.compress_type = p.compress_type
            info.create_system = p.create_system
            info.create_version = p.create_version
            info.extract_version = p.extract_version
            info.flag_bits = p.flag_bits & ~0x800  # zipfile 按需重新设置 UTF-8 标志
            info.external_attr = p.external_attr
            info.internal_attr = p.internal_attr
            info.comment = p.comment
            info.extra = p.extra
            zf.writestr(info, p.data)


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


# ---------------------------------------------------------------------------
# 差异归因
# ---------------------------------------------------------------------------

def first_diff(a: bytes, b: bytes, context: int = 60) -> tuple[int, str, str]:
    limit = min(len(a), len(b))
    offset = next((i for i in range(limit) if a[i] != b[i]), limit)
    lo = max(0, offset - context)
    return offset, repr(a[lo : offset + context]), repr(b[lo : offset + context])


def _canonical_xml(element: ET.Element) -> Any:
    """忽略属性顺序与元素间空白的 XML 结构签名。"""
    return (
        element.tag,
        tuple(sorted(element.attrib.items())),
        (element.text or "").strip(),
        tuple(_canonical_xml(child) for child in element),
    )


def classify_diff(a: bytes, b: bytes) -> str:
    """对 document.xml 差异做初步归因（精确归因在 Phase 1 随解析器完善）。"""
    try:
        text_a = a.decode("utf-8")
        text_b = b.decode("utf-8")
    except UnicodeDecodeError:
        return "binary_or_encoding_changed"

    # 仅 XML 声明变化
    decl_a = text_a.split("?>", 1)[0] if text_a.startswith("<?xml") else ""
    decl_b = text_b.split("?>", 1)[0] if text_b.startswith("<?xml") else ""
    body_a = text_a[len(decl_a) + 2 :] if decl_a else text_a
    body_b = text_b[len(decl_b) + 2 :] if decl_b else text_b
    if decl_a != decl_b and body_a == body_b:
        return "xml_declaration_only"

    # 属性顺序或元素间空白差异（XML 语义等价，但字节不等价）
    try:
        if _canonical_xml(ET.fromstring(text_a)) == _canonical_xml(ET.fromstring(text_b)):
            if "".join(text_a.split()) == "".join(text_b.split()):
                return "attribute_order_only"
            return "attribute_order_or_whitespace"
    except ET.ParseError:
        pass

    # 空白/换行差异
    if "".join(text_a.split()) == "".join(text_b.split()):
        return "whitespace_only"

    # 轻微转义差异
    if difflib.SequenceMatcher(None, text_a, text_b).ratio() > 0.995:
        return "minor_ordering_or_escaping"

    return "content_or_structure_changed"


def compare_parts(original: list[OpcPart], roundtrip: list[OpcPart]) -> tuple[list[PartDiff], bool]:
    map_a = {p.name: p for p in original}
    map_b = {p.name: p for p in roundtrip}
    diffs: list[PartDiff] = []

    for name in map_a:
        a = map_a[name]
        if name not in map_b:
            diffs.append(PartDiff(name=name, status="missing", original_size=len(a.data)))
            continue
        b = map_b[name]
        if a.data != b.data:
            offset, ctx_a, ctx_b = first_diff(a.data, b.data)
            diffs.append(
                PartDiff(
                    name=name,
                    status="byte_mismatch",
                    original_size=len(a.data),
                    roundtrip_size=len(b.data),
                    first_diff_offset=offset,
                    original_context=ctx_a,
                    roundtrip_context=ctx_b,
                    classification=classify_diff(a.data, b.data),
                )
            )
            continue
        meta_changes: list[str] = []
        for attr in ("compress_type", "date_time", "flag_bits", "external_attr", "extra", "comment"):
            if getattr(a, attr) != getattr(b, attr):
                meta_changes.append(attr)
        if meta_changes:
            diffs.append(
                PartDiff(name=name, status="metadata_mismatch",
                         original_size=len(a.data), roundtrip_size=len(b.data),
                         metadata_changes=meta_changes)
            )

    for name in map_b:
        if name not in map_a:
            diffs.append(PartDiff(name=name, status="added", roundtrip_size=len(map_b[name].data)))

    return diffs, len(diffs) == 0


def analyze_document(path: Path, work_dir: Path | None = None) -> FileReport:
    """执行一次「打开—不改—保存」往返并生成逐部件字节级报告。"""
    try:
        original = read_opc(path)
    except (zipfile.BadZipFile, OSError) as exc:
        return FileReport(
            path=str(path), sha256="", size=path.stat().st_size if path.exists() else 0,
            part_count=0, document_xml_present=False, document_xml_equivalent=False,
            all_parts_equivalent=False, whole_zip_equivalent=False, error=f"read failed: {exc}",
        )

    tmp = Path(tempfile.mkdtemp(prefix="aster-rt-", dir=work_dir))
    try:
        roundtrip_path = tmp / "roundtrip.docx"
        write_opc(original, roundtrip_path)
        roundtrip = read_opc(roundtrip_path)
        diffs, all_equal = compare_parts(original, roundtrip)

        names = {p.name for p in original}
        doc_present = DOCUMENT_XML in names
        doc_equivalent = doc_present and not any(
            d.name == DOCUMENT_XML and d.status != "equal" for d in diffs
        )
        whole_zip = path.read_bytes() == roundtrip_path.read_bytes()

        return FileReport(
            path=str(path),
            sha256=sha256_file(path),
            size=path.stat().st_size,
            part_count=len(original),
            document_xml_present=doc_present,
            document_xml_equivalent=doc_equivalent,
            all_parts_equivalent=all_equal,
            whole_zip_equivalent=whole_zip,
            diffs=diffs,
        )
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


# ---------------------------------------------------------------------------
# 合成自检样例（仅验证框架，不是真实语料）
# ---------------------------------------------------------------------------

def build_synthetic_sample(path: Path) -> None:
    """构造包含常见边界的 OPC 样例：自定义 XML、未知扩展、UTF-8 文本、多部件。"""
    parts = [
        OpcPart(
            name="[Content_Types].xml",
            data=(
                b'<?xml version="1.0" encoding="UTF-8" standalone="yes"?>'
                b'<Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types">'
                b'<Default Extension="xml" ContentType="application/xml"/>'
                b'<Override PartName="/word/document.xml" '
                b'ContentType="application/vnd.openxmlformats-officedocument.wordprocessingml.document.main+xml"/>'
                b'</Types>'
            ),
        ),
        OpcPart(
            name=DOCUMENT_XML,
            data=(
                '<?xml version="1.0" encoding="UTF-8" standalone="yes"?>'
                '<w:document xmlns:w="http://schemas.openxmlformats.org/wordprocessingml/2006/main">'
                '<w:body><w:p><w:r><w:t>Aster 保真测试 · 中文与 Émoji 🚀</w:t></w:r></w:p>'
                '<w:customXml w:uri="urn:aster:synthetic" w:element="vendorExt">'
                '<vendor:payload xmlns:vendor="urn:aster:synthetic">opaque bytes</vendor:payload>'
                '</w:customXml></w:body></w:document>'
            ).encode("utf-8"),
        ),
        OpcPart(name="docProps/core.xml", data=b'<?xml version="1.0"?><cp:coreProperties/>'),
        OpcPart(name="word/media/unknown.bin", data=bytes(range(256))),
    ]
    write_opc(parts, path)


def run_self_test() -> int:
    with tempfile.TemporaryDirectory(prefix="aster-selftest-") as d:
        sample = Path(d) / "synthetic.docx"
        build_synthetic_sample(sample)
        report = analyze_document(sample, work_dir=Path(d))

        checks = {
            "4 个部件完整读取": report.part_count == 4,
            "document.xml 存在": report.document_xml_present,
            "document.xml 字节级等价": report.document_xml_equivalent,
            "全部部件字节级等价": report.all_parts_equivalent,
            "差异数为 0": len(report.diffs) == 0,
            "无解析错误": report.error is None,
        }
        print("=== 框架自检（合成样例，非真实语料）===")
        for name, ok in checks.items():
            print(f"  {'PASS' if ok else 'FAIL'}  {name}")
        # 负向测试：确认框架能够检出字节差异并给出归因
        a = b'<?xml version="1.0"?><a x="1" y="2"/>'
        b = b'<?xml version="1.0"?><a y="2" x="1"/>'
        offset, _, _ = first_diff(a, b)
        negative_ok = offset > 0 and classify_diff(a, b).startswith("attribute_order")
        print(f"  {'PASS' if negative_ok else 'FAIL'}  负向测试：检出属性顺序差异并归类")
        return 0 if all(checks.values()) and negative_ok else 1


# ---------------------------------------------------------------------------
# 批量语料验证
# ---------------------------------------------------------------------------

def load_manifest(path: Path) -> list[dict[str, str]]:
    with path.open("r", encoding="utf-8", newline="") as f:
        reader = csv.DictReader(f)
        required = {"path", "sha256"}
        if not reader.fieldnames or not required.issubset(reader.fieldnames):
            raise ValueError(f"manifest 缺少必需列: {required - set(reader.fieldnames or [])}")
        return list(reader)


def run_batch(manifest_path: Path, report_path: Path | None,
              markdown_path: Path | None, corpus_root: Path | None) -> int:
    manifest = load_manifest(manifest_path)
    if not manifest:
        print("manifest 中没有文档条目", file=sys.stderr)
        return 2

    reports: list[dict[str, Any]] = []
    errors: list[str] = []
    for row in manifest:
        p = Path(row["path"])
        if not p.is_absolute() and corpus_root is not None:
            p = corpus_root / p
        if not p.exists():
            errors.append(f"缺少语料文件: {p}")
            continue
        actual_sha = sha256_file(p)
        if actual_sha != row["sha256"].strip().lower():
            errors.append(f"SHA-256 不匹配: {p} (登记 {row['sha256']}, 实际 {actual_sha})")
            continue
        r = analyze_document(p)
        reports.append({
            "path": str(p), "sha256": r.sha256, "size": r.size,
            "part_count": r.part_count,
            "document_xml_present": r.document_xml_present,
            "document_xml_equivalent": r.document_xml_equivalent,
            "all_parts_equivalent": r.all_parts_equivalent,
            "whole_zip_equivalent": r.whole_zip_equivalent,
            "diffs": [d.__dict__ for d in r.diffs],
            "error": r.error,
        })

    doc_files = [r for r in reports if r["document_xml_present"]]
    doc_equiv = sum(1 for r in doc_files if r["document_xml_equivalent"])
    rate = doc_equiv / len(doc_files) if doc_files else 0.0
    summary = {
        "registered": len(manifest),
        "analyzed": len(reports),
        "errors": errors,
        "document_xml_files": len(doc_files),
        "document_xml_equivalent": doc_equiv,
        "document_xml_equivalence_rate": round(rate, 4),
        "threshold": EQUIVALENCE_THRESHOLD,
        "threshold_met": rate > EQUIVALENCE_THRESHOLD and not errors,
        "all_parts_equivalent": sum(1 for r in reports if r["all_parts_equivalent"]),
    }
    payload = {
        "schema_version": SCHEMA_VERSION,
        "generated_at": dt.datetime.now(dt.timezone.utc).isoformat(),
        "mode": "corpus",
        "manifest": str(manifest_path),
        "summary": summary,
        "files": reports,
    }

    if report_path:
        report_path.parent.mkdir(parents=True, exist_ok=True)
        report_path.write_text(json.dumps(payload, ensure_ascii=False, indent=2), encoding="utf-8")
    if markdown_path:
        markdown_path.parent.mkdir(parents=True, exist_ok=True)
        lines = [
            "# Preserve Bag 往返保真报告",
            "",
            f"- 生成时间：{payload['generated_at']}",
            f"- 语料登记：{manifest_path}",
            f"- 登记 / 实测：{summary['registered']} / {summary['analyzed']}",
            f"- document.xml 字节级等价：{doc_equiv}/{len(doc_files)} = {rate:.2%}",
            f"- 出口准则阈值：> {EQUIVALENCE_THRESHOLD:.0%} → "
            f"{'达标' if summary['threshold_met'] else '未达标'}",
            "",
            "| 文档 | 部件数 | document.xml 等价 | 全部部件等价 | 差异数 |",
            "|---|---:|---|---|---:|",
        ]
        for r in reports:
            lines.append(
                f"| {Path(r['path']).name} | {r['part_count']} | "
                f"{'✅' if r['document_xml_equivalent'] else '❌'} | "
                f"{'✅' if r['all_parts_equivalent'] else '❌'} | {len(r['diffs'])} |"
            )
        if errors:
            lines += ["", "## 错误", ""] + [f"- {e}" for e in errors]
        markdown_path.write_text("\n".join(lines) + "\n", encoding="utf-8")

    print(json.dumps(summary, ensure_ascii=False, indent=2))
    return 0 if summary["threshold_met"] else 1


def main() -> int:
    parser = argparse.ArgumentParser(description="OPC / Preserve Bag 往返保真验证")
    parser.add_argument("--self-test", action="store_true", help="运行框架自检（合成样例）")
    parser.add_argument("--input", type=Path, help="单份 docx 输入路径")
    parser.add_argument("--output", type=Path, help="单份往返输出路径（默认不落盘）")
    parser.add_argument("--manifest", type=Path, help="语料登记 CSV")
    parser.add_argument("--corpus-root", type=Path, help="manifest 中相对路径的根目录")
    parser.add_argument("--report", type=Path, help="JSON 报告输出路径")
    parser.add_argument("--markdown", type=Path, help="Markdown 报告输出路径")
    args = parser.parse_args()

    if args.self_test:
        return run_self_test()

    if args.manifest:
        return run_batch(args.manifest, args.report, args.markdown, args.corpus_root)

    if args.input:
        r = analyze_document(args.input)
        if args.output:
            write_opc(read_opc(args.input), args.output)
        print(json.dumps(r.__dict__, ensure_ascii=False, indent=2, default=lambda o: o.__dict__))
        return 0 if r.all_parts_equivalent and r.error is None else 1

    parser.print_help()
    return 2


if __name__ == "__main__":
    raise SystemExit(main())
