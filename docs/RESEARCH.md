# 《LEFT ALIVE》技术调研报告

> 调研目标目录：`E:\SteamLibrary\steamapps\common\LEFT ALIVE`（Steam PC 版，构建时间戳 `1554914859` ≈ 2019-04-10，对应 v1.0.3.0）

---

## 1. 引擎、运行时与保护机制

| 项目 | 实测结果 | 对 Mod 架构的影响 |
| :--- | :--- | :--- |
| **游戏引擎** | Silicon Studio **OROCHI 4** + **Mizuchi**（D3D11） | 使用 `GxArchiveFile` / `GDAT` 归档与 `dt2` 二进制表 |
| **渲染 API** | Direct3D 11（`d3d11.dll` + `d3dcompiler_47.dll`） | 可通过 Present Hook 渲染原生 **ImGui** 游戏模式界面 |
| **脚本引擎** | **LuaJIT 2.0.4**（内置于 `LEFTALIVE.exe`） | 关卡逻辑高度脚本化，支持直接用 Lua 编排战斗模式 |
| **可执行文件** | `game\bin\win\LEFTALIVE.exe`（358.65 MB，x64） | 包含 **Denuvo**（`.idata` 节 337.90 MB RWX；`.link` 前 9 MB 约 90% 为 `0xCC` 并在运行时解密/虚拟化） |
| **只读符号与 RTTI** | `.xcode`（4.56 MB）与 `.tls`（1.02 MB）在磁盘上**完全可读** | 可直接获取 28,241 条字符串、1,143 条 `asset/` 路径、228 个 Lua API 名称与完整 C++ RTTI 类名 |
| **外部 DLL 导入** | `version.dll`、`dinput8.dll`、`winmm.dll`、`XINPUT9_1_0.dll`、`d3d11.dll`、`steam_api64.dll` | 可通过 `version.dll` 或 `dinput8.dll` 代理无缝注入运行时 Mod 插件（与 Cheat Engine 等存量工具一样可与 Denuvo 共存） |

### 关键结论：为什么不能静态改 EXE，而应采用“数据/脚本覆写 + 运行时插件”
- 由于 Denuvo 的完整性校验与 `.link` 代码虚拟化，**静态二进制打补丁（Patch EXE）不可取**。
- 相反，游戏的**数据归档（`GxArchivedFile*.dat`）不受 Denuvo 签名校验**，且游戏自身通过 **LuaJIT 2.0.4** 驱动任务事件、刷怪、机甲生成与上下机甲，同时通过标准 Win32 DLL（`version.dll` / `dinput8.dll`）和 D3D11 接口与系统交互。因此最稳健、可维护性最高的路线是：
  1. **离线工具链**：解析/重打包 `GDAT`、`dt2`、LuaJIT 2.0.4；
  2. **运行时 C++ 插件**：负责无侵入 VFS 文件重定向（`mods/` 目录覆盖原版资源）、LuaJIT 桥接、关卡启动切换与 D3D11 ImGui 模式选单；
  3. **Lua + `dt2` 内容层**：实现自由战斗模式的机甲配置、地图复用与波次战斗逻辑。

---

## 2. 资源归档系统（`GxArchivedFile*.dat`）

