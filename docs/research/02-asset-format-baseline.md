# 阶段 02：WYD 7.69 客户端资产与配置表格式基准

**基线目录：** `v769ClientRelease/`（与 `ItemListConverter/`、`Servidor/Data/Common/` 对照）
**验证日期：** 2026-12-11
**关联计划：** `docs/superpowers/plans/2026-12-11-openwyd-wydm-roadmap.md`

---

## 1. 全量资产分布（`v769ClientRelease/`）

全量递归统计：**8,547 个文件**，总物理体积 **566.08 MB**（`audit_client_assets.py` 含生成/虚拟流项共 8,560 项、610,364,778 字节）。

### 1.1 Top 25 扩展名数量与体积分布
| 排名 | 扩展名 | 文件数 | 体积 (MB) | 主要用途 |
| ---: | --- | ---: | ---: | --- |
| 1 | `.wys` | 3,006 | 194.28 | 加密/改头 DDS 压缩纹理（`WS10` -> DXT1/DXT3） |
| 2 | `.msa` | 1,778 | 40.10 | 静态 3D 网格（场景建筑/物件/无蒙皮模型） |
| 3 | `.msh` | 1,665 | 44.04 | 蒙皮 3D 网格（角色、装备、怪物、坐骑） |
| 4 | `.ani` | 815 | 37.84 | 骨骼关键帧动画矩阵表（`float4x4`） |
| 5 | `.wav` | 350 | 36.32 | 音效文件（`Sound/`） |
| 6 | `.wyt` | 263 | 69.50 | 带头 TGA 未压缩 UI/特效纹理（`WT10` -> TGA） |
| 7 | `.dat` | 134 | 24.39 | 场景物件布局（`Env/*.dat`）、高度/属性/小地图数据 |
| 8 | `.trn` | 113 | 5.30 | 地表地形分块数据（`Env/*.trn`） |
| 9 | `.txt` | 107 | 0.61 | 索引目录（`MeshList.txt`、`BoneAni4.txt`、`Lang/` 文本等） |
| 10 | `.bin` | 105 | 9.18 | 核心数值表、UI 布局、Shader 字节码、纹理索引 |
| 11 | `.bon` | 87 | 18.71 | 骨骼父子层级定义（`Mesh/*.bon`） |
| 12 | `.pane` | 58 | 0.24 | UI 面板/提示框配置（`UI/Panel/`） |
| 13 | `.mp3` | 13 | 29.89 | 背景音乐（`music/`） |
| 14 | `.dll` | 8 | 36.59 | Windows 遗留动态库（含 Adobe AIR / DirectX，WASM 排除） |
| 15 | `.exe` | 5 | 7.10 | Windows 遗留可执行程序（`WYD.exe` 等，WASM 排除） |
| 16 | `.map` | 4 | 0.20 | 遗留地图数据 |
| 17 | `.ini` | 3 | 0.00 | 配置文件（`Graphics.ini`、`Music.ini` 等） |
| 18 | `<none>` | 3 | 0.00 | 无扩展名辅助文件 |
| 19 | `.sys` | 3 | 0.09 | 遗留驱动/系统文件（WASM 排除） |
| 20 | `.cur` | 3 | 0.00 | Windows 光标资源 |
| 21 | `.ttf` | 3 | 6.53 | TrueType 字体文件 |
| 22 | `.wyp` | 3 | 1.03 | 遗留打包/地形资源 |
| 23 | `.json` | 2 | 0.00 | 配置 JSON（`config_settings.json` 等） |
| 24 | `.vxd` | 2 | 0.03 | Windows 9x 遗留驱动（WASM 排除） |
| 25 | `.vch` | 2 | 1.73 | 遗留音频/语音资源 |

> 其余长尾扩展名：`.mshb` (2, 0.04 MB)、`.xml` (2, 0.01 MB)、`.guimat` (2, 0.04 MB)、`.swf` (1, 0.47 MB)、`.bmp` (1, 0.63 MB)。路径大小写不敏感索引是 Linux/Web 运行前提（详见 `docs/asset-inventory.md`）。

