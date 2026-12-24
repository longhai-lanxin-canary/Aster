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
- ⬜ 待 Phase 1：接入 UDM/Preserve Bag 的**真实结构化编解码**；当前两种工具验证的都是「无修改往返」的容器保真基线，不是「解析进 UDM 再写出」的端到端保真
- ⬜ 待 Phase 1：真实 Word（COM 自动化）逐页像素 diff < 0.05% 的比对器

> 语料来源要求见 [tests/corpus/README.md](../../tests/corpus/README.md)：必须使用独立第三方真实文档，绝不自产自销。
