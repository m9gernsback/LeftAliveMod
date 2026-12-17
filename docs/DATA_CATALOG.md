# 《LEFT ALIVE》游戏数据目录（M0 离线提取）

> 本文档由 `tools/catalog_game_data.py` 从本地游戏归档自动生成，仅包含 Mod 开发所需的 ID、哈希、参数表与资源清单元数据（不含任何受版权保护的游戏资产文件）。

## 1. 核心数据表哈希（`gdat_hash` 算法：`seed=37, mul=37`）

| 资产路径（不含扩展名） | `h1` 哈希 | 类型 | 所在最新归档 |
| :--- | :--- | :--- | :--- |
| `asset/csv/equipParam` | `0x365acc30` | `dt2` | `GxArchivedFile004.dat` |
| `asset/csv/equipCommonParam` | `0x90e00c81` | `dt2` | `GxArchivedFile004.dat` |
| `asset/csv/equipLockOnParam` | `0x43fddb7e` | `dt2` | `GxArchivedFile004.dat` |
| `asset/csv/armorParam` | `0x83e686f5` | `dt2` | `GxArchivedFile004.dat` |
| `asset/csv/bulletParam` | `0xc53f85d4` | `dt2` | `GxArchivedFile004.dat` |
| `asset/csv/difficultyParam` | `0x9bed9847` | `dt2` | `GxArchivedFile004.dat` |
| `asset/csv/missionStart` | `0x74b43957` | `dt2` | `GxArchivedFile004.dat` |
| `asset/csv/wap/wapStatus` | `0xeeb8fd4a` | `dt2` | `GxArchivedFile004.dat` |
| `asset/csv/wap/wapSystemParam` | `0x9956c190` | `dt2` | `GxArchivedFile004.dat` |
| `asset/csv/wap/wapActionParam` | `0x4e451221` | `dt2` | `GxArchivedFile004.dat` |
| `asset/csv/wap/wapActionCancel` | `0x1a3d3476` | `dt2` | `GxArchivedFile004.dat` |
| `asset/csv/wap/wapCameraParam` | `0x394854b8` | `dt2` | `GxArchivedFile004.dat` |
| `asset/csv/wap/wapDamageFilterTable` | `0x17d7b573` | `dt2` | `GxArchivedFile004.dat` |
| `asset/csv/weaponWapAim` | `0x1927b880` | `dt2` | `GxArchivedFile004.dat` |
| `asset/csv/weaponWapPartsFlag` | `0x9798ba61` | `dt2` | `GxArchivedFile004.dat` |
| `asset/mission/csv/missionCommonData` | `0x5c95b255` | `dt2` | `GxArchivedFile003.dat` |
| `asset/mission/csv/missionParamData` | `0x4de83429` | `dt2` | `GxArchivedFile003.dat` |
| `asset/mission/event/common/common` | `0xf2be6f97` | `lua` | `GxArchivedFile004.dat` |
| `asset/mission/event/common/common` | `0xf2be6f97` | `luac` | `GxArchivedFile004.dat` |

## 2. Wanzer 机体预设与基础属性（`asset/csv/wap/wapStatus`）

### 2.1 已确认的 `playerWapPlacementData` 玩家机体预设

| 预设名 (`col[2]`) | 对应机体型号 | 内部实体 | 说明 |
| :--- | :--- | :--- | :--- |
| `playerWAP` | **Volk**（新型实验机） | `wap001` | 高机动主力机，自带全套玩家上下机与武装绑定 |
| `playerOldWAP` | **Zenith HW2**（旧型泛用机） | `wap002` | 经典均衡型机体，强化滑步冲刺 |
| `playerWAP_G` | **Zhelanie P3**（加尔莫尼亚标准型） | `wap003` | 重装甲低姿机体 |
| `playerWAP_B` | **Zhelanie P3 变体** | `wap003` | 变体/特殊涂装配置 |
| `playerWAP_Broken` | **Zhelanie P3 战损版** | `wap003_broken` | 序章/破损状态变体 |
| *（Boss 机）* | **Svarog** | `wap004` | 原生为敌方 Boss，具备完整模型/动画/音效，M4 纳入 Boss 战，玩家化列为远期目标 |

### 2.2 `wapStatus`（`0xeeb8fd4a`）原始耐久行