---

## 2. 五大类核心资产二进制格式规格

### 2.1 3D 网格与骨骼动画（`.msh` / `.bon` / `.msa` / `.ani` / `skeltonmt.msa`）

| 格式 | 源码依据 | 头部 / 字节布局（Little-Endian） | 实测样本校验 |
| --- | --- | --- | --- |
| `.msh`（蒙皮网格） | `webclient/app/src/wydMeshParser.js`、`Projects/TMProject/CMesh.cpp` | **32B 头**（8 × `uint32`）：`parentId`、`meshId`、`fvf`、`vertexSize`、`faceInfluence`、`paletteCount`、`vertexCount`、`indexCount`；紧随 `paletteCount × 64B` 骨骼绑定矩阵（`float4x4`）+ `paletteCount × 4B` `boneNames` + `vertexCount × vertexSize` 顶点（`pos[3]` + `weights[0..3]` + `blendIndices[4]` + `normal[3]` + `uv[2]`，V 轴翻转 `1 - v`）+ `indexCount × 2B` `uint16` 索引 | `Mesh/CP010102.msh`（32,944 B）：头 `00000000 24000000 16110000 24000000`（`fvf=0x1116`, `vertexSize=36`, `vertexCount=734`, `indexCount=3210`） |
| `.bon`（骨骼树） | `webclient/app/src/wydBonParser.js` | 无文件头；文件长度为 8 的倍数，每 8B 一对 `(int32 parentId, uint32 boneId)`，`parentId < 0` 表示根节点 | `Mesh/ch01.bon`（376 B = 47 根骨骼）：首对 `ffffffff 00000000`（`parent=-1, bone=0`），次对 `(0, 1)` |
| `.ani`（骨骼动画） | `webclient/app/src/wydAniParser.js`、`MeshManager.cpp` | **8B 头**：`uint32 tickCount`（`numAniTick`）+ `uint32 bonesPerFrame`（`numAniFrame`）；紧随 `tickCount × bonesPerFrame × 64B` 的 `float4x4` 变换矩阵；通过 `Mesh/BoneAni4.txt` + `Mesh/ValidIndex.bin`（`100 × 186` `int32` 表）索引 `<basePath><(nI+1):04d>.ani` | `Mesh/ch010101.ani`（48,136 B）：头 `10000000 2f000000`（`16 ticks × 47 bones × 64B + 8B = 48,136 B` 精确吻合） |
| `.msa`（静态网格，含 `skeltonmt.msa`） | `webclient/app/src/wydMsaParser.js` | **12B 头**：`uint32 fvf`、`uint32 vertexStride`、`uint32 attributeCount`（`1..64`）；紧随 `attributeCount × 20B` `D3DXATTRIBUTERANGE`（`attribId, faceStart, faceCount, vertexStart, vertexCount`）+ `attributeCount × 11B` 定长 ASCII 纹理引用 + `uint32 indexBufferSize` + `uint16[]` 索引 + `uint32 vertexBufferSize` + 顶点流（常见 `fvf=274/stride=32`、`fvf=322/stride=24`、`fvf=18/stride=24`） | `Mesh/skeltonmt.msa`（9,639 B）：头 `12010000 20000000 01000000`（`fvf=274`, `stride=32`, `attrCount=1`） |

### 2.2 纹理与特效（`.wyt` / `.wys` / `Effect/` / `shader/`）

