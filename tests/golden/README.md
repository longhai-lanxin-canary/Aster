# 黄金基准文件（Golden Files）

本目录存放与真实 Word / LibreOffice 比对生成的逐页像素基准、行盒 bbox 与分页结果，不纳入 Git 版本控制（体积大，单独管理）。

## 比对规则

- **真实 Word（COM 自动化）**：页数一致，逐页像素 diff < 0.05%
- **LibreOffice 独立裁判**：逐行 bbox 差异 < 2%，像素棘轮只收紧不放宽
- 任何差异需归因到 [Fidelity Matrix](../../docs/fidelity-matrix.md) 中的具体条目

## 命令

基准生成与差分工具 `tools/compatcheck` 将在 Phase 1 随格式内核一同落地。
