# 《LEFT ALIVE》机甲自由战斗模式 Mod 架构与实施规划

## 1. 产品设计目标（Wanzer Free Battle Mode）

核心体验：**绕过原版冗长的潜行剧情限制，提供一个独立的“机甲自由战斗模式”入口**，让玩家能够：

1. **机体与武装整备（Hangar / Loadout）**：
   - 选择驾驶机体：
     - **Volk**（`wap001` / `playerWAP`）— 高机动实验机
     - **Zenith HW2**（`wap002` / `playerOldWAP`）— 均衡泛用机
     - **Zhelanie P3**（`wap003` / `playerWAP_G`）— 重装火力机
     - **Zhelanie P3 战损/变体**（`wap003_broken` / `playerWAP_B`）
     - *（远期 Stretch Goal）* **Svarog**（`wap004`）Boss 机实验性驾驶
   - 自定义 4 个武器槽位（左手、右手、左肩、右肩）及战斗选项（弹药补给/无限弹药开关、过热调节、装甲修复倍率等）。
2. **多地图复用（Map Selector）**：
   - 首批精选适合机甲机动的宽阔城区/工厂/广场关卡地图（原版含机甲地图 + 拥有完整 `mapXXX_wap.nav` 的步行关卡地图），逐步扩展至全部 16 张主线地图及可用测试地图（`map700/800/900~902`）。
3. **可重玩的机甲战斗玩法（Combat Modes）**：
   - **波次歼灭（Wave Skirmish）**：分波次投放敌方 Wanzer、坦克、武装直升机、无人机与步兵反装甲小队，支持自定义波次强度。
   - **自由沙盒（Free Roam / Sandbox）**：自由刷怪、切换机体、随时重开或更换地图。
   - **Boss 讨伐（Boss Rush）**：直接挑战敌方精英 Wanzer 编队与 `Svarog`（`wap004`）。
4. **存档隔离**：
   - 进入机甲自由模式时自动禁用主线自动存档（`l_setAutoSaveEnable(false)` / `l_skipEventEndAutoSaveRequest(true)`），绝不破坏玩家原有剧情存档。

---

## 2. 总体技术架构

由于 `LEFTALIVE.exe` 受 Denuvo 保护而资源/脚本系统高度开放，采用 **三层解耦架构**：

```mermaid
flowchart TB
    subgraph L1["Layer 1: 离线逆向与资产构建工具链 (tools/ - Python)"]
        T1["gdat_tool.py<br/>GDAT 索引检查 / 解包 / 补丁打包"]
        T2["dt2_tool.py<br/>dt2 ↔ JSON/CSV 无损编解码"]
        T3["lua_tool.py<br/>LuaJIT 2.0.4 字节码编译 / 哈希字典"]
    end

    subgraph L2["Layer 2: 运行时 Mod 加载器与 UI (src/plugin/ - C++20 DLL Proxy)"]
        P1["Proxy DLL (version.dll / dinput8.dll)<br/>进程启动注入 + 日志系统"]
        P2["D3D11 + ImGui Overlay<br/>标题页/暂停页『机甲自由模式』选单<br/>(选机体 / 选武器 / 选地图 / 选波次)"]
        P3["VFS 覆写层 & 文件重定向<br/>将 mods/ 散文件映射到游戏资源读取"]
        P4["LuaJIT 2.0.4 桥接层<br/>Hook luaL_loadbuffer / 注册 mod_* C API<br/>向关卡脚本传递玩家选择配置"]
        P5["Stage 启动器<br/>触发 StageMission 加载指定 Chapter/Map"]
    end

    subgraph L3["Layer 3: 机甲模式内容层 (mods/wanzer_mode/ - Lua + dt2)"]
        C1["自定义 playerWapPlacementData<br/>按选定机体与 4 槽位武器生成玩家 Wanzer"]
        C2["跨地图预加载补丁<br/>扩展 missionAsset / missionUnit 加载全机甲"]
        C3["wanzer_battle.lua 战斗控制器<br/>自动登机 l_rideWap + 波次刷怪 + 计分结算"]
    end

    L1 --> L3
    P2 --> P4
    P2 --> P5
    P3 --> L3
    P4 <--> C3
    P5 --> C1
```