| 格式 | 源码依据 | 魔数与解码规则 | 实测样本校验 |
| --- | --- | --- | --- |
| `.wyt`（UI/未压缩纹理） | `webclient/app/src/wydTextureDecoder.js`（`decodeWytBuffer`） | 4B 魔数 **`WT10`**（`57 54 31 30`）+ 标准无压缩 TGA（`imageType=2`, `pixelDepth=24/32`, BGR(A) -> RGBA） | `NUI/ExpLamp.wyt`（393,246 B）：首 4B `57543130`（`WT10`），去 4B 后为标准 TGA |
| `.wys`（3D/压缩纹理） | `webclient/app/src/wydTextureDecoder.js`（`decodeWysBuffer`） | 4B 魔数 **`WS10`**（`57 53 31 30`）；丢弃第 1 字节后将前 3 字节改写为 `"DDS"`，并修正偏移 `[84..87]` 的 FourCC（原字节 `0x32` -> `DXT1`，其余 -> `DXT3`），还原为标准 128B+ DDS 文件 | `Effect/ArrowShade.wys`（1,489 B）：首 4B `57533130`（`WS10`） |
| `Effect/`（特效目录） | `docs/asset-inventory.md` | 共 533 个文件（约 18 MB），由 `.wys`、`.msa` 与 `EffectTextureList.bin` 组成 | `Effect/ArrowShade.wys` 等 |
| `shader/`（DX9 预编译着色器） | `Projects/TMProject/RenderDevice.cpp`、`TMPaths.h` | 共 18 个 `.bin`（`skinmesh1..8.bin`、`vseffect1..4.bin`、`pseffect1..6.bin`）；DX9 字节码签名 **`0xFFFE0101`**（`0101feff` = `vs_1_1`）与 **`0xFFFF0101`**（`0101ffff` = `ps_1_1`）；WebGL2 端由 `win32_emscripten_stubs.cpp` 转为 GLSL 着色器 | `shader/skinmesh1.bin`（468 B, `0101feff...`）；`shader/pseffect1.bin`（112 B, `0101ffff...`） |

### 2.3 地图与环境（`HeightMap.dat` / `AttributeMap.dat` / `minimap.dat` / `Env/` / `object.bin`）

| 资产 | 源码依据 | 布局与规格 | 实测体积与特征 |
| --- | --- | --- | --- |
| `HeightMap.dat` | `Projects/TMProject/`、`Servidor/` | 原始 `4096 × 4096` 单字节地表高度栅格（`16,777,216 B`） | `16,777,216 B`（`4096^2 × 1 B` 精确匹配） |
| `AttributeMap.dat` | `Projects/TMProject/`、`Servidor/` | `1024 × 1024` 单字节地图属性位图（安全区/阻挡/PK/城战等，每格覆盖 4×4 世界坐标） | `1,048,576 B`（`1024^2 × 1 B` 精确匹配） |
| `minimap.dat` | 客户端小地图配置 | 纯 ASCII 制表符分隔坐标/标注表（如 `2116\t2150\t1\t-40\t...`） | `3,935 B`（`3231313609...`） |
| `Env/*.trn`（地形块） | `TMGround::LoadTileMap`、`docs/asset-inventory.md` | 变长头：`uint8 nameLen` + `char[nameLen]` + `uint8 posX` + `uint8 posY`；载荷：`4096 × 12B` `FileTileInfo`（`int8 cHeight`, `uint8 byTileIndex/Coord/BackTileIndex/BackTileCoord`, 3B pad, `uint32 dwColor`） | `Env/Character.trn`（49,160 B = `1+5+2 + 4096×12` 精确吻合） |
| `Env/*.dat`（静态物件） | `TMObjectContainer::Load` | 定长 28B 基础记录 `ObjectFileItem`（`uint32 dwObjType`, `float x,y,height,angle`, `int32 textureSetIndex, maskIndex`），特定特效类型附带 8B 扩展（`float scaleH, scaleV`） | `Env/` 目录共 537 个文件（约 15 MB） |
| `object.bin` | 客户端物件注册表 | 4B 校验/头 + `524,288 B` 物件元数据表 | `524,292 B`（`4 + 524,288`） |

### 2.4 核心数值表与 `ItemListConverter` 一致性核对

