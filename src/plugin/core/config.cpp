#include "core/config.h"

#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "core/logger.h"

namespace core {

ModConfig& ModConfig::Instance() {
    static ModConfig cfg;
    return cfg;
}

static constexpr WanzerPresetOption kWanzerPresets[] = {
    {"playerWAP",        "Volk (Experimental New-Type)",  "wap001"},
    {"playerOldWAP",     "Zenith HW2 (Balanced Standard)","wap002"},
    {"playerWAP_G",      "Zhelanie P3 (Garmoniya Green)", "wap003"},
    {"playerWAP_B",      "Zhelanie P3 (Variant Black)",   "wap003"},
    {"playerWAP_W",      "Zhelanie P3 (Variant White)",   "wap003"},
    {"playerWAP_Broken", "Zhelanie P3 (Battle-Damaged)",  "wap003_broken"},
};

// Verified against asset/csv/equipParam col[52] (Right Arm)
static constexpr WeaponOption kRightArmWeapons[] = {
    {5010, "5010 - Machine Gun (600 ammo)",             false},
    {5020, "5020 - Shotgun (30 ammo)",                  false},
    {5030, "5030 - Rifle (180 ammo)",                   false},
    {5032, "5032 - Rifle Heavy-Ammo (800 ammo)",        false},
    {5300, "5300 - Arm Shield (10000 HP)",              false},
    {5410, "5410 - Pile Bunker (12000 dmg)",            false},
    {5420, "5420 - Rod (8000 dmg)",                     false},
    {5500, "5500 - Heavy Rifle [2H] (20000 armor dmg)", true},
    {5510, "5510 - Bazooka [2H] (15 ammo)",             true},
    {5000, "5000 - [Arcade] MG (9999 ammo)",            false},
    {5029, "5029 - [Arcade] Shotgun (999 ammo)",        false},
    {5039, "5039 - [Arcade] Rifle (999 ammo)",          false},
    {5419, "5419 - [Arcade] Pile Bunker (999 ammo)",    false},
    {255,  "255  - (Empty Slot)",                       false},
};

// Verified against asset/csv/equipParam col[53] (Left Arm; excludes 2H 5500/5510 & 5400)
static constexpr WeaponOption kLeftArmWeapons[] = {
    {5010, "5010 - Machine Gun (600 ammo)",             false},
    {5020, "5020 - Shotgun (30 ammo)",                  false},
    {5030, "5030 - Rifle (180 ammo)",                   false},
    {5032, "5032 - Rifle Heavy-Ammo (800 ammo)",        false},
    {5300, "5300 - Arm Shield (10000 HP)",              false},
    {5410, "5410 - Pile Bunker (12000 dmg)",            false},
    {5420, "5420 - Rod (8000 dmg)",                     false},
    {5000, "5000 - [Arcade] MG (9999 ammo)",            false},
    {5029, "5029 - [Arcade] Shotgun (999 ammo)",        false},
    {5039, "5039 - [Arcade] Rifle (999 ammo)",          false},
    {5419, "5419 - [Arcade] Pile Bunker (999 ammo)",    false},
    {255,  "255  - (Empty Slot)",                       false},
};

// Verified against asset/csv/equipParam col[54] (Right Shoulder)
static constexpr WeaponOption kRightShoulderWeapons[] = {
    {5200, "5200 - Railgun [R-Shd Only] (20000 dmg)",   false},
    {5101, "5101 - Missile Pod R (30 ammo)",            false},
    {5211, "5211 - Gatling Gun R (250 ammo)",           false},
    {5221, "5221 - Rocket Pod R (54 ammo)",             false},
    {5231, "5231 - Grenade Launcher R (24 ammo)",       false},
    {5241, "5241 - [Proto] EMP Grenade R (5 ammo)",     false},
    {5311, "5311 - Shoulder Shield R (30000 HP)",       false},
    {255,  "255  - (Empty Slot)",                       false},
};

// Verified against asset/csv/equipParam col[55] (Left Shoulder; 5200 Railgun is R-Shoulder only)
static constexpr WeaponOption kLeftShoulderWeapons[] = {
    {5100, "5100 - Missile Pod L (30 ammo)",            false},
    {5210, "5210 - Gatling Gun L (250 ammo)",           false},
    {5220, "5220 - Rocket Pod L (54 ammo)",             false},
    {5230, "5230 - Grenade Launcher L (24 ammo)",       false},
    {5240, "5240 - [Proto] EMP Grenade L (5 ammo)",     false},
    {5310, "5310 - Shoulder Shield L (30000 HP)",       false},
    {255,  "255  - (Empty Slot)",                       false},
};

static constexpr MapOption kMapOptions[] = {
    {10,  "Ch010 - East Novo Slava: Plaza of Prayer (Default)",         true},
    {20,  "Ch020 - Slum District: South Gate [M3 Walk->WAP]",           false},
    {21,  "Ch021 - Slum District: War Zone (8 Enemy WAPs) [M3]",        false},
    {30,  "Ch030 - Greater Mark Highway (4 WAPs + 4 Tanks)",            true},
    {40,  "Ch040 - Repkin East Bank (5 WAPs + 6 Tanks) [M3]",           false},
    {50,  "Ch050 - Varenye Street (2 Tanks + Helis) [M3]",              false},
    {60,  "Ch060 - Behind the Office Building (9 WAPs + 7 Tanks)",      true},
    {70,  "Ch070 - Alova Harbor: Admin Bureau (9 Enemy WAPs)",          true},
    {80,  "Ch080 - Slum District: Area D-12 (4 WAPs + 4 Tanks)",        true},
    {90,  "Ch090 - West Jaana District (2 Tanks + Infantry)",           true},
    {100, "Ch100 - Alova Harbor: Warehouse 3 (10 Enemy WAPs)",          true},
    {110, "Ch110 - Alova Harbor: Residences (8 WAPs + 4 Tanks)",        true},
    {120, "Ch120 - New Town: Side Street (8 WAPs + 3 Tanks)",           true},
    {130, "Ch130 - New Town: Main Street (13 WAPs + 9 Tanks)",          true},
    {140, "Ch140 - New Town: Dostoevskaya St (6 Tanks + Helis)",        true},
    {141, "Ch141 - Trispire Roof: Svarog Boss Arena [M3 Boss]",         false},
};

const WanzerPresetOption* GetWanzerPresets(size_t& count) {
    count = sizeof(kWanzerPresets) / sizeof(kWanzerPresets[0]);
    return kWanzerPresets;
}

const WeaponOption* GetRightArmWeapons(size_t& count) {
    count = sizeof(kRightArmWeapons) / sizeof(kRightArmWeapons[0]);
    return kRightArmWeapons;
}

const WeaponOption* GetLeftArmWeapons(size_t& count) {
    count = sizeof(kLeftArmWeapons) / sizeof(kLeftArmWeapons[0]);
    return kLeftArmWeapons;
}

const WeaponOption* GetRightShoulderWeapons(size_t& count) {
    count = sizeof(kRightShoulderWeapons) / sizeof(kRightShoulderWeapons[0]);
    return kRightShoulderWeapons;
}

const WeaponOption* GetLeftShoulderWeapons(size_t& count) {
    count = sizeof(kLeftShoulderWeapons) / sizeof(kLeftShoulderWeapons[0]);
    return kLeftShoulderWeapons;
}

const MapOption* GetMapOptions(size_t& count) {
    count = sizeof(kMapOptions) / sizeof(kMapOptions[0]);
    return kMapOptions;
}

const WanzerPresetOption& ModConfig::SelectedWanzer() const {
    size_t count = 0;
    const auto* waps = GetWanzerPresets(count);
    int idx = selected_wanzer_idx;
    if (idx < 0 || static_cast<size_t>(idx) >= count) {
        idx = 0;
    }
    return waps[idx];
}

const MapOption& ModConfig::SelectedMap() const {
    size_t count = 0;
    const auto* maps = GetMapOptions(count);
    int idx = selected_map_idx;
    if (idx < 0 || static_cast<size_t>(idx) >= count) {
        idx = 0;
    }
    return maps[idx];
}

static int FindMapIndexByChapterId(int chapter_id) {
    size_t count = 0;
    const auto* maps = GetMapOptions(count);
    for (size_t i = 0; i < count; ++i) {
        if (maps[i].chapter_id == chapter_id) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

static int FindPresetIndexById(const char* preset_id) {
    size_t count = 0;
    const auto* waps = GetWanzerPresets(count);
    for (size_t i = 0; i < count; ++i) {
        if (std::strcmp(waps[i].preset_id, preset_id) == 0) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

bool ModConfig::LoadFromDisk() {
    if (mods_dir.empty()) return false;
    std::wstring path = mods_dir + L"\\loadout.ini";
    FILE* f = _wfopen(path.c_str(), L"rb");
    if (!f) return false;

    char line[256] = {};
    while (std::fgets(line, sizeof(line), f)) {
        char* eq = std::strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        char* k = line;
        char* v = eq + 1;
        // Trim trailing CR/LF/spaces
        size_t vlen = std::strlen(v);
        while (vlen > 0 && (v[vlen - 1] == '\r' || v[vlen - 1] == '\n' || v[vlen - 1] == ' ')) {
            v[--vlen] = '\0';
        }
        if (std::strcmp(k, "preset_id") == 0) {
            int idx = FindPresetIndexById(v);
            if (idx >= 0) selected_wanzer_idx = idx;
        } else if (std::strcmp(k, "target_chapter") == 0) {
            int idx = FindMapIndexByChapterId(std::atoi(v));
            if (idx >= 0) selected_map_idx = idx;
        } else if (std::strcmp(k, "weapon_r_arm") == 0) {
            weapon_r_arm = std::atoi(v);
        } else if (std::strcmp(k, "weapon_l_arm") == 0) {
            weapon_l_arm = std::atoi(v);
        } else if (std::strcmp(k, "weapon_r_shd") == 0) {
            weapon_r_shd = std::atoi(v);
        } else if (std::strcmp(k, "weapon_l_shd") == 0) {
            weapon_l_shd = std::atoi(v);
        } else if (std::strcmp(k, "auto_board") == 0) {
            auto_board_on_start = (std::atoi(v) != 0);
        } else if (std::strcmp(k, "disable_autosave") == 0) {
            disable_story_autosave = (std::atoi(v) != 0);
        } else if (std::strcmp(k, "wave_mode") == 0) {
            wave_mode_enabled = (std::atoi(v) != 0);
        } else if (std::strcmp(k, "wave_endless") == 0) {
            wave_endless_mode = (std::atoi(v) != 0);
        } else if (std::strcmp(k, "wave_auto_resupply") == 0) {
            wave_auto_resupply = (std::atoi(v) != 0);
        } else if (std::strcmp(k, "wave_clear_vanilla") == 0) {
            wave_clear_vanilla = (std::atoi(v) != 0);
        } else if (std::strcmp(k, "show_combat_hud") == 0) {
            show_combat_hud = (std::atoi(v) != 0);
        }
    }
    std::fclose(f);

    // Sanitize illegal slot assignments against equipParam col[52..55]
    if (weapon_l_shd == 5200) {
        LOG_WARN("[Config] Sanitized illegal Left Shoulder weapon 5200 (Railgun is R-Shoulder only) -> 5100 (Missile Pod L)");
        weapon_l_shd = 5100;
    }
    if (weapon_l_arm == 5500 || weapon_l_arm == 5510 || weapon_l_arm == 5400) {
        LOG_WARN("[Config] Sanitized illegal Left Arm weapon %d -> 5010 (Machine Gun)", weapon_l_arm);
        weapon_l_arm = 5010;
    }
    if (weapon_r_arm == 5500 || weapon_r_arm == 5510) {
        weapon_l_arm = 255;
    }

    LOG_INFO("[Config] Loaded loadout.ini: map=Ch%03d preset=%s R_Arm=%d L_Arm=%d R_Shd=%d L_Shd=%d auto_board=%d no_save=%d",
             SelectedMap().chapter_id, SelectedWanzer().preset_id, weapon_r_arm, weapon_l_arm, weapon_r_shd, weapon_l_shd,
             auto_board_on_start ? 1 : 0, disable_story_autosave ? 1 : 0);
    return true;
}

bool ModConfig::SaveToDisk() const {
    if (mods_dir.empty()) return false;
    CreateDirectoryW(mods_dir.c_str(), nullptr);

    // 1. Plugin persistent config (mods/loadout.ini)
    std::wstring ini_path = mods_dir + L"\\loadout.ini";
    if (FILE* f = _wfopen(ini_path.c_str(), L"wb")) {
        std::fprintf(f,
                     "target_chapter=%d\n"
                     "preset_id=%s\n"
                     "weapon_r_arm=%d\n"
                     "weapon_l_arm=%d\n"
                     "weapon_r_shd=%d\n"
                     "weapon_l_shd=%d\n"
                     "auto_board=%d\n"
                     "disable_autosave=%d\n"
                     "wave_mode=%d\n"
                     "wave_endless=%d\n"
                     "wave_auto_resupply=%d\n"
                     "wave_clear_vanilla=%d\n"
                     "show_combat_hud=%d\n",
                     SelectedMap().chapter_id,
                     SelectedWanzer().preset_id,
                     weapon_r_arm,
                     weapon_l_arm,
                     weapon_r_shd,
                     weapon_l_shd,
                     auto_board_on_start ? 1 : 0,
                     disable_story_autosave ? 1 : 0,
                     wave_mode_enabled ? 1 : 0,
                     wave_endless_mode ? 1 : 0,
                     wave_auto_resupply ? 1 : 0,
                     wave_clear_vanilla ? 1 : 0,
                     show_combat_hud ? 1 : 0);
        std::fclose(f);
    } else {
        return false;
    }

    // 2. Companion runtime flags read by Lua MAIN_%03d_0000 Wave Skirmish controller
    std::wstring cfg_path = mods_dir + L"\\wanzer_runtime.cfg";
    if (FILE* f = _wfopen(cfg_path.c_str(), L"wb")) {
        std::fprintf(f,
                     "auto_board=%d\n"
                     "disable_autosave=%d\n"
                     "game_mode=%s\n"
                     "endless_mode=%d\n"
                     "auto_resupply=%d\n"
                     "clear_vanilla=%d\n",
                     auto_board_on_start ? 1 : 0,
                     disable_story_autosave ? 1 : 0,
                     wave_mode_enabled ? "wave" : "free",
                     wave_endless_mode ? 1 : 0,
                     wave_auto_resupply ? 1 : 0,
                     wave_clear_vanilla ? 1 : 0);
        std::fclose(f);
    }
    return true;
}

}  // namespace core
