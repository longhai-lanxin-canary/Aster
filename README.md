# Aster Office

**全离线、开源、跨平台的办公套件** —— 对标 WPS / Microsoft Office，但一行网络代码都不需要。

Aster 以 C++20 自研文档内核为基础，Qt 6.12 LTS 为桌面外壳，Windows / macOS / Linux 三平台共用同一套排版与文档模型。目标是让「同一份文档在任何电脑上都是同一页数、同一像素」，并且断网、内网、涉密环境下可完整使用。

> **当前状态：Phase 1 前置实验 · UDM v1 docx 导入/编辑骨架**
> 仓库已建立六层架构的 C++20 模块骨架、OPC/ZIP 真实容器读写（vendored miniz 2.2.0）、
> 基于**字节跨度锚定（span anchoring）**的 docx 保守导入器与**局部重序列化编辑器**：
> 段落、表格（行 / 单元格 / 合并属性）、`w:sectPr` 节属性与**页眉页脚部件内容**按白名单建模进 UDM，
> 通过 `(para-index, run-index)` 复合锚点把每次 UDM 变更映射为最小字节补丁：
> 改文本、改 Run 样式、新增/删除 Run，其余所有 span 与 OPC 部件逐字节写回；
> span anchoring 已泛化为**多部件**，Preserve Bag 的字节覆盖口径覆盖**整包**。
> 排版分页、OOXML 全量编解码（修订/批注/嵌套表格等建模）与 Qt 界面尚处于接口/最小实现阶段，**不可用于日常文档编辑**。
> 路线采用「出口准则制」，不绑定日历工期；详见 [docs/roadmap.md](docs/roadmap.md)。

## 三项不可动摇的原则

| 原则 | 含义 | 落地机制 |
|---|---|---|
| **P1 · 离线是构建产物，而非承诺** | 网络能力在编译期就不存在 | 移除 Qt Network 依赖、链接期符号扫描、CI 在 `unshare -n` 下运行、运行时 socket 断言 |
| **P2 · 保真度可度量** | 兼容性不靠感觉，靠数字 | 真实 Word（COM 自动化）逐页像素 diff < 0.05% + LibreOffice 独立裁判 + 外部语料库 + 公开 Fidelity Matrix |
| **P3 · 引擎可嵌入，而非仅可运行** | 引擎以库形态交付 | `libaster` 静态/动态库 + `asterc` 无头 CLI + 稳定 C ABI；排版/渲染/公式可在无 GUI 环境下调用 |

## 架构概览

```
┌──────────────────────────────────────────────────────────────┐
│ L5  应用外壳     Shell · Writer · Calc · Impress · Plugin     │  Qt 6.12 LTS
├──────────────────────────────────────────────────────────────┤
│ L4  交互编辑     EditEngine · IME · Command · UndoStack       │
├──────────────────────────────────────────────────────────────┤
│ L3  排版渲染     DisplayList · Measure → Break → Paginate     │  HarfBuzz / ICU / FreeType
├──────────────────────────────────────────────────────────────┤
│ L2  文档语义     UDM（统一文档模型）· Style · Sheet · Slide    │
├──────────────────────────────────────────────────────────────┤
│ L1  平台基础     base · font · storage · platform_impl        │
└──────────────────────────────────────────────────────────────┘
        ↕  格式适配层：OOXML / ODF / RTF / PDF / Legacy
              Preserve Bag 三态保真（Modelled / Preserved / Dropped）
```

依赖方向严格单向：上层依赖下层，下层绝不反向依赖上层。格式适配层通过 L2 的纯数据接口工作，可整体替换为 Rust 实现而不触动 UI 与排版。

## 快速开始

### 依赖

| 组件 | 最低版本 | 说明 |
|---|---|---|
| CMake | 3.20 | 构建系统 |
| C++ 编译器 | GCC 13 / Clang 18 / MSVC 2022 | 需完整 C++20 支持 |
| Ninja（可选） | 1.11 | 推荐生成器 |
| Qt6（可选） | 6.8+，目标 6.12 LTS | 仅构建桌面 UI 时需要；核心库与 CLI 零 Qt 依赖 |

### 构建核心库与无头 CLI（无需 Qt）