| `status_id` | 机身耐久 (`body_hp`) | 腿部耐久 (`legs_hp`) | 左臂耐久 (`arm_l_hp`) | 右臂耐久 (`arm_r_hp`) |
| :---: | :---: | :---: | :---: | :---: |
| `0` | 45600 | 16800 | 8400 | 8400 |
| `1` | 50400 | 24000 | 12000 | 12000 |
| `2` | 57600 | 12000 | 6000 | 6000 |
| `3` | 33600 | 0 | 0 | 0 |
| `4` | 40000 | 11500 | 6500 | 6500 |
| `5` | 48000 | 8000 | 4000 | 4000 |
| `6` | 100000 | 5000 | 10000 | 10000 |
| `7` | 50000 | 2000 | 10000 | 10000 |

## 3. Wanzer 武器全表（`asset/csv/equipParam` `0x365acc30`，5000~6999 系列）

### 3.1 玩家可用标准与试作机甲武器

| 武器 ID | 名称（日文原名） | 槽位类型 | 伤害（躯干 / 装甲） | 备弹 | 射程 | 射速间隔(s) | 盾牌耐久 |
| :---: | :--- | :--- | :---: | :---: | :---: | :---: | :---: |
| `5010` | ヴァンツァーマシンガン | Arm (Gun) | 360 / 450 | 600 | 200 | 0.1 | - |
| `5020` | ヴァンツァーショットガン | Arm (Gun) | 500 / 600 | 30 | 200 | 1.5 | - |
| `5030` | ヴァンツァーライフル | Arm (Gun) | 1350 / 1650 | 180 | 250 | 0.3 | - |
| `5032` | ヴァンツァーライフル【壊れたジラーニ用】 | Arm (Gun) | 1500 / 1650 | 800 | 300 | 0.3 | - |
| `5100` | ヴァンツァーミサイル左用 | Shoulder (Missile/Rocket) | 1200 / 1500 | 30 | 350 | 1.0 | - |
| `5101` | ヴァンツァーミサイル右用 | Shoulder (Missile/Rocket) | 1200 / 1500 | 30 | 350 | 1.0 | - |
| `5104` | ヴァンツァーミサイル左用【壊れたジラーニ用】 | Shoulder (Missile/Rocket) | 1200 / 1500 | 30 | 150 | 1.0 | - |
| `5200` | ヴァンツァーレールガン | Shoulder (Heavy/Rail/Gatling/GL) | 20000 / 20000 | 8 | 1000 | 1.0 | - |
| `5210` | ヴァンツァーガトリングガン左用 | Shoulder (Heavy/Rail/Gatling/GL) | 450 / 450 | 250 | 250 | 0.05 | - |
| `5211` | ヴァンツァーガトリングガン右用 | Shoulder (Heavy/Rail/Gatling/GL) | 450 / 450 | 250 | 250 | 0.05 | - |
| `5220` | ヴァンツァーロケット左用 | Shoulder (Missile/Rocket) | 1200 / 1200 | 54 | 200 | 0.15 | - |
| `5221` | ヴァンツァーロケット右用 | Shoulder (Missile/Rocket) | 1200 / 1200 | 54 | 200 | 0.15 | - |
| `5230` | ヴァンツァーグレネードランチャー左用 | Shoulder (Heavy/Rail/Gatling/GL) | 4000 / 4000 | 24 | 150 | 1.0 | - |
| `5231` | ヴァンツァーグレネードランチャー右用 | Shoulder (Heavy/Rail/Gatling/GL) | 4000 / 4000 | 24 | 150 | 1.0 | - |
| `5240` | 【試作】ヴァンツァーEMPグレネードランチャー左用 | Shoulder (Heavy/Rail/Gatling/GL) | 1500 / 1500 | 5 | 100 | 1.0 | - |
| `5241` | 【試作】ヴァンツァーEMPグレネードランチャー右用 | Shoulder (Heavy/Rail/Gatling/GL) | 1500 / 1500 | 5 | 100 | 1.0 | - |
| `5300` | ヴァンツァーシールド | Shield (Arm/Shoulder) | 2000 / 2000 | 1 | None | 0.0 | 10000 |
| `5310` | ヴァンツァー左肩シールド | Shield (Arm/Shoulder) | 0 / None | 1 | None | 0.0 | 30000 |
| `5311` | ヴァンツァー右肩シールド | Shield (Arm/Shoulder) | 0 / None | 1 | None | 0.0 | 30000 |
| `5400` | ヴァンツァーナックル | Arm (Melee) | 2000 / 2000 | 1 | None | 0.0 | - |
| `5410` | ヴァンツァーパイルバンカー | Arm (Melee) | 12000 / 12000 | 6 | None | 0.0 | - |
| `5420` | ヴァンツァーロッド | Arm (Melee) | 8000 / 8000 | 30 | None | 0.0 | - |
| `5500` | ヴァンツァー大型ライフル | Arm (Gun) | 6000 / 20000 | 10 | 1000 | 1.5 | - |
| `5510` | ヴァンツァーバズーカ | Arm (Gun) | 5000 / 7000 | 15 | 300 | 0.5 | - |

