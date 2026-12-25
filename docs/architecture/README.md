# 架构文档

| 文档 | 内容 |
|---|---|
| [aster-architecture-plan.md](aster-architecture-plan.md) | 完整架构规划方案（14 章 + 12 项 ADR + 源码目录结构），立项评审主文档 |
| [../roadmap.md](../roadmap.md) | 六阶段出口准则制路线图 |
| [../fidelity-matrix.md](../fidelity-matrix.md) | 格式保真度矩阵与三态标注规范 |
| [../performance-baselines.md](../performance-baselines.md) | 性能基线（待验证目标值）与棘轮机制 |
| [../adr/README.md](../adr/README.md) | 架构决策记录（ADR）索引 |
| [../decisions/tech-stack-workload-comparison.md](../decisions/tech-stack-workload-comparison.md) | 六语言技术栈工作量对比与局部替换论证 |

## 架构一句话

**六层单向依赖 + 横跨底部的格式适配层**，以统一文档模型（UDM）为核心，以 Preserve Bag 三态保真为兼容性命脉，以「离线是构建产物」为贯穿全链路的硬约束。

## 当前仓库与完整方案的阶段对应

主文档中的 **Phase 0 · 地基** 对应本仓库当前状态。已经落地：

- ✅ CMake 分层工程骨架（10 个模块 target + 可选 Qt6 外壳）
- ✅ `aster_base` / `aster_model` / `aster_format` / `aster_formula` / `aster_layout` / `aster_render` / `aster_edit` / `aster_font` / `aster_platform` 的接口与最小可编译实现
- ✅ Preserve Bag 三态保真载体与 `Preserved` 节点只读约束
- ✅ Excel 1900 日期系统（含 1900-02-29 兼容错误）、15 位有效数字、错误传播的最小实现
- ✅ 无头 CLI `asterc`（含 `opc-inspect` / `opc-roundtrip` / `docx-import` / `docx-roundtrip` / `docx-set-text` / `docx-insert-run` / `docx-erase-run` / `docx-set-run-style`）、678 项单元测试、离线符号审计与 `unshare -n` CI
- ✅ vendored miniz 2.2.0（MIT），C++ 侧 OPC/ZIP 真实解包与重打包；`tools/compatcheck` 往返保真验证框架
- ✅ XML 字节跨度扫描器与 UDM v1 docx 保守导入器：白名单内段落/运行与表格树（`Table → TableRow → TableCell → Paragraph`）建模为 `Modelled`，未知元素整段降级为只读 `Preserved` 并原样入 Preserve Bag；span 覆盖 100% 原始字节，`Dropped` 恒为 0
- ✅ 局部重序列化编辑器 `DocxEditor`：基于 `(xml:para-index, xml:run-index)` 复合锚点，每次变更从原始字节与当前 UDM 子树重新生成完整补丁列表——支持文本替换、Run 样式属性修改与 Run 插入/删除，仅目标 span 标脏，其余字节与 OPC 部件逐字节写回；不支持的操作与 Preserved 编辑明确拒绝并回滚
- ✅ `w:sectPr` 节属性建模为 `Section` 节点（页面尺寸/边距/分栏/页眉页脚引用），引用经 `.rels` 解析为实际 OPC 部件名
- ✅ **多部件 span anchoring**：被引用且含 `w:hdr` / `w:ftr` 的部件生成 `HeaderFooter` 子树与独立 span，可单独局部编辑；其余部件登记为 `<name>#whole` 不透明锚点，Preserve Bag 覆盖口径为整包 100% 解压字节
- ✅ 第三方依赖清单见 [docs/dependencies.md](../dependencies.md)

尚未落地（属 Phase 1+）：

- ⬜ Qt 6.12 LTS 与插件化 UI 骨架（Qt6 窗口骨架已就位，命令总线待做）
- ⬜ 统一字体栈的真实 HarfBuzz + ICU + FreeType 接入
- ⬜ IPC 框架与文档工作进程崩溃隔离
- ⬜ OOXML 全量编解码（修订、批注、嵌套表格、复杂页眉页脚等建模）、段落/表格级结构编辑（增删段落、合并单元格）与 100 份真实文档往返验证