### 架构核心优势
- **不修改 `LEFTALIVE.exe`**：彻底规避 Denuvo 磁盘完整性校验。
- **不修改 20 GB 原版大包**：开发期通过 VFS Hook 或仅替换 5.32 MB 的 `GxArchivedFile004.dat` 即可测试；最终发行版只需丢入 `version.dll` + `mods/` 文件夹，卸载即还原。
- **UI 不受原版私有 UI 格式掣肘**：通过 D3D11 ImGui 提供清晰、响应迅速、支持键鼠与手柄的“机甲模式”独立界面（机库选机、武器装配、地图缩略/信息、实时波次 HUD），后期如有余力再考虑接入原生 `UnitHudTitleMenuMain` 入口按钮。

---

## 3. 分阶段实施路线图（Milestones）

### M0：仓库初始化与离线分析工具链（已完成）
- [x] 游戏目录、引擎、归档、脚本与机甲系统的深度调研（`docs/RESEARCH.md`）
- [x] 初始化 `E:\GitHub\LeftAliveMod` 仓库、`.gitignore`、文档与架构规划
- [x] 破解 `GDAT` `h1` 路径哈希算法（`seed=37, mul=37`）并完善 `tools/gdat_tool.py`（检查/哈希/解包/补丁打包）
- [x] 完善 `tools/dt2_tool.py` 的**无损双向编解码（`dt2 ↔ JSON`）**并编写自动化往返单元测试（通过全部 338 张 `004.dat` 真实表 + 14 张 `playerWapPlacementData` 表校验）
- [x] 编写批量索引脚本 `tools/catalog_game_data.py`，生成结构化元数据 `data/game_catalog.json` 与参考手册 `docs/DATA_CATALOG.md`（覆盖 58 件机甲武器、全部 16 主线 + 6 测试章节、`missionUnit`/`missionSound` 预加载模板）

**阶段验收结果**：已达成全部验收标准，且提前确认 `missionAsset%03d` / `missionUnit%03d` / `missionSound%03d` 均为标准 `dt2` 表，大幅降低 M3 跨地图复用的技术风险。

---

### M1：运行时插件骨架 & 底层机制实测（PoC — 已完成实机验收）
- [x] 搭建 CMake + VS2022（x64）C++20 工程 `src/plugin/`，实现纯 x64 MASM 跳板的 `version.dll`（17/17 导出表完全匹配），通过独立进程加载与转发冒烟测试
- [x] 接入 MinHook + Dear ImGui v1.91.6 D3D11 `Present` / `ResizeBuffers` Hook 与 `WndProc` 拦截（`F8` 开关面板，含机库预览、M1 诊断与实时日志三标签页）
- [x] **实验 A（文件 I/O 追踪与无损 GDAT 重定向）**：实机证实游戏通过 `CreateFileA` 挂载 `GxArchivedFile000~004.dat`（不探测 `005.dat`），已在 `CreateFileA` & `CreateFileW` 双路径实现将 `GxArchivedFile004.dat` 透明重定向至 `mods\GxArchivedFile004.mod.dat`
- [x] **实验 B（LuaJIT 2.0.4 与引擎符号运行时探针）**：实机捕获主模块基址 `0x140000000` 及 LuaJIT 2.0.4 入口（`0x00cbad90` / `0x00cbc006`），明确 `.idata` 受 Denuvo 保护边界，确立 M2/M3 采用“零 EXE 改写 + `GDAT 004` 补丁重定向 + `dt2`/Lua 覆写”的无风险路线
- [x] 提供一键构建脚本 `scripts/build_plugin.ps1` 与部署/卸载脚本 `scripts/deploy_plugin.ps1`
- [x] **实机运行验收通过**：Steam 正版（含 Denuvo）正常启动，`F8` ImGui 覆层正常渲染与交互，完整日志已回收归档

