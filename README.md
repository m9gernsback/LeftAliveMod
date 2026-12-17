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
│   ├── RESEARCH.md     # 引擎、保护机制、归档格式、脚本与机甲系统的底层调研报告
│   └── ROADMAP.md      # 架构设计、分阶段里程碑、风险与验证方案
├── tools/
│   ├── gdat_tool.py    # GxArchivedFile*.dat (GDAT) 索引检查与解包工具
│   └── dt2_tool.py     # Orochi dt2 (BILZ/ZLIB) 数据表解析与导出工具
├── src/                # (M1+) C++20 运行时插件 / DLL 代理 / D3D11 ImGui 界面
└── mods/               # (M2+) 自定义模式 Lua 脚本与数据表覆写文件
```

## 本地开发环境

- **目标游戏目录**：`E:\SteamLibrary\steamapps\common\LEFT ALIVE`
- **编译器**：Visual Studio 2022 Professional（C++20 / x64）+ CMake
- **脚本与分析工具**：Python 3（`tools/` 仅依赖标准库）

## 快速试用分析工具

```powershell
# 查看 GxArchivedFile004.dat 的归档摘要
python tools/gdat_tool.py info "E:\SteamLibrary\steamapps\common\LEFT ALIVE\game\resource\masterWin64\GxArchivedFile004.dat"

# 将某个 dt2 条目解析为可读 JSON（例如章节-地图映射表 0x0b945180）
python tools/dt2_tool.py inspect "E:\SteamLibrary\steamapps\common\LEFT ALIVE\game\resource\masterWin64\GxArchivedFile004.dat" 0x0b945180
```

> **注意**：严禁将原版游戏资产文件（`.dat` / `.exe` / `.sab` 等）提交到本仓库。`.gitignore` 已默认屏蔽相关扩展名及 `extracted/` 目录。