| 数值表 | 客户端体积 | 服务端体积 | 混淆/编码与结构布局 | 一致性核对结论 |
| --- | ---: | ---: | --- | --- |
| `ItemList.bin` | `1,066,004 B` | `910,004 B`（`Servidor/Data/Common/ItemList.bin`） | **逐字节 `XOR 0x5A`**（文件头可见 `5a5a5a5a...`）；尾部 4B 校验和。客户端 `STRUCT_ITEMLIST` 经 `Projects/TMProject/Basedef.h:274` `static_assert` 锁定为 **164 B × 6,500 = 1,066,000 B + 4 B**（含 `//add in v769.2` 的 `UnkNewValues[4]` 及 `UNK_1..4/mType/mData`）；服务端 `Servidor/Source/Code/Basedef.h:1318` 为 **140 B × 6,500 = 910,000 B + 4 B**（相差 24 B/条）。 | `ItemListConverter/ItemList.bin` 与 `v769ClientRelease/ItemList.bin` **SHA-256 完全一致**（`8b2407f9...`），与 `ItemListConverter/ItemList.csv`（3,917 行，引用 `ItemEffect.h` 的 `EF_*` 常量）配套；服务端 `ItemList.bin`（`dd0ebd02...`）使用 140B 紧凑结构，**不可直接互换复制**。 |
| `MountData.bin` | `27,204 B` | — | **逐字节 `XOR 0x5A`**（`4 B` 校验 + `27,200 B` 载荷），配套 `ItemListConverter/MountData.csv`（54 行坐骑配置）。 | `ItemListConverter/MountData.bin` 与 `v769ClientRelease/MountData.bin` **SHA-256 完全一致**（`ba2af430...`）。 |
| `SkillData.bin` | `25,796 B` | `SkillData.csv`（文本） | **逐字节 `XOR 0x5A`**（`425a5a5a...` -> 首 `int32` = `0x18` = 24）；`25,792 B + 4 B` 校验（248 条技能 × 104 B `STRUCT_SPELL`）。 | 客户端以二进制 `SkillData.bin` 加载，服务端加载 `SkillData.csv`。 |
| `Itemname.bin` | `214,880 B` | — | 物品 ID + 移位/混淆名称字符串映射表（与 `ItemListConverter/Itemname.bin` 一致）。 | 用于多语言道具名称展示。 |
| `extraitem.bin` | `110,390 B` | — | 未加密二进制记录（首条含 `Legend_Berial`），配套 `ItemListConverter/ExtraItem.csv`（664 行）。 | 与 `ItemListConverter/extraitem.bin` 体积完全一致（110,390 B）。 |
| `MissionItens.bin` | `272,800 B` | — | 固定结构体数组（任务物品配置）。 | 客户端目录存在，基线体积 272,800 B。 |
| `Mixlist.bin` | `272,800 B` | — | 固定结构体数组（合成/精炼配方列表）。 | 客户端目录存在，基线体积 272,800 B。 |

### 2.5 界面与本地化（`UI/` / `NUI/` / `Lang/` / `Lang.txt` / `serverlist.bin`）

| 资产 | 规格与实测特征 |
| --- | --- |
| `UI/`（423 文件，约 85 MB） | 包含场景二进制布局（`SelServerScene2.bin` 1,352 B、`SelCharScene2.bin`、`FieldScene2.bin`）、纹理索引（`UITextureListN.bin` 270,336 B，以明文路径 `UI\\cursor.wyt` 起始）、字符串表（`strdef.bin` 256,004 B）及 58 个 `.pane` 面板配置（`UI/Panel/`）。 |
| `NUI/`（12 文件） | 新版/扩展界面 `.wyt` 纹理集（`ExpLamp.wyt`、`ServerList.wyt`、`arena.wyt`、`ccmode.wyt` 等）。 |
| `Lang.txt` 与 `Lang/`（65 文件） | `Lang.txt` 为 1 字节 ASCII（当前值为 `'0'` = `0x30`），用于选择语言子目录；`Lang/EN/` 等子目录包含 `Itemname.bin`、`EffectString.txt`、`QuestContents.txt`、`PotalPos.txt`、`Mixhelp.dat` 等本地化资源。 |
| `serverlist.bin`（7,040 B） | 混淆编码的服务器组/区服名称与连接地址列表，供选服场景（`TMSelectServerScene`）读取。 |

---

