# Fidelity Matrix（格式保真度矩阵）

> 兼容性不靠感觉，靠数字。本矩阵公开记录每一类格式特性在 Aster 中的处理方式，随语料库回归持续更新。

## 三态定义

| 状态 | 含义 | 可编辑 | 往返行为 |
|---|---|---|---|
| **Modelled** | 已建模进 UDM | ✅ | 结构化解析 → 编辑 → 结构化写出 |
| **Preserved** | 未建模，原样字节保留 | ❌（只读） | 字节级等价写回，由 Preserve Bag 承载 |
| **Dropped** | 确认可安全丢弃 | — | 必须在此矩阵中显式登记；**禁止静默丢弃** |

代码层约束：`NodeState::Preserved` 节点调用 `set_property()` 返回 `ErrorCode::PreservedOnly`（见 `src/model` 与 `tests/unit/model_test.cpp`）。`DocxEditor` 基于 `(xml:para-index, xml:run-index)` 复合锚点生成最小字节补丁，支持文本替换、Run 样式属性修改与 Run 插入/删除；不支持的样式键或 Preserved 节点操作返回 `UnsupportedFormat` / `PreservedOnly` 并回滚 UDM（见 `tests/unit/docx_structural_test.cpp`、`tests/unit/docx_edit_test.cpp`、`tests/unit/docx_table_test.cpp`）。

## 兼容性四层防线

1. **真实 Word（COM 自动化）**：页数一致 + 逐页像素 diff < 0.05%
2. **LibreOffice 独立裁判**：逐行 bbox + 像素棘轮
3. **外部语料库**：绝不自产自销，使用独立第三方真实文档集
4. **模糊 / Schema / 单元测试**：XSD 校验、OPC 合法性、单元测试

## 特性矩阵（UDM v1 导入器实现状态）

「状态」列记录**当前代码路径的实际行为**，非真实语料实测比例；实测数据将在 Phase 1 的 100 份 / 500 份真实文档往返实验后填入。

| 格式 | 特性 | 状态 | 实现与备注 | 验证用例 |
|---|---|---|---|---|
| docx | 段落 / 运行 / `w:pStyle` / `w:jc` / 基础 `w:rPr` / `w:t` / `w:br` / `w:tab` | Modelled | `validate_paragraph` 白名单全通过才由 `model_paragraph` 建模，文本实体解码 | `tests/unit/docx_import_test.cpp` |
| docx | 表格 `w:tbl` → `w:tr` → `w:tc` → `w:p`；`w:tblPr` / `w:tblGrid` / `w:trPr` / `w:tcPr` / `w:gridSpan` / `w:vMerge` | Modelled | `validate_table` 递归校验后由 `model_table` 建成 UDM 树；表格属性写入 PropertyBag；表格内段落同样可局部编辑 | `tests/unit/docx_table_test.cpp`、`make_synthetic_sample.py` |
| docx | 节属性 `w:sectPr`：`w:pgSz` / `w:pgMar` / `w:cols` / `w:type` / `w:docGrid` / `w:pgNumType` / `w:headerReference` / `w:footerReference` | Modelled | `validate_section` 校验后由 `model_section` 建成 `Section` 节点；引用经 `.rels` 解析为实际部件名并校验存在 | `tests/unit/docx_section_test.cpp`、`make_synthetic_sample.py` |
| docx | 嵌套表格 / `w:tblPrEx` / `w:pgBorders` / 字段 / 内容控件 / 绘图 / 批注 / 修订 | Preserved | 任一未知后代导致**整个顶层元素**降级，原始字节入 Preserve Bag，只读 | `tests/unit/docx_import_test.cpp`、`tests/unit/docx_table_test.cpp`、`tests/unit/docx_section_test.cpp`、`make_synthetic_sample.py` |
| docx | XML 声明、命名空间、元素间空白与注释 | Preserved | 作为 Prolog / Gap / Epilog span 原样保留，保证 `document.xml` 100% 字节覆盖 | `tests/unit/docx_import_test.cpp` |
| docx | 页眉页脚部件内容 `w:hdr` / `w:ftr` → `w:p` / `w:r` / 基础样式 | Modelled | 经 `.rels` 引用解析后生成 `HeaderFooter` 子树，按部件自身偏移建立 span；可局部编辑且只改动该部件 | `tests/unit/docx_multipart_test.cpp`、`make_synthetic_sample.py` |
| docx | 关系 / 内容类型 / 自定义 XML / 未被引用或不可建模的部件 | Preserved | 逐部件登记为 `<part-name>#whole` 不透明锚点，整部件字节原样写回；与所有建模部件的 span 锚点合计覆盖整包 100% 解压字节 | `tests/unit/docx_section_test.cpp`、`tests/unit/docx_multipart_test.cpp`、`tests/unit/format_test.cpp` |
| docx | 打印机私有设置 | — | **当前不丢弃**；随所在部件原样保留，未来若需丢弃须显式登记 | — |
| xlsx | 公式 / 单元格样式 | Modelled | Phase 3 | 待补 |
| pptx | 母版 / 形状 | Modelled | Phase 4 | 待补 |

> **待验证声明**：目前仅用合成样例验证了代码路径的保守降级、多部件 span 锚定、整包覆盖与 clean/脏往返；`Dropped` 恒为 0，但真实语料中的建模覆盖率与字节级等价率尚未测量，需按 [tests/corpus/README.md](../../tests/corpus/README.md) 提供独立第三方真实文档后跑出报告。`docx-import` 的返回码已把各部件 span 覆盖、整包覆盖、Preserve Bag 完整性与节引用解析全部纳入门禁。