### 3.2 调试 / 高备弹 / 敌方专用武器（供街机模式与波次敌军配置参考）

| 武器 ID | 名称（日文原名） | 分类 | 伤害 | 备弹 |
| :---: | :--- | :--- | :---: | :---: |
| `5000` | 【デバッグ用】弾が多いマシンガン（旧必殺） | 调试/废弃 | 360 | 9999 |
| `5001` | 【デバッグ用】5000ダメージ単発銃 | 调试/废弃 | 5000 | 9999 |
| `5011` | 【敵】ヴァンツァーマシンガン敵用 | 敌方专用 | 360 | 255 |
| `5018` | 【デバッグ用】WAPマシンガン弾多い | 调试/废弃 | 300 | 999 |
| `5021` | 【敵】ヴァンツァーショットガン敵用 | 敌方专用 | 500 | 255 |
| `5029` | 【デバッグ用】ヴァンツァーショットガン弾多い | 调试/废弃 | 1000 | 999 |
| `5031` | 【敵】ヴァンツァーライフル敵用 | 敌方专用 | 1350 | 255 |
| `5036` | 【旧パラメータ】ヴァンツァーライフル | 调试/废弃 | 1500 | 60 |
| `5037` | 【旧パラメータ】【敵】ヴァンツァーライフル敵用 | 敌方专用 | 1500 | 255 |
| `5038` | 【デバッグ用】WAP弾多いうえに拡散しないライフル | 调试/废弃 | 1 | 999 |
| `5039` | 【デバッグ用】ヴァンツァーライフル弾多い | 调试/废弃 | 750 | 999 |
| `5102` | 【敵】ヴァンツァーミサイル左用 | 敌方专用 | 1000 | 24 |
| `5103` | 【敵】ヴァンツァーミサイル右用 | 敌方专用 | 1000 | 24 |
| `5105` | 【敵】ヴァンツァーミサイル左弾多い | 敌方专用 | 900 | 100 |
| `5106` | 【敵】ヴァンツァーミサイル右弾多い | 敌方专用 | 900 | 100 |
| `5212` | 【敵】ヴァンツァーガトリングガン左用 | 敌方专用 | 450 | 255 |
| `5213` | 【敵】ヴァンツァーガトリングガン右用 | 敌方专用 | 450 | 255 |
| `5222` | 【敵】ヴァンツァーロケット左用 | 敌方专用 | 1200 | 48 |
| `5223` | 【敵】ヴァンツァーロケット右用 | 敌方专用 | 1200 | 48 |
| `5224` | 【敵】ヴァンツァーロケット左弾多い | 敌方专用 | 1200 | 255 |
| `5225` | 【敵】ヴァンツァーロケット右弾多い | 敌方专用 | 1200 | 255 |
| `5226` | 【テスト】ヴァンツァーロケット右用 | 调试/废弃 | 1200 | 36 |
| `5232` | 【敵】ヴァンツァーグレネードランチャー左用 | 敌方专用 | 4000 | 24 |
| `5233` | 【敵】ヴァンツァーグレネードランチャー右用 | 敌方专用 | 4000 | 24 |
| `5301` | 【敵】ヴァンツァーシールド | 敌方专用 | 2000 | 1 |
| `5411` | 【敵】ヴァンツァーパイルバンカー | 敌方专用 | 12000 | 999 |
| `5419` | 【デバッグ用】ヴァンツァーパイルバンカー弾多い | 调试/废弃 | 3000 | 999 |
| `5421` | 【敵】ヴァンツァーロッド | 敌方专用 | 8000 | 999 |
| `5501` | 【敵】ヴァンツァー大型ライフル | 敌方专用 | 6000 | 99 |
| `5511` | 【敵】ヴァンツァーバズーカ | 敌方专用 | 5000 | 12 |
| `6000` | 【廃止】敵ヴァンツァー専用ライフル | 敌方专用 | 500 | 999 |
| `6100` | 【廃止】敵ヴァンツァーミサイル(左) | 敌方专用 | 300 | 45 |
| `6101` | 旧敵ヴァンツァーミサイル | 敌方专用 | 300 | 45 |
| `6200` | 【テスト用】両手武器テスト | 调试/废弃 | 80 | 500 |

