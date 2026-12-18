# LeftAliveMod — Wanzer Free Battle Mode

为 PC（Steam）版 **《LEFT ALIVE》** 打造的机甲自由战斗模式 Mod 工程与逆向工具集。

## 项目目标

在《LEFT ALIVE》中新增一个**机甲自由战斗模式（Wanzer Free Battle Mode）**，支持玩家：

1. **自由选择 Wanzer 机体与武装**：在 `Volk`、`Zenith HW2`、`Zhelanie P3`（及其变体，远期探索 Boss 机 `Svarog`）之间自由切换，并自定义左右手/左右肩 4 个武器槽位。
2. **复用原版关卡地图**：支持在多个原版章节地图（`map020` ~ `map141` 等）上直接以机甲形态开战。
3. **完整的机甲战斗循环**：支持敌人波次（敌方 Wanzer、坦克、直升机、步兵/无人机）、击杀统计、战损重开与胜负结算。

## 目录结构

```text
LeftAliveMod/
├── docs/
│   ├── RESEARCH.md       # 引擎、保护机制、归档格式、脚本与机甲系统的底层调研报告
│   ├── ROADMAP.md        # 架构设计、分阶段里程碑、风险与验证方案
│   └── DATA_CATALOG.md   # 自动提取的全机甲/武器/22张关卡地图数据字典
├── data/
│   └── game_catalog.json # 机器可读的游戏元数据目录（供插件与脚本生成使用）
├── tools/
│   ├── gdat_tool.py      # GDAT 哈希计算 / 索引检查 / 解包 / 补丁打包工具
│   ├── dt2_tool.py       # Orochi dt2 (BILZ/ZLIB) 无损双向编解码工具 (dt2 <-> JSON)
│   ├── luajit_tool.py    # LuaJIT 2.0 字节码编译器封装 (与 004.dat 逐字节一致)
│   ├── build_m2_patch.py # M4 波次歼灭与全 16 章跨图 GDAT 补丁包生成器 (5波敌军/4槽补给/3x弹药/定长 missionParamData)
│   └── catalog_game_data.py # 批量扫描归档并生成 data/game_catalog.json 与 docs/DATA_CATALOG.md
├── tests/
│   ├── test_dt2_roundtrip.py # dt2 编解码合成测试 + 352 张真实游戏表往返测试
│   ├── test_gdat_tool.py     # GDAT 哈希与补丁归档往返测试
│   └── test_m2_patch.py      # M2~M4 补丁构建、16章4槽定长不变式、5波敌军注入与 LuaJIT 2.0 字节码测试
├── src/
│   └── plugin/           # C++20 运行时插件 (version.dll 代理 + D3D11 ImGui 战斗 HUD + Wave IPC + 免重启热切图/换装)
├── scripts/
│   ├── build_luajit.ps1  # 编译官方 LuaJIT 2.0 x64 字节码编译器
│   ├── build_plugin.ps1  # CMake + VS2022 (x64) 一键编译 version.dll
│   └── deploy_plugin.ps1 # 一键部署 version.dll + 构建 M4 波次补丁包 / -Uninstall 卸载
└── mods/                 # 运行时自定义模式配置与归档输出目录
```

## 本地开发环境

- **目标游戏目录**：`E:\SteamLibrary\steamapps\common\LEFT ALIVE`
- **编译器**：Visual Studio 2022 Professional（C++20 / x64）+ CMake
- **脚本与分析工具**：Python 3（`tools/` 与 `tests/` 仅依赖标准库）

## 编译与部署运行时插件与 M4 波次歼灭补丁（M1 ~ M4）

```powershell
# 0. （首次）构建官方 LuaJIT 2.0 x64 字节码编译器
.\scripts\build_luajit.ps1

# 1. 编译 Release x64 version.dll（首次运行会自动拉取 MinHook 与 Dear ImGui v1.91.6）
.\scripts\build_plugin.ps1 -Config Release

# 2. 一键部署 version.dll 并生成 mods\GxArchivedFile004.mod.dat（不修改任何原版文件）
.\scripts\deploy_plugin.ps1 -Config Release

# 3. 通过 Steam 启动 LEFT ALIVE：
#    - 在标题界面按 F8 打开机库与波次控制台（LeftAliveMod v0.4 [M4]）
#    - 任意选择目标地图（15 张波次战场 + Ch020 自由探索）、模式（Wave Skirmish / Free Roam）、机体与 4 槽武装，点击 Apply Map & Loadout Now
#    - 返回标题点击 New Game 即可直接空降目标地图开启 5 波递增歼灭战（Wave 5 迎战最终 Boss Svarog，支持 Endless 无尽循环与 3x 弹药续航）
#    - 战斗中常驻顶部战术 HUD 显示波次、剩余敌人数、击杀数、计时与 Svarog Boss 血条；实战热键：
#        * F8  打开/关闭机库与波次指挥面板
#        * F9  立即空降全新满血满弹补给 Wanzer（4 槽轮换）
#        * F10 清场并跳过/立即进入下一波
#        * F11 重置至 Wave 1 重新挑战
#    - 运行日志位于：E:\SteamLibrary\steamapps\common\LEFT ALIVE\game\bin\win\LeftAliveMod.log

# 如需完全卸载还原：
.\scripts\deploy_plugin.ps1 -Uninstall
```

## 快速使用离线工具与测试

```powershell
# 运行全部单元测试（含 338 张 004.dat 与 14 张 playerWapPlacementData 真实往返校验）
python -m unittest discover -s tests -v

# 计算资产路径的 GDAT h1 哈希
python tools/gdat_tool.py hash asset/csv/equipParam asset/mission/pack/missionUnit130

# 查看 GxArchivedFile004.dat 归档摘要
python tools/gdat_tool.py info "E:\SteamLibrary\steamapps\common\LEFT ALIVE\game\resource\masterWin64\GxArchivedFile004.dat"

# 将 dt2 解码为 JSON（加 --typed 可 100% 保留原始类型标签）并支持 encode 回写
python tools/dt2_tool.py inspect "E:\SteamLibrary\steamapps\common\LEFT ALIVE\game\resource\masterWin64\GxArchivedFile004.dat" 0x0b945180

# 重新扫描本地游戏归档生成数据目录
python tools/catalog_game_data.py
```

> **注意**：严禁将原版游戏资产文件（`.dat` / `.exe` / `.sab` 等）提交到本仓库。`.gitignore` 已默认屏蔽相关扩展名及 `extracted/` 目录。
