#pragma once
#include <array>
#include <cstdint>
#include <string>

namespace core {

struct WanzerPresetOption {
    const char* preset_id;     // playerWapPlacementData col[2]
    const char* display_name;  // Human-readable name
    const char* entity_id;     // Internal wap00X entity
};

struct WeaponOption {
    int id;
    const char* label;
    bool is_shoulder;
};

struct MapOption {
    int chapter_id;
    const char* label;
    bool has_native_player_wap;
};

struct ModConfig {
    // Wanzer Free Battle selections (consumed in M2/M3)
    int selected_wanzer_idx = 0;
    int selected_map_idx = 11;  // Default: Ch130 (New Town: Main Street)
    int weapon_l_arm = 5010;    // Machine Gun
    int weapon_r_arm = 5300;    // Arm Shield
    int weapon_l_shd = 5200;    // Railgun
    int weapon_r_shd = 5100;    // Missile Pod
    bool auto_board_on_start = true;
    bool disable_story_autosave = true;

    // M1 Diagnostics & Runtime Override controls
    bool trace_file_io = true;
    bool enable_gdat_redirect = true;

    // Runtime paths (populated at startup)
    std::wstring game_bin_dir;
    std::wstring mods_dir;

    static ModConfig& Instance();
};

const WanzerPresetOption* GetWanzerPresets(size_t& count);
const WeaponOption* GetArmWeapons(size_t& count);
const WeaponOption* GetShoulderWeapons(size_t& count);
const MapOption* GetMapOptions(size_t& count);

}  // namespace core