**阶段验收标准**：游戏内可正常呼出 ImGui 面板，日志成功捕获正在加载的 `asset/` 路径与哈希，并成功在任意关卡运行一段自定义 Lua 代码（例如在屏幕打印 `l_debugDrawString` 或自定义日志）。

---

### M2：最小可玩原型（MVP）— 任意机甲 × 原版机甲地图（已完成实机验收）
- [x] 覆盖全部 11 张原版自带玩家机甲的章节地图（`Ch010` New Game 入口、`Ch030`、`Ch060`~`Ch140`）作为 M2 沙盒试验场
- [x] 实现 **自定义机甲配置注入与免重启热更新**：
  - 集成官方 LuaJIT 2.0 编译器（`tools/luajit_tool.py`），验证与原版 `004.dat` 字节码 100% 逐字节一致
  - 编写 `tools/build_m2_patch.py`，通过全新 `mod_wap_id`（`id=9`/`2`, `groupID=900`）+ `l_addPlayerWapGroup(900)` 彻底绕过 Continue 存档旧武器缓存；定长未压缩 `BILZ flag=0` 覆写 `playerWapPlacementData%03d`；自动合并全机甲武器/AI（含 `gatling001_l`）与 `wap001~003` 音效；解锁 `equipParam` 轨道炮全机体右肩可用；置 `missionParamData.col[21]=0` 消除跳过开场 RTD 后的 Loading 遮罩；在 `PROGRESS`/`MISSION`/`MAIN` 中统一实现自动登机与 `l_setAutoSaveEnable(false)` 禁自动存档
  - 升级 C++ 插件（`core/gdat_patcher.cpp` + `hooks/file_hook.cpp` + `ui/mod_ui.cpp`）：在 `F8` 机库面板按 `equipParam` 严格校验 4 槽武装与 6 种机体预设，通过纯 C++ 原地重编码 + `ReadFile` 内存覆写 + 磁盘同步实现免重启热切换
- [x] **实机验收通过**：New Game 与 Continue 读档双路径均可直接登机，Volk / Zenith HW2 / Zhelanie P3 切换及 A/B 多组 4 槽武装（盾牌、机枪、轨道炮、加特林、空槽等）实机验证均正常生效且不覆盖主线存档

**阶段验收标准**：玩家在界面选择任意一台 Wanzer 与武器组合并载入试验地图，进入游戏后直接处于所选机甲驾驶舱内且可正常移动、冲刺与射击，不崩溃且不覆盖主线存档。

---

### M3：跨地图复用 & 自由选图直达 — 全 16 章（含纯步行章）任意开 Wanzer！（已完成实机验收）
- [x] 将 Wanzer 注入扩展至全部 **16 个主线章节**（11 个原生机甲章 + 5 个原生纯步行章 `Ch020`/`Ch021`/`Ch040`/`Ch050`/`Ch141`）：
  - 解析 `chapterXXX_level` 二进制点位结构，定位 5 个纯步行章节室外玩家初始点（`pid=1`），合成标准 13 列定长 `playerWapPlacementData%03d`（`mod_wap_id=9, groupID=900`）
  - 统一合并全套机甲武器/AI（含 `gatling001_l`）至 `missionUnit%03d`、`wap001~003` 音效至 `missionSound%03d`；`Ch141`（三尖塔塔顶）自动刷出最终 Boss `Svarog` (`bossWAP_B`)
  - 确认全部 6 张主地图（`map010~map060`）均内置完整 `mapXXX_wap` 机甲导航网格