游戏目录 `game\resource\masterWin64\` 下共有 26 个 `.dat` 文件（总计约 20 GB）：

| 文件范围 | 数量 | 总大小 | 格式 | 实际用途 |
| :--- | :---: | :---: | :--- | :--- |
| `GxArchivedFile000.dat` | 1 | 5,774 MB | `GDAT`（46,245 项） | 核心基础资源（模型、贴图、着色器、表、脚本） |
| `GxArchivedFile001.dat` | 1 | 6,530 MB | `GDAT`（11,316 项） | 高清贴图包（全部为 `tex\0`） |
| `GxArchivedFile002.dat` | 1 | 4,449 MB | `GDAT`（5,570 项） | 模型、骨骼、动作、导航网格等 |
| `GxArchivedFile003.dat` | 1 | 1,881 MB | `GDAT`（8,231 项） | 关卡/任务包、脚本、数据表与补丁资源 |
| `GxArchivedFile004.dat` | 1 | **5.32 MB** | `GDAT`（1,852 项） | **最新补丁覆盖包**（Patch Archive）：覆盖 `000~003` 中的同哈希文件！ |
| `GxArchivedFile100~120.dat` | 21 | ~1,348 MB | ASF/WMV（`30 26 B2 75 ...`） | 过场 CG 视频（可执行文件中格式串 `GxArchivedFile1%02d.dat`） |

此外，`game\resource\finalizedWin64\` 和 `original\` 下存在大量散落音效文件（5,705 个 `.sab`、77 个 `.mab`、26 个 `.mss`）及 Mizuchi 着色器包（`.si_shader_pkg`）。

### 2.1 `GDAT` 二进制结构（已实测验证）

```text
Offset 0x00: char[4]  magic = "GDAT"
Offset 0x04: uint32   file_count
Offset 0x08: Entry[file_count]  (每项 20 字节)
    +0x00: uint32  h1      // 文件路径（不含扩展名）的 32-bit 哈希
    +0x04: uint32  h2      // 文件扩展名/资源类型的 32-bit 哈希
    +0x08: uint64  offset  // 数据在 .dat 内的绝对偏移
    +0x10: uint32  size    // 数据字节长度
