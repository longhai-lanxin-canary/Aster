# compatcheck · 往返保真验证框架

服务于 [ADR-005 Preserve Bag](../../docs/adr/ADR-005-preserve-bag.md) 与 [Phase 1 出口准则](../../docs/roadmap.md#phase-1--格式内核format-core)：

> **打开—不改—保存的 .docx，document.xml 字节级等价率 > 95%**

这是全案最大技术假设的证伪工具。**建议在写第一行业务代码之前，先用 100 份真实文档跑出基线。**

## 度量口径

| 指标 | 定义 | 阈值 |
|---|---|---|
| `document.xml` 字节级等价率 | 逐字节完全相同的文档数 / 含 `word/document.xml` 的文档数 | **> 95%** |
| 部件字节级等价 | 解包 → 不改 → 重打包后，每个 OPC 部件字节完全一致 | 期望 100% |
| 部件元数据等价 | zip 条目 compress_type / date_time / flag_bits / external_attr / extra / comment 一致 | 诊断项 |
| 整包字节等价 | 原文件与重打包文件逐字节相同 | 诊断项（不同压缩器实现可能不同） |

任何差异都会输出**首次差异偏移 + 前后上下文 + 归因分类**（`xml_declaration_only` / `whitespace_only` / `minor_ordering_or_escaping` / `content_or_structure_changed` / `binary_or_encoding_changed`），禁止静默丢弃。

## 使用

### 1. 框架自检（合成样例，非真实语料）

```bash
python3 tools/compatcheck/opc_roundtrip.py --self-test
python3 tools/compatcheck/make_synthetic_sample.py /tmp/aster-e2e.docx
./build/tools/asterc/asterc docx-import /tmp/aster-e2e.docx
./build/tools/asterc/asterc docx-roundtrip /tmp/aster-e2e.docx /tmp/aster-e2e.rt.docx
./build/tools/asterc/asterc docx-set-text /tmp/aster-e2e.docx 2 "表格单元格局部编辑" /tmp/aster-e2e.table.docx
./build/tools/asterc/asterc docx-set-text /tmp/aster-e2e.docx 4 "页眉局部编辑" /tmp/aster-e2e.header.docx
./build/tools/asterc/asterc docx-insert-run /tmp/aster-e2e.docx 0 1 "插入 Run" /tmp/aster-e2e.ins.docx
./build/tools/asterc/asterc docx-set-run-style /tmp/aster-e2e.ins.docx 0 1 fo:i true /tmp/aster-e2e.style.docx
./build/tools/asterc/asterc docx-erase-run /tmp/aster-e2e.style.docx 0 0 /tmp/aster-e2e.final.docx
```

仅用于验证工具本身正确性，**不能作为兼容性证据**。

### 2. 单文件诊断

```bash
python3 tools/compatcheck/opc_roundtrip.py --input sample.docx --output sample.roundtrip.docx
```

### 3. 100 份真实语料批量验证

```bash
# 按 tests/corpus/README.md 登记真实文档到 tests/corpus/manifest.csv
python3 tools/compatcheck/opc_roundtrip.py \
  --manifest tests/corpus/manifest.csv \
  --corpus-root tests/corpus \
  --report build/compat-report.json \
  --markdown build/compat-report.md
```

`manifest.csv` 中每份文档的 SHA-256 会被强制校验，防止语料被意外篡改或路径错配。

## 当前状态与边界

- ✅ 已完成：OPC 解包/重打包（保留 ZIP 元数据）、逐部件字节级比较、差异归因、批量清单校验、JSON/Markdown 报告
- ✅ C++ 侧已接入 vendored miniz 2.2.0 的真实 OPC 容器读写，可用 `asterc opc-roundtrip <file.docx>` 执行同等校验；Python 框架用于批量语料统计、差异定位与归因报告，两者结果可交叉验证
- ✅ C++ 侧已落地 **UDM v1 docx 导入器 + 局部重序列化编辑器**（`src/format/docx_importer.cpp` / `docx_editor.cpp` / `docx_exporter.cpp`）：XML 跨度扫描 → 保守建模 / Preserve Bag 锚定 → 按跨度逐字节还原 `document.xml`。用 `asterc docx-import <file.docx>` 查看三态统计与字节覆盖率，用 `asterc docx-roundtrip <file.docx>` 验证导入—导出闭环，用 `asterc docx-set-text <file.docx> <para-index> <text> <out.docx>` 验证局部编辑。合成自检样例由 `make_synthetic_sample.py` 生成（非真实语料）
- ✅ 脏路径局部重序列化：仅被编辑节点所在 span 标脏，基于 `(xml:para-index, xml:run-index)` 复合锚点生成最小字节补丁（文本替换 / `w:rPr` 属性更新 / `<w:r>` 插入删除），其余 span 与 OPC 部件逐字节写回；不支持的操作与 Preserved 节点编辑明确拒绝并回滚，绝不静默输出损坏文档
- ✅ 表格树建模与表格内段落编辑：`w:tbl` 通过白名单校验后建成 `Table → TableRow → TableCell → Paragraph`，`docx-set-text` 的段落索引按文档顺序包含单元格内段落；含 `w:tblPrEx` / 嵌套表格等未知后代的表格仍整段降级为 `Preserved`
- ✅ 节属性与整包覆盖：`w:sectPr` 建模为 `Section` 并经 `.rels` 解析页眉页脚引用；`docx-import` 同时报告 `Spans` / `Other parts` / `Package` 覆盖率，任一不完整或引用未解析即返回非零
- ✅ 多部件 span anchoring：被引用且含 `w:hdr` / `w:ftr` 的部件生成 `HeaderFooter` 子树并按自身偏移建 span，可单独局部编辑；未引用或不可建模的部件仍为 `<name>#whole` 不透明锚点。`docx-set-text` 的段落索引按文档顺序覆盖正文 / 表格单元格 / 页眉页脚，并核验只有脏 span 所属部件发生变化
- ✅ Run 级结构性编辑：`docx-insert-run` / `docx-erase-run` / `docx-set-run-style` 支持插入/删除 Run 与修改 `fo:b` / `fo:i` / `fo:u` / `fo:font-size` / `fo:font-family`，可作用于正文、表格单元格与页眉页脚段落；幂等编辑允许脏部件无字节变化
- ⬜ 待 Phase 1：段落/表格级结构编辑（增删段落、合并单元格）、100 份独立第三方真实 docx 的基线摸底，以及真实 Word（COM 自动化）逐页像素 diff < 0.05% 的比对器

> 语料来源要求见 [tests/corpus/README.md](../../tests/corpus/README.md)：必须使用独立第三方真实文档，绝不自产自销。