- [x] 实现**标题界面免重启自由选图直达**：
  - 将 `asset/mission/csv/missionParamData` 编码为定长未压缩 `BILZ flag=0` dt2，使 Row 1（`col[0]=10`, `New Game` 入口）的 22 列固定于 256 字节槽位（签名 `LAMOD_MP_ROW10:`）并由 C++ 运行时原地镜像至任意目标章节（`Ch010~Ch141`）
  - 放宽 `MEM_PRIVATE` 数据堆扫描覆盖 Orochi 4 `TLSFAllocatorHeap`（不触碰任何 `MEM_IMAGE` 模块段，100% 免疫 Denuvo），实现 **109~312 ms 内零重启热更新内存中 `ResCsvParam` 缓存**（实机验证 `raw_sig_hits=1, dt2_patched=1`）
  - 在 `F8` ImGui 界面（`LeftAliveMod v0.3 (M3)`）新增全 16 关目标地图下拉选择与 5 个快捷地图按钮（`Ch010 Plaza` / `Ch021 Slum War` / `Ch040 Repkin` / `Ch130 Main St` / `Ch141 Svarog`）
- [x] **实机验收通过**：同一次游戏进程内免重启完成 `Ch120 → Ch010 → Ch141`（原版纯步行 Boss 关）跨图直达，机甲生成、武装、音效与 Boss 机 `Svarog` 加载全部正常

**阶段验收标准**：玩家可从游戏标题界面直接打开模式选单，任意组合“地图 × Wanzer 型号 × 武器配置”一键出击，并在原版纯步行地图中正常驾驶机甲作战。

---

### M4：完整战斗模式玩法循环与体验打磨（Wave Skirmish — 已完成实机验收）
- [x] **波次歼灭模式（Wave Skirmish）**：
  - 为全部 **15 张战斗章节地图**（Ch010 / Ch021 / Ch030~Ch141，不含 0 敌人点位的 Ch020）向 `enemyPlacementData%03d` 注入 5 个递增难度波次组（`groupID = 9101..9105`），并在编码前严格保持全 16 章 `playerWapPlacementData` 与 `enemyPlacementData` 按 `col[0]` 主键升序排列（满足 Orochi 4 二分查找约束）：
    - **Wave 1 (`9101`) — Recon Vanguard**：突击步兵 + 精英兵 + 攻击无人机（Ch130 已校对至开局广场已流式激活点位 `1..3, 101, 111, 112`）
    - **Wave 2 (`9102`) — Armored Column**：主战坦克 (`tank01`) + 反装甲精英小队
    - **Wave 3 (`9103`) — Wanzer Squadron**：敌方 Wanzer 编队 (`enemyWAP_G` + `enemyWAP_B`) + 护卫兵
    - **Wave 4 (`9104`) — Heavy Assault Force**：重装敌方 Wanzer (`enemyWAP` + `enemyWAP_B`) + 双坦克 + 无人机
    - **Wave 5 (`9105`) — Boss: Svarog**：最终 Boss 机甲 `Svarog`（Ch130 为 `bossWAP_R` 红机，其余章节为 `bossWAP_B` 黑机）+ 护卫 Wanzer
  - 统一合并全部敌方 AI、模型与载具/Boss 音效（`wap004_anim`, `wap002/003_anim_enemy`, `vehicle_tank`, `vehicle_drone`）至全 16 章 `missionUnit%03d` / `missionSound%03d`
  - 在 `MAIN_%03d_0000` 实现完整波次状态机（零标准库硬依赖）：强制全员接敌（每 8s 防脱战续接敌）、对齐官方 `common.lua` 的 `l_getEnemyLifeRate` + `l_getGroupEnemyNum` 双保险存活判定、波次间休整倒计时、以及通关 Wave 5 后 **Endless 无尽循环** / **Victory 结算**
- [x] **长局续航与安全补给循环**：
  - 每章严格在引擎 `id 0..9`（总行数 ≤ 10）安全上限内预留 **3 个定长 Wanzer 槽位**（`groupID = 900..902`），彻底移除会在实时战斗中导致引擎崩溃的 `l_leaveWap()` / `l_killPlayerWap()`；波次间流畅衔接不强制踢出，随时可部署满血满弹备用机甲，且 C++ `gdat_patcher` 一次同步热更全部槽位武装
  - 在 `asset/csv/equipParam` 中为全部 19 种标准玩家机甲武器提供 **5× 弹药扩容**（默认启用）
