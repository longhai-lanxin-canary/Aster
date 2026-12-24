# 真实文档语料库

本目录存放用于兼容性回归的**外部真实文档**，原始文档不纳入 Git 版本控制（见 `.gitignore`），仅登记清单 `manifest.csv` 可提交。

## 来源要求

- 必须使用独立第三方真实文档集，**绝不自产自销**（不用 Aster 自己生成的文档作为兼容性裁判）
- 每份文档需记录来源、采集时间、格式版本、SHA-256、许可
- 包含常见办公场景 + 边界构造（自定义 XML、复杂表格、嵌入对象、域、修订、批注）

## 登记规范

复制 `manifest.example.csv` 为 `manifest.csv`，每行一份文档：

| 列 | 说明 |
|---|---|
| `path` | 相对本目录或绝对路径 |
| `sha256` | 文件 SHA-256，验证时强制校验（小写十六进制） |
| `source` | 语料来源（机构 / 公开基准集名称） |
| `license` | 原始文档许可 |
| `collected_at` | 采集日期 YYYY-MM-DD |
| `notes` | 格式版本、特殊构造说明 |

生成 SHA-256：`sha256sum path/to/file.docx`

## 计划规模

| 阶段 | 规模 | 用途 |
|---|---|---|
| Phase 1 前置实验 | 100 份真实 docx | 证伪/证实 Preserve Bag 字节级等价假设（> 95%） |
| Phase 1 | 500 份导入 / 1000 份 OPC 打包 | 导入成功率、OPC 合法性 |
| Phase 5 | 1000 份 PDF | PDF 导入健壮性 |

## 验证命令

```bash
python3 tools/compatcheck/opc_roundtrip.py \
  --manifest tests/corpus/manifest.csv \
  --corpus-root tests/corpus \
  --report build/compat-report.json \
  --markdown build/compat-report.md
```

对每份文档追加三态统计与导入—导出闭环校验：

```bash
./build/tools/asterc/asterc docx-import <file.docx>
./build/tools/asterc/asterc docx-roundtrip <file.docx> /tmp/out.docx
```

`docx-import` 输出 `Modelled` / `Preserved` / `Dropped` 节点数、表格/节统计、页眉页脚引用解析结果、建模部件清单、`document.xml` / 其他建模部件 / **整包**三级字节覆盖率与 Preserve Bag 完整性；若 `Dropped > 0`、任一覆盖率不足 100%、Bag 完整性失败或节引用未解析，命令返回非零。

编辑回归可在单份文档上验证增量写回只改动目标 `<w:t>`：

```bash
./build/tools/asterc/asterc docx-set-text <file.docx> 0 "回归测试文本" /tmp/edited.docx
./build/tools/asterc/asterc docx-import /tmp/edited.docx
```

## 许可证

语料元数据与索引以 MIT 发布；原始文档遵循各自来源许可，不随仓库分发。