```bash
cmake -S . -B build -G Ninja \
  -DASTER_BUILD_UI=OFF \
  -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
./build/tools/asterc/asterc --version
./build/tools/asterc/asterc offline-check
./build/tools/asterc/asterc opc-inspect sample.docx
./build/tools/asterc/asterc opc-roundtrip sample.docx sample.roundtrip.docx
./build/tools/asterc/asterc docx-import sample.docx
./build/tools/asterc/asterc docx-roundtrip sample.docx sample.roundtrip.docx
./build/tools/asterc/asterc docx-set-text sample.docx 0 "新文本" sample.edited.docx
./build/tools/asterc/asterc docx-insert-run sample.docx 0 1 "插入 Run" sample.ins.docx
./build/tools/asterc/asterc docx-set-run-style sample.ins.docx 0 1 fo:i true sample.style.docx
./build/tools/asterc/asterc docx-erase-run sample.style.docx 0 0 sample.final.docx
```

| 命令 | 作用 |
|---|---|
| `opc-inspect` | 解包列出部件与 FNV-1a 校验和 |
| `opc-roundtrip` | 解包 → 重打包 → 再解包，逐部件字节级校验（容器层） |
| `docx-import` | 解析 `w:body` 顶层元素，保守建模进 UDM，其余原样入 Preserve Bag，报告三态统计（含表格/行/单元格/节）、节引用解析与**整包**字节覆盖率 |
| `docx-roundtrip` | 导入 → clean 导出 → 逐部件校验，验证 `document.xml` 字节级等价 |
| `docx-set-text` | 按文档顺序修改第 N 个 Modelled 段落文本（**含表格单元格与页眉页脚内段落**） |
| `docx-insert-run` / `docx-erase-run` | 在段落指定位置插入 / 删除 Run（结构性编辑） |
| `docx-set-run-style` | 修改 Run 样式属性（`fo:b` / `fo:i` / `fo:u` / `fo:font-size` / `fo:font-family`） |

`docx-import` 采用「先完整校验、再整体建模」：`w:p`、`w:tbl`、`w:sectPr` 的全部后代必须落在 v1 白名单内，才分别建模为 `Paragraph → Run`、`Table → TableRow → TableCell → Paragraph` 与 `Section`（页面尺寸/边距/分栏/页眉页脚引用等属性写入 PropertyBag）；任一未知后代（如 `w:tblPrEx`、嵌套表格、`w:pgBorders`、字段、内容控件、绘图）会导致**整个顶层元素**降级为只读 `Preserved` 并保留原始字节。

节属性中的 `w:headerReference` / `w:footerReference` 会经 `word/_rels/document.xml.rels` 解析成实际 OPC 部件名并校验存在性。**span anchoring 是多部件的**：被引用且含 `w:hdr` / `w:ftr` 根容器的部件，会在 UDM 中生成 `HeaderFooter` 子树并按自身字节偏移建立 span；这些 span 的 Preserve Bag 键为 `<part-name>#span-NNNN`，`verify_preserved()` 按 `#` 前缀定位部件。未被引用或无法建模的部件仍登记为 `<name>#whole` 不透明锚点。`Dropped` 恒为 0，三层加起来覆盖**整包 100% 解压字节**。

编辑时仅目标 span 被标记为脏（表格内编辑对应整个 `w:tbl` span；页眉内编辑对应 `word/header1.xml` 的 span）。导入器为每个 Run 写入 `(xml:para-index, xml:run-index)` 复合锚点；`DocxEditor` 每次变更都基于原始 span 字节与当前 UDM 子树**重新生成完整补丁列表**（替换 `<w:t>` 文本区间、替换/插入 `w:rPr` 属性元素、插入或删除 `<w:r>` 字节），再校验补丁互不重叠且输出 XML 合法。`w:pPr`、`w:tcPr`、表格/节属性、空白、注释、命名空间与**其余所有 OPC 部件**逐字节保留；CLI 会核验「只有脏 span 所属部件发生变化」，幂等编辑允许脏部件无字节变化。不支持的样式键或操作返回 `UnsupportedFormat` / `PreservedOnly` 并完整回滚 UDM，绝不静默输出损坏文档。批量真实语料验证见 [tools/compatcheck](tools/compatcheck/README.md)。

### 构建含 Qt 桌面的完整工程

