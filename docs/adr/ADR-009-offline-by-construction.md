# ADR-009：离线保证的构建期与运行期强制手段

- **状态**：提议（地基阶段已部分落地）
- **日期**：2026-12-23

## 背景

「离线可用」如果只停留在产品宣传或代码约定上，一次误引入的 HTTP 请求、遥测 SDK 或远程字体拉取就会击穿它。尤其在政企、涉密、内网场景中，这不是功能缺陷而是安全事件。

## 决策

**离线是构建产物，不是承诺。** 四道强制手段：

1. **依赖裁剪**：核心库不链接 Qt Network / libcurl 等网络模块；Qt 仅引入 Widgets 等必需组件
2. **链接期符号扫描**：`tools/offline-check/check_symbols.py` 扫描二进制未定义符号，命中 `socket` / `connect` / `getaddrinfo` / `QtNetwork` 等即失败
3. **CI 网络命名空间验证**：`tools/offline-check/check_network.sh` 在 `unshare -n` 中运行 `asterc` 与单元测试
4. **运行时断言器**：`aster::platform::install_offline_guard()` 在进程启动时安装策略；后续接入 seccomp-bpf / NetworkExtension deny-all / WFP

## 理由

- 构建期拦截的成本远低于发布后审计
- 符号扫描与 `unshare -n` 可自动化、可复现，能作为必过 CI 门禁
- 文档解析中的外部资源拉取（远程图片、外部样式表、字体 URL）同样被禁止，见 [SECURITY.md](../../SECURITY.md)

## 被否决的备选

| 备选 | 否决理由 |
|---|---|
| 运行时开关「离线模式」 | 开关可被误关，且网络代码仍存在于产物中 |
| 仅靠 code review | 不可自动化，无法给出可验证证据 |
| 防火墙规则约束 | 属于部署环境而非软件自身属性 |

## 当前落地状态

✅ 符号扫描、`unshare -n` CI、运行时断言器骨架已就位，本地验证 11 个二进制零网络符号。
⬜ 真实 socket 拦截（seccomp-bpf 等）待在 Phase 0 后续补强。
