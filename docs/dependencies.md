# 第三方依赖清单（全部 vendored）

> 对应 [Phase 0 出口准则](roadmap.md#phase-0--地基foundation)：**依赖全部 vendored，离线可构建**。
> 任何新增依赖都必须在此登记，并通过 `OFFLINE_AUDIT` 工作流。

| 依赖 | 版本 | 许可 | 用途 | 路径 | 网络符号 |
|---|---|---|---|---|---|
| **miniz** | 2.2.0 | MIT | 纯内存 ZIP/OPC 解包与重打包（DEFLATE/INFLATE） | `third_party/miniz/` | 无（编译期 `MINIZ_NO_STDIO`） |

## miniz 适配说明

- 来源：`https://github.com/richgel999/miniz` tag `2.2.0`
- 许可全文：`third_party/miniz/LICENSE`
- 上游通过 CMake 生成 `miniz_export.h`；本仓库提供静态库适配版（`#define MINIZ_EXPORT` 为空），见 `third_party/miniz/miniz_export.h`
- 不套用 Aster 的严格编译警告与 `-Werror`，作为独立静态库 `aster_miniz` 构建
- 仅使用内存 API（`mz_zip_reader_init_mem` / `mz_zip_writer_init_heap`），禁用 stdio；无任何网络 API

## 许可证合规

| 层级 | 许可 | 与上游兼容性 |
|---|---|---|
| 核心库 `libaster`（含 `aster_miniz` 链接） | MPL-2.0 | MIT 与 MPL-2.0 兼容，仅需保留上游版权与许可声明 |
| 应用层 | Apache-2.0 | MIT 兼容 |

## 明确排除的依赖

| 依赖 | 排除理由 |
|---|---|
| Qt Network / libcurl | 违反 P1「离线是构建产物」 |
| HyperFormula 4.x | 2026-12-02 起转为专有许可，击穿全开源底线 |
| Aspose / Spire | 商业授权，与全开源冲突 |
| 系统动态链接 zlib / libzip | 三平台版本不一致，且不满足 vendored 出口准则 |