```bash
cmake -S . -B build-ui -G Ninja \
  -DASTER_BUILD_UI=ON \
  -DCMAKE_PREFIX_PATH=/path/to/Qt/6.12/gcc_64
cmake --build build-ui
ctest --test-dir build-ui --output-on-failure
```

也可用 CMake Presets：`cmake --preset dev` / `cmake --build --preset dev` / `ctest --preset dev`。

## 模块一览

| 目录 | 层级 | 目标 | 职责 |
|---|---|---|---|
| `src/base` | L1 | `aster_base` | 定长类型、`Result<T,E>`、日志、存储抽象 |
| `src/font` | L1 | `aster_font` | 跨平台统一字体栈抽象（HarfBuzz / ICU / FreeType） |
| `src/layout` | L3 | `aster_layout` | 度量与三段式排版接口、L0–L4 缓存 |
| `src/model` | L2 | `aster_model` | UDM 文档树、PropertyBag、Document |
| `src/formula` | L2 | `aster_formula` | Excel 行为语义公式引擎接口 |
| `src/render` | L3 | `aster_render` | 显示列表（屏幕 / 打印 / PDF 单一绘制指令源） |
| `src/format` | 适配层 | `aster_format` | Preserve Bag 三态保真、OPC 容器、XML 跨度扫描、docx 导入/导出/局部编辑、节属性与关系解析 |
| `src/edit` | L4 | `aster_edit` | 命令模式与撤销/重做栈 |
| `src/app` | L5 | `aster_shell` | Qt 6 桌面外壳（可选构建） |
| `src/platform_impl` | L1 | `aster_platform` | 离线约束守卫与三平台唯一实现处 |
| `tools/asterc` | 工具 | `asterc` | 无头 CLI，格式转换 / 批量处理 / CI 集成 |

## 关键设计决策

- **统一文档模型（UDM）**：跨应用粘贴、撤销、查找、无障碍只实现一次
- **跨平台统一字体栈**：统一走 HarfBuzz + ICU + FreeType，不使用 DirectWrite / CoreText，避免同一文档在 Win 是 12 页、mac 是 13 页
- **Preserve Bag 三态保真**：能建模的才可编辑，不能建模的原样字节写回，绝不静默丢弃
- **公式引擎对齐 Excel 行为而非数学语义**：1900 日期系统、15 位有效数字、空白三态、错误传播
- **排版三段式**：Measure → Break（Knuth-Plass）→ Paginate（约束满足），配 L0–L4 五级缓存
- **Widgets 为主 + Quick 为辅**：单渲染管线保证屏幕、打印、PDF 三处一致

完整论证见 [docs/architecture](docs/architecture/) 与 [docs/adr](docs/adr/)。

## 路线图

采用**出口准则制**（Exit Criteria）：每一阶段必须在客观指标达标后才进入下一阶段，不按日历强行推进。

| 阶段 | 出口准则（摘要） |
|---|---|
| M0 · 地基 | 核心库可构建、离线守卫生效、CI 通过（**当前阶段**） |
| M1 · 保真证伪 | 100 份真实 Word 文档往返，`document.xml` 字节级等价率 > 95%（验证工具：[tools/compatcheck](tools/compatcheck/README.md)，导入器已就位，**真实语料尚待提供**） |
| M2 · Writer MVP | 编辑 / 保存 / 打印闭环，兼容 80% 常见排版特性 |
| M3 · Calc & Impress | 表格公式与演示文稿达到可用 |
| M4 · 兼容追平 | 四层防线全绿，Fidelity Matrix 公开 |
| M5 · 生态 | 插件 ABI、本地扩展、社区治理 |

详见 [docs/roadmap.md](docs/roadmap.md)。

## 许可证

按架构方案的分层许可策略：

| 部分 | 许可 |
|---|---|
| 核心库 `libaster` 与格式适配层 | [MPL-2.0](LICENSE) |
| 应用层（Shell / Writer / Calc / Impress UI） | [Apache-2.0](LICENSE-APACHE-2.0) |
| 文档与兼容矩阵 | [CC-BY-4.0](docs/LICENSE-CC-BY-4.0.txt) |

## 参与贡献

见 [CONTRIBUTING.md](CONTRIBUTING.md) 与 [CODE_OF_CONDUCT.md](CODE_OF_CONDUCT.md)。安全相关问题请按 [SECURITY.md](SECURITY.md) 私下报告。