- [x] **零 I/O 常驻战术战斗 HUD & 跨图无缝接管（Lua ↔ C++）**：
  - 新增 `core/wave_bridge.cpp` 实现多通道状态同步（文件 IPC + `OutputDebugStringA` Hook + 后台 `MEM_PRIVATE` 堆内存 `(sid, seq)` 会话级扫描），绕过游戏 Lua 沙盒无 `io` 限制，并在 F8 同局切换章节或重开同章节时自动接管新会话 HUD
  - 屏幕顶部居中渲染零输入拦截的战术 HUD（波次、Cycle、剩余敌人数进度条、总击杀、计时器、**Svarog Boss 专属血条**、快捷键回执 Toast）
  - 接入 `AddVectoredExceptionHandler`（VEH）异常诊断与 F8 专属 **Wave Skirmish [M4]** 控制台
- [x] **实机验收通过**：Steam 正版环境下完成多波次连续战斗、同局切图 HUD 刷新与长时间稳定性测试，零崩溃且无明显 Bug
- [ ] *(后续可选扩展)*
  - 实现零文件 I/O 反向指令注入（让 `F9/F10/F11` 和 F8 控制台按钮在游戏裁剪 `io` 库的环境下也能直接驱动运行中的 Lua 波次脚本，如跳过当前波 / 立即召唤 Boss / 投放备用机甲）
  - 完善武器中文/英文名称映射表（从原版多语言 `dt2` 文本表自动提取）
  - 发行压缩包打包脚本（一键生成 `LeftAlive_WanzerMode_Release.zip` + 安装/卸载说明）
  - *(Stretch Goal)* 探索测试地图（`map700/800/900~902`）接入或 Boss 机 `Svarog` (`wap004`) 玩家驾驶适配

**阶段验收标准**：形成一个完整可玩的“机甲自由战斗模式”闭环，支持多机体、多武装、多地图、多波次与 Boss 战，稳定可复玩。

---

## 4. 关键技术风险与兜底方案

| 风险点 | 风险等级 | 现象与影响 | 缓解 / 兜底方案 |
| :--- | :---: | :--- | :--- |
| **Denuvo 触发反调试/完整性检查** | 高 | 注入 DLL 或 Hook 代码段导致闪退 | 1. 严禁修改磁盘 EXE；2. 仅使用成熟 DLL 代理（`version.dll`）并优先 Hook 导入表（IAT）与 D3D11 虚表；3. LuaJIT 位于未虚拟化的中间件段，Hook 前先用最小 PoC 在本地实机验证 |
| **非机甲地图缺少 Wanzer 预加载资源** | 中高 | 在步行关卡生成 Wanzer 时模型隐形或崩溃 | 1. 解析并扩充 `missionAsset%03d` / `missionUnit%03d` 清单；2. 若特定地图存在硬编码内存预算限制，优先从已加载敌方 Wanzer 的地图入手（游戏大部分章节都有敌方巡逻 Wanzer，意味着基础机甲骨架/AI/音效已驻留！） |
| **部分地图几何空间过于狭窄** | 中 | 机甲卡在巷道/室内或无法到达刷怪点 | 人工筛选并标注每张地图的室外主干道/广场作为有效作战区域，用坐标测试工具选定开阔出生点与刷怪点 |
| **从标题页直接触发任意关卡加载较复杂** | 中 | 难以逆向 `StageMission` 全量初始化参数 | **双阶段方案**：M2 先复用“加载指定存档槽位 / Chapter Retry”进入目标地图并由 Mod 拦截替换配置；M3 再逆向 `StageChapterRetry` 入口实现无存档依赖的一键启动 |
| **玩家驾驶 Boss 机 `Svarog` (`wap004`) 缺少输入/上机绑定** | 中（非阻塞） | `wap004` 没有 `RIDE_WAP_MOTION_OFFSET_POS` | 将 `wap004` 先作为**敌方 Boss**纳入波次/Boss 战，玩家端优先完善全部 4 个原生可驾驶 Wanzer（Volk / Zenith HW2 / Zhelanie P3 / 变体），待核心模式完成后再单独攻关 `wap004` 玩家化 |
