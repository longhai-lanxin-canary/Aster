# 架构决策记录（ADR）

每条 ADR 记录一个影响架构的决定：**背景 → 决策 → 理由 → 被否决的备选 → 后果**。已定决策不随意推翻；修改需提交新 ADR 并标注 supersedes。

## 已提议的核心 ADR

| 编号 | 议题 | 状态 | 文档 |
|---|---|---|---|
| ADR-001 | Qt 6.12 LTS + Widgets 为主 + Quick 为辅 | 提议 | 见主方案 §5.1 |
| ADR-002 | 统一文档模型 UDM 与三应用特化的边界 | 提议 | 见主方案 §3 |
| ADR-003 | 跨平台统一字体栈（HarfBuzz + ICU + FreeType） | 提议 | [ADR-003](ADR-003-unified-font-stack.md) |
| ADR-004 | 排版引擎三段式与增量失效策略 | 提议 | 见主方案 §4 |
| ADR-005 | Preserve Bag 三态保真机制 | 提议 | [ADR-005](ADR-005-preserve-bag.md) |
| ADR-006 | 原生格式 `.kdoc` 采用 ZIP + CBOR 二进制 | 提议 | 见主方案 §3.6 |
| ADR-007 | 公式引擎以 Excel 行为为规范而非数学规范 | 提议 | [ADR-007](ADR-007-excel-semantics.md) |
| ADR-008 | 多进程（文档工作进程）隔离模型与 IPC 协议 | 提议 | 见主方案 §5.4 |
| ADR-009 | 离线保证的构建期与运行期强制手段 | 提议 | [ADR-009](ADR-009-offline-by-construction.md) |
| ADR-010 | 开源许可：核心库 MPL-2.0（文件级 copyleft） | 提议 | [ADR-010](ADR-010-licensing.md) |
| ADR-011 | 兼容性验证的独立裁判与棘轮阈值 | 提议 | 见主方案 §6 |
| ADR-012 | 脚本引擎选型（Lua 5.4 vs QuickJS） | 待定 | 见下方 Q1 |

## 待定决策（需 ADR 拍板）

| # | 议题 | 选项 | 建议 |
|---|---|---|---|
| Q1 | 脚本引擎 | Lua 5.4 / QuickJS / 双栈 | **Lua 5.4 优先**（体积小、C API 稳、嵌入简单） |
| Q2 | 图表引擎 | Qt Graphs / 自研 QPainter | **自研**（需与 Writer/Impress/PDF 三处一致渲染） |
| Q3 | PDF 导入后端 | Qt PDF / PDFium | **PDFium**（BSD、文本层更准），需评估 LGPL 兼容性；Qt PDF 为 LGPL 更稳 |
| Q4 | 原生格式编码 | CBOR / Protobuf / 自研二进制 | **CBOR**（自描述、易调试、跨语言友好） |
| Q5 | 协同方案 | 自研 CRDT / Yjs 兼容格式 | **Yjs 兼容格式**（复用成熟实现） |
| Q6 | 旧格式转换器 | 捆绑 LibreOffice / 调用系统安装 / 放弃 | **可选检测 + 引导安装**，不捆绑 |
| Q7 | 图形上下文 | QPainter / Skia / 自研 | **QPainter**（与 Qt UI 深度集成，PDF 与屏幕共用） |
| Q8 | 域计算的触发时机 | 打开即算 / 按需算 / 打印前算 | **按需 + 打印前强制刷新**（对齐 Word 行为） |

完整论证见 [主方案](../architecture/aster-architecture-plan.md) 与 [技术栈工作量对比](../decisions/tech-stack-workload-comparison.md)。