## 4. 全关卡地图复用矩阵（16 个主线章节 + 6 个开发测试图）

| 章节 ID | 名称 / 英文地点 | 主角 | 原生玩家机甲 (`playerWap`) | `missionUnit` 机甲武器/AI 数 | `missionSound` 已预加载机甲音效 | 原生敌方载具/机甲统计 | `playerWap` / `missionUnit` 哈希 |
| :---: | :--- | :--- | :--- | :---: | :--- | :--- | :--- |
| `010` | チャプター1 — East Novo Slava Residential Area: Plaza of Prayer | Mikhail (chr002) | playerWAP_Broken(id=0) | 22 | `wap003` | tank01×11, heli02×6, enemyWAP_G×6 | `0x7ea67151` / `0xdf5c6b76` |
| `020` | チャプター2 — Slum District: South Gate | Olga (chr003) | 无 | 0 | `wap003` | 纯步兵/无人机 | `0xff69d573` / `0xdf5c6b9b` |
| `021` | チャプター2_2 — Slum District: South Gate | Olga (chr003) | 无 | 24 | `wap003` | enemyWAP_G×8, heli02×5 | `0x9b1c166d` / `0xdf5c6b9c` |
| `030` | チャプター3 — East Novo Slava Residential Area: Greater Mark Highway | Mikhail (chr002) | playerWAP_G(id=0), playerWAP_Broken(id=1) | 25 | `wap002, wap003` | tank01×4, enemyWAP_G×4, heli02×1 | `0x802d3995` / `0xdf5c6bc0` |
| `040` | チャプター4 — Novo Slava City: Repkin East Bank | Olga (chr003) | 无 | 15 | `wap003` | tank01×6, enemyWAP_G×5 | `0x00f09db7` / `0xdf5c6be5` |
| `050` | チャプター5 — Novo Slava City: Varenye Street | Leonid (chr001) | 无 | 2 | `wap003` | heli01×20, tank01×2 | `0x81b401d9` / `0xdf5c6c0a` |
| `060` | チャプター6 — Novo Slava City: Behind the Office Building | Mikhail (chr002) | playerWAP_G(id=0) | 33 | `wap002, wap003` | tank01×7, heli02×5, enemyWAP_G×4, enemyWAP_B×3, enemyWAP×2 | `0x027765fb` / `0xdf5c6c2f` |
| `070` | チャプター7 — Alova Harbor: Harbor Administration Bureau | Olga (chr003) | playerWAP_B(id=0) | 30 | `wap002, wap003` | enemyWAP_G×9 | `0x833aca1d` / `0xdf5c6c54` |
| `080` | チャプター8 — Slum District: Area D-12 | Mikhail (chr002) | playerOldWAP(id=0) | 38 | `wap002, wap003` | enemyWAP_G×4, tank01×4, heli01×1 | `0x03fe2e3f` / `0xdf5c6c79` |
| `090` | チャプター9 — East Novo Slava Residential Area: West Jaana District | Leonid (chr001) | playerWAP_Broken(id=0) | 8 | `wap002, wap003` | tank01×2 | `0x84c19261` / `0xdf5c6c9e` |
| `100` | チャプター10 — Alova Harbor: Near Warehouse 3 | Mikhail (chr002) | playerWAP(id=2) | 47 | `wap001, wap002, wap003` | enemyWAP_G×10, tank01×4, heli01×4 | `0x9a208619` / `0xdf5c70aa` |
| `110` | チャプター11 — Alova Harbor: Harbor Residences | Leonid (chr001) | playerWAP(id=0), playerWAP_G(id=1) | 50 | `wap001, wap002, wap003` | heli02×7, tank01×4, enemyWAP_G×4, enemyWAP×3, heli01×2, enemyWAP_B×1 | `0x1ae3ea3b` / `0xdf5c70cf` |
| `120` | チャプター12 — New Town: Side Street | Olga (chr003) | playerWAP_G(id=0), playerOldWAP(id=1), playerWAP_B(id=2), playerOldWAP(id=3), playerWAP_B(id=4) | 46 | `wap001, wap002, wap003` | enemyWAP_G×6, tank01×3, enemyWAP×2, heli01×1, heli02×1 | `0x9ba74e5d` / `0xdf5c70f4` |
| `130` | チャプター13 — New Town: Main Street | Mikhail (chr002) | playerWAP(id=0), playerOldWAP(id=1), playerOldWAP(id=3), playerWAP_G(id=4), playerWAP_G(id=5), playerOldWAP(id=6), playerWAP_B(id=7), playerOldWAP(id=8), playerWAP_B(id=9) | 66 | `wap001, wap002, wap003, wap004` | tank01×9, enemyWAP_G×7, heli02×7, enemyWAP×4, enemyWAP_B×2, bossWAP_R×1 | `0x1c6ab27f` / `0xdf5c7119` |
| `140` | チャプター14 — New Town: Dostoevskaya Street | Leonid (chr001) | playerWAP_Broken(id=0) | 14 | `wap001, wap002, wap003, wap004` | tank01×6, heli01×4 | `0x9d2e16a1` / `0xdf5c713e` |
| `141` | チャプター14_2 — New Town: Inside the Trispire | Leonid (chr001) | 无 | 2 | `wap001, wap002, wap003, wap004` | bossWAP_B×1 | `0x38e0579b` / `0xdf5c713f` |
| `700` | 1月版港湾マップ — Novo Slava City: Behind the Office Building | Mikhail (chr002) | playerWAP(id=0), playerOldWAP(id=1) | 0 | `无` | enemyWAP×8 | `0x43915b95` / `-` |
| `800` | WAP戦テストレベル — Novo Slava City: Behind the Office Building | Mikhail (chr002) | playerOldWAP(id=0) | 0 | `无` | enemyWAP×10, enemyWAP_G×8, tank01×6, enemyWAP_B×3, enemyWAP_W×2, heli01×2, heli02×1 | `0xdfced47f` / `-` |
| `900` | 立てこもり戦テスト — Novo Slava City: Behind the Office Building | Mikhail (chr002) | 无 | 0 | `无` | 纯步兵/无人机 | `0x7c0c4d69` / `-` |
| `901` | 立てこもり戦テスト2 — Novo Slava City: Behind the Office Building | Mikhail (chr002) | 无 | 0 | `无` | 纯步兵/无人机 | `0x17be8e63` / `-` |
| `902` | キャラクターチェック — Novo Slava City: Behind the Office Building | Mikhail (chr002) | playerWAP(id=0) | 0 | `无` | 纯步兵/无人机 | `0xb370cf5d` / `-` |
| `910` | 住宅街_散策 — East Novo Slava Residential Area: Plaza of Prayer | Mikhail (chr002) | 无 | 0 | `无` | 纯步兵/无人机 | `0xfccfb18b` / `-` |

## 5. 跨地图机甲预加载模板统计（已写入 `data/game_catalog.json`）

从各章节 `missionUnit%03d` 与 `missionSound%03d` 中自动汇总出全机甲武器/AI 及 `wap001`~`wap004` 音效预加载行（格式 `[asset_path, h2_int32, ext]`），M3 阶段可直接合并至任意步行章节：

- **`missionUnit_wap_weapons_and_ai`**：共 `69` 条预加载资产行
- **`missionSound_wap001`**：共 `22` 条预加载资产行
- **`missionSound_wap002`**：共 `32` 条预加载资产行
- **`missionSound_wap003`**：共 `26` 条预加载资产行
- **`missionSound_wap004`**：共 `21` 条预加载资产行
