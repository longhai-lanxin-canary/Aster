# 参与贡献

感谢你考虑为 Aster Office 贡献代码。本项目处于**工程地基**阶段，架构边界与编码规范已经确立，欢迎从标记了 `good first issue` 的任务入手。

## 开发前必读

1. [架构规划方案](docs/architecture/aster-architecture-plan.md) —— 六层架构、三项原则与关键设计决策
2. [ADR 索引](docs/adr/README.md) —— 已定与待定决策
3. [路线图](docs/roadmap.md) —— 出口准则制，不按日历强行推进

## 硬性约束（CI 会拦截）

- **零网络依赖**：不得引入 Qt Network、libcurl、socket 等任何网络 API；CI 在 `unshare -n` 下运行，并扫描未定义符号
- **依赖方向单向**：上层可依赖下层，下层绝不可反向依赖上层；格式适配层仅通过 L2 纯数据接口工作
- **统一字体栈**：排版必须使用 HarfBuzz + ICU + FreeType，不得直接调用 DirectWrite / CoreText
- **禁止静默丢弃**：任何未建模内容必须进入 Preserve Bag，或显式登记于 Fidelity Matrix
- **警告视为错误**：`-Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wsign-conversion -Werror`

## 本地构建

```bash
cmake --preset dev
cmake --build --preset dev
ctest --preset dev
./build/dev/tools/asterc/asterc info
bash tools/offline-check/check_network.sh build/dev
```

## 提交与评审

- 分支命名：`feat/<模块>-<简述>` / `fix/<模块>-<简述>` / `docs/<简述>`
- 提交信息遵循 Conventional Commits：`feat(model): ...` / `fix(formula): ...`
- 每个 PR 必须附带：变更动机、对应 ADR 或 issue、单元测试、离线审计结果
- 修改架构边界或引入新依赖时，先提交 ADR 提案再写代码

## 许可证

核心库与格式适配层为 MPL-2.0，应用层为 Apache-2.0，文档为 CC-BY-4.0。提交即表示同意按对应许可发布你的贡献。