## 3. 对 Phase 02 后续对比工具（Task 6）的输入约束

1. **魔数识别重点**：`.wys`（`WS10`）、`.wyt`（`WT10`）、DX9 Shader（`0101feff` / `0101ffff`）、`XOR 0x5A` 数值表（`ItemList.bin`/`SkillData.bin`/`MountData.bin`）、以及 `.msh`/`.bon`/`.ani`/`.msa`/`.trn` 的 Little-Endian 结构头。
2. **与 WYD M 对比的关键判别点**：若合法获取的 WYD M PC/移动端客户端采用 Unity（`.assets` / AssetBundle / `.bundle` / `global-metadata.dat` / `il2cpp`）或 Unreal（`.pak` / `.uasset`），或修改了 `WS10`/`WT10`/`XOR 0x5A` 头字节，自动化对比工具应能直接从扩展名集合与首 16 字节魔数分布给出“引擎重构 vs 原生格式演进”的明确结论。

---

## 4. 自动化资产格式对比工具与 WYD M 对照报告（Task 6）

### 4.1 对比工具与自检验证
- 工具源码：`tools/research/compare_asset_formats.py`（零第三方依赖，只读递归扫描、16B 魔数采样、4B 前缀比对、均体积比例、空文件显式列出，输出 `identical_format` / `extended_format` / `diverged_format` / `new_in_target`）。
- 单元测试：`tools/research/test_compare_asset_formats.py`（`python3 -m unittest discover -s tools/research -p 'test_*.py' -v` -> **7/7 通过**，覆盖主前缀+重叠率防误判、体积扩展/缩减、大小写冲突检测、0 字节文件与 CLI 错误码）。
- 真实 8,500+ 文件全量树自检（`OpenWyd/v769ClientRelease` vs `~/workspace/wyd-research/TMProject2GlobalClient/v769ClientRelease`）：
  - `baseline_file_count = 8,547`（`593,575,849 B`），`target_file_count = 8,546`（`644,295,358 B`）
  - `shared_extension_count = 34`，`baseline_only = []`，`target_only = []`，`shared_relative_path_count = 8,546`
  - 显式识别 2 个历史 0 字节文件且未崩溃：`UI/Jewelhandiwork.txt`、`UI/SelCharScene2fix.bin`。

### 4.2 WYD M vs 7.69 资产格式对照状态（待输入合法 WYD M 客户端）
> **当前状态：待执行（Blocked on External Input）** — 本机尚未提供合法获取的 WYD M 官方 Windows 或 Android 客户端解包目录，严禁凭空猜测二进制魔数或表结构。

就绪后执行以下单条命令即可生成机器可读对照报告并回填下表：
```bash
python3 tools/research/compare_asset_formats.py \
  --baseline-dir v769ClientRelease \
  --target-dir /path/to/legal-wydm-client \
  --output-json /tmp/wydm-vs-769-assets.json
```

| 资产域 | 7.69 基线特征 | WYD M 实测特征 | 判定分类（`identical` / `extended` / `diverged` / `new_in_target`） | 工程复用结论 |
| --- | --- | --- | --- | --- |
| 地图（`HeightMap`/`AttributeMap`/`.trn`） | 4096²/1024² + 49,160B `.trn` | *待实测* | *待判定* | *待回填* |
| 3D 模型与骨骼（`.msh`/`.msa`/`.bon`/`.ani`） | 32B/12B/8B Little-Endian 头 | *待实测* | *待判定* | *待回填* |
| 纹理与特效（`.wys`/`.wyt`/`shader/*.bin`） | `WS10`/`WT10`/DX9 `vs_1_1`/`ps_1_1` | *待实测* | *待判定* | *待回填* |
| 核心数值表（`ItemList`/`SkillData`/`MountData`） | `XOR 0x5A` + 164B/104B 定长记录 | *待实测* | *待判定* | *待回填* |
| 界面与本地化（`UI/`/`NUI/`/`Lang/`） | `.bin`/`.pane`/`Lang.txt` | *待实测* | *待判定* | *待回填* |
