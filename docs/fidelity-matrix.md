# Fidelity Matrix（格式保真度矩阵）

> 兼容性不靠感觉，靠数字。本矩阵公开记录每一类格式特性在 Aster 中的处理方式，随语料库回归持续更新。

## 三态定义

| 状态 | 含义 | 可编辑 | 往返行为 |
|---|---|---|---|
| **Modelled** | 已建模进 UDM | ✅ | 结构化解析 → 编辑 → 结构化写出 |
| **Preserved** | 未建模，原样字节保留 | ❌（只读） | 字节级等价写回，由 Preserve Bag 承载 |
| **Dropped** | 确认可安全丢弃 | — | 必须在此矩阵中显式登记；**禁止静默丢弃** |

代码层约束：`NodeState::Preserved` 节点调用 `set_property()` 返回 `ErrorCode::PreservedOnly`（见 `src/model` 与 `tests/unit/model_test.cpp`）。

## 兼容性四层防线

1. **真实 Word（COM 自动化）**：页数一致 + 逐页像素 diff < 0.05%
2. **LibreOffice 独立裁判**：逐行 bbox + 像素棘轮
3. **外部语料库**：绝不自产自销，使用独立第三方真实文档集
4. **模糊 / Schema / 单元测试**：XSD 校验、OPC 合法性、单元测试

## 特性矩阵（模板，随 Phase 1 实测填充）

| 格式 | 特性 | 状态 | 备注 | 验证用例 |
|---|---|---|---|---|
| docx | 段落 / 运行 / 基础字符样式 | Modelled | UDM v1 目标 | 待补 |
| docx | 节 / 页眉页脚 / 分栏 | Modelled | UDM v1 目标 | 待补 |
| docx | 表格基础 | Modelled | UDM v1 目标 | 待补 |
| docx | 自定义 XML / 未知扩展部件 | Preserved | Preserve Bag 原样字节写回 | 待补 |
| docx | 未建模的兼容属性 | Preserved | 锚定到 UDM 节点 | 待补 |
| docx | 打印机私有设置 | Dropped | 需显式登记，禁止静默丢弃 | 待补 |
| xlsx | 公式 / 单元格样式 | Modelled | Phase 3 | 待补 |
| pptx | 母版 / 形状 | Modelled | Phase 4 | 待补 |

> **待验证声明**：当前表格为规范模板，非实测结果。所有实测数据将在 Phase 1 的 100 份 / 500 份真实文档往返实验后填入，并附语料来源与可复现命令。