紧接索引表之后: uint32[file_count]  // 在 004.dat 中全为 0（运行时缓存/状态保留槽位）
其后: 各条目原始数据体
```

### 2.2 已识别的核心类型哈希（`h2`）

| `h2` 哈希 | 对应魔数 / 内容 | 说明 |
| :--- | :--- | :--- |
| `0x62e4da11` | `\x1bLJ\x01` | **LuaJIT 2.0.4 编译字节码**（004.dat 中 718 个） |
| `0x7735e52e` | `--[[` / UTF-8 BOM | **明文 `.lua` 源码**（004.dat 中 676 个，Shift-JIS / UTF-8）——开发商将源码与字节码成对打包，同文件 `h1` 完全一致！ |
| `0xc9460c63` | `dt2\0` | **Orochi 二进制数据表**（CSV 编译产物，内含 `BILZ` 压缩体） |
| `0xfc397bb3` | `tex\0` | 贴图资源 |
| `0xfa61c1d7` | `mdl\0` | 模型资源 |
| `0xd91e9e65` | `hlk\0` | 骨骼/层次/动作资源 |
| `0x4755c663` | `cms\0` | 碰撞网格 |
| `0x3ce77fbd` | `spk\0` | 着色器包（内含 DXBC） |

> **已破解 `h1` 路径哈希算法（M0 实测验证 100% 命中）**：
> - `h1` 为初值 `37`（`0x25`）、乘数 `37` 的 32 位多项式滚动哈希（区分大小写、使用 `/` 路径分隔符、不含扩展名）：
>   ```python
>   h = 37
>   for b in path.encode("ascii"):
>       h = (h * 37 + b) & 0xFFFFFFFF
>   ```
> - 例如 `gdat_hash("asset/csv/equipParam") == 0x365acc30`，`gdat_hash("asset/mission/csv/missionData130/playerWapPlacementData130") == 0x1c6ab27f`，全部核心表与 22 个章节（16 主线 + 6 测试）均 100% 命中；`missionAsset%03d`、`missionUnit%03d`、`missionSound%03d` 亦均为标准 `dt2` 表。

---

## 3. 数据表格式（`dt2`）与关卡/机甲配置

### 3.1 `dt2` 二进制格式（已完全逆向）
- **外层封装**：`0x80`（128）字节 Orochi 资源头（以 `dt2\0` 开头），随后紧跟 `BILZ` 压缩块：
  - `char[4] "BILZ"`
  - `uint32_be uncompressed_size`
  - `uint32_be compressed_size`
  - `uint32_be unknown`
  - `byte[compressed_size]` 标准 ZLIB 压缩流
- **解压后表结构**：
  - `uint32 max_cols`, `uint32 num_rows`
  - `RowDesc[num_rows]`（每项 8 字节）：`uint32 data_off`、`uint8 col_cnt`、`uint24_le meta_off`
  - 每个单元格在 `meta_off + col * 2` 处存一个 `uint16 tag`：
    - 高 4 位 `dtype`：`0` = C 字符串（CP932/UTF-8），`4`/`8` = `float32`，`5` = `uint8`，`6` = `int16`，`7` = `int32`
    - 低 12 位 `rel_off`：相对于 `data_off` 的字节偏移
- 该结构极其规整，**可 100% 无损实现 `dt2 ↔ JSON/CSV` 双向转换**。

### 3.2 关键数据表发现

1. **章节与地图映射表**（`004.dat` 中 `0x0b945180`）：
   - 完整列出全部 16 个剧情章节映射：`chapter010` → `map010`，`chapter020` → `map020`，`chapter021` → `map021`，`chapter030` → `map030` … 直至 `chapter140` → `map140`、`chapter141` → `map141`。
2. **导航网格配置表**（`004.dat` 中 `0xb4ced8cf`）与导航资产：
   - **极大利好**：不仅是原版有 Wanzer 的章节，**几乎全部 16 张正式地图（`map010` ~ `map141`）以及隐藏测试地图（`map700`、`map800`、`map900`、`map901`、`map902`）都已经预烘焙了机甲专用的导航数据**（`asset/navigation/mapXXX_wap.nav` / `.cwall` / `.navpoint` / `.prgn` / `.csdt.xml`）！这意味着**跨地图复用 Wanzer 具备天然的引擎底层寻路与掩体支撑**，敌方 AI 机甲在非原版机甲地图上同样有完整的寻路网格！
3. **玩家机甲部署表 `playerWapPlacementData%03d`**（例如 `003.dat` 中 `0x1c6ab27f`、`0x43915b95`、`0x1ae3ea3b`、`0x027765fb`）：
   - 每行定义一个可生成/可驾驶的玩家 Wanzer 实例：
     - `col[0]`：玩家机甲 ID（供 `l_rideWap(id)`、`l_setEnableRideWap(id, true)`、`l_warpPlayerWap(id, point)` 使用）
     - `col[2]`：机体预设名：
       - `playerWAP` → **Volk**（新型实验机，`wap001`）
       - `playerOldWAP` → **Zenith HW2**（旧型泛用机，`wap002`）
       - `playerWAP_G` → **Zhelanie P3**（加尔莫尼亚军标准型，`wap003`）
       - `playerWAP_B` → **Zhelanie P3 战损/变体型**（`wap003_broken` 或变体）
     - `col[3]`：`groupID`（供 `l_addPlayerWapGroup(groupID)` 动态生成）
     - `col[8..11]`：四个武器槽位 ID（左手、右手、左肩、右肩，例如 `5010 / 5300 / 5200 / 5100`，`255` 表示空槽）
4. **已知 Wanzer 型号全览**：
   - 玩家原生可驾驶（有 `RIDE_WAP_MOTION_OFFSET_POS_*` 上下机动作偏移定义）：`wap001`（Volk）、`wap002`（Zenith HW2）、`wap003`（Zhelanie P3）、`wap003_broken`（残损型）。
   - Boss 专用机体：`wap004`（Svarog，具备独立行为参数 `WAP_BEHAVIOR_ID_004`、瞄准参数及音效 `wap004_anim`，作为敌人 Boss 可直接参战；若要让玩家驾驶需额外适配玩家输入与相机，列为远期 Stretch Goal）。

---

## 4. Lua 脚本系统与核心机甲 API

游戏任务事件由 `asset/mission/event/chapter%03d/%s` 下的 Lua 协程脚本驱动，共享 `asset/mission/event/common/common.lua`。C++ 层通过 `EventScriptDelegateConcreteEventScriptBase` 暴露了 **228 个 `l_*` 函数**，其中与本项目最核心的接口包括：

- **玩家机甲控制**：
  - `l_addPlayerWapGroup(groupID)` — 生成配置在 `playerWapPlacementData` 中的玩家 Wanzer
  - `l_rideWap(wapId)` — 强制玩家直接进入指定 ID 的 Wanzer 驾驶舱（支持开局即在机甲内！）
  - `l_leaveWap()` — 离开机甲
  - `l_setEnableRideWap(id, enable)` / `l_setEnableRideWapLookAll(enable)` / `l_setEnableLeavWap(enable)` — 控制能否上下机甲
  - `l_warpPlayerWap(id, pointId)` — 将玩家机甲传送到指定定位点
  - `l_killPlayerWap(...)` / `l_isRideWap()` / `l_isExistRemainingBulletsPlayerWap()` / `l_setDefectWapEquip(...)`
- **敌人波次与战斗编排**：
  - `l_addEnemyGroup(groupID)` / `l_killEnemyGroup(groupID)` / `l_addRespawnEnemyGroup(...)` / `l_delRespawnEnemyGroup(...)`
  - `l_getGroupEnemyNum(groupID)` / `l_isEnemyGroupExistenceCheck(groupID)` / `l_isEnemyDie(id)` / `l_getEnemyLife(id)` / `l_getEnemyLifeRate(id)`
  - `l_requestAiEngage(...)` / `l_requestAiMovePosition(...)` / `l_requestAiChangeDefencePos(...)` / `l_requestHeliRapeling(...)` / `l_createRequestHeli05(...)`
- **关卡流程、HUD 与调试**：
  - `l_missionStartFadeinSkip(...)` / `l_missionEnd(...)` / `l_setResult(...)` / `l_setRespawn(...)`
  - `l_addLandMark(...)` / `l_deleteLandMark(...)` / `l_setRemainingTime(...)` / `l_setUseTimeLimit(...)`
  - `l_addOrderLog(...)` / `l_addUpdateLog(...)` / `l_debugDrawString(...)` / `l_playSe(...)` / `l_requestEventBgm(...)`

---

## 5. M1 实机验证结论（2026-12-17 实测通过）

已在 Steam 正版（含 Denuvo）环境下实机运行 `version.dll` 并回收完整 `LeftAliveMod.log`，关键技术结论全部落定：

1. **Denuvo 兼容性验证通过**：`version.dll` 代理转发、`kernelbase.dll` 的 `CreateFileA/W` Hook、以及 D3D11 `Present`/`ResizeBuffers` + Dear ImGui（`F8` 开关）在正版游戏中稳定运行，无任何反篡改报错或闪退。
2. **资源归档加载路径精确确认**：游戏在初始化窗口后通过 **`CreateFileA`** 按序挂载 `../../../resource/masterWin64/GxArchivedFile000.dat` ~ `004.dat`（不自动探测 `005.dat`），而散落音效（`.sab`/`.mss`）从 `../../../resource/finalizedWin64/` 直接读取。因此通过 `Detour_CreateFileA` 将 `GxArchivedFile004.dat` 无损重定向至 `mods\GxArchivedFile004.mod.dat`，即可在不修改原版 20 GB 文件且不触碰 EXE 代码的前提下覆盖任意 `dt2` 与 Lua 脚本。
3. **全局机甲音效在标题界面即预加载**：实机日志确认 `wap001.mss` / `wap002.mss` 以及全部机甲武器音效（轨道炮、火箭筒、榴弹、加特林、导弹、打桩机等）在标题阶段已由游戏主动加载。
4. **LuaJIT 与 `.link` 保护边界明确**：主模块基址固定为 `0x140000000`，LuaJIT 2.0.4 外层封装（`panic` `0x00cbad90`、`luaJIT_BC_%s` `0x00cbc006`、`lj_cf_load` `0x00cd65c0`）在 `.link` 中可读，但其底层 `E9` 跳板指向 Denuvo 保护的 `.idata`；因此 M2/M3 优先走 **100% 免疫 Denuvo 的 `GDAT` 补丁重定向 + `dt2`/Lua 覆写路线**，避免直接改写 EXE 代码段。
