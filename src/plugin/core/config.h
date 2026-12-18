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
    bool two_handed;
};

struct MapOption {
    int chapter_id;
    const char* label;
    bool has_native_player_wap;
};

struct ModConfig {
    // Wanzer Free Battle selections (active in M2)
    int selected_wanzer_idx = 0;   // Default: Volk (playerWAP)
    int selected_map_idx = 0;      // Default: Ch010 (Plaza of Prayer - New Game)
    int weapon_r_arm = 5010;       // Slot 0: Right Arm (Machine Gun)
    int weapon_l_arm = 5300;       // Slot 1: Left Arm  (Arm Shield)
    int weapon_r_shd = 5200;       // Slot 2: Right Shoulder (Railgun)
    int weapon_l_shd = 5100;       // Slot 3: Left Shoulder  (Missile Pod L)
    bool auto_board_on_start = true;
    bool disable_story_autosave = true;

    // M4 Wave Skirmish Mode settings
    bool wave_mode_enabled = true;
    bool wave_endless_mode = true;
    bool wave_auto_resupply = true;
    bool wave_clear_vanilla = true;
    bool show_combat_hud = true;

    // Diagnostics & Runtime Override controls
    bool trace_file_io = true;
    bool enable_gdat_redirect = true;

    // Runtime paths (populated at startup)
    std::wstring game_bin_dir;
    std::wstring mods_dir;

    static ModConfig& Instance();

    bool LoadFromDisk();
    bool SaveToDisk() const;
    const WanzerPresetOption& SelectedWanzer() const;
    const MapOption& SelectedMap() const;
};

const WanzerPresetOption* GetWanzerPresets(size_t& count);
const WeaponOption* GetRightArmWeapons(size_t& count);
const WeaponOption* GetLeftArmWeapons(size_t& count);
const WeaponOption* GetRightShoulderWeapons(size_t& count);
const WeaponOption* GetLeftShoulderWeapons(size_t& count);
const MapOption* GetMapOptions(size_t& count);

}  // namespace core
