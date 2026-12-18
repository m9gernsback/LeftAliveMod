#pragma once
#include <cstdint>
#include <string>

namespace core {

struct WaveHudState {
    bool active = false;       // True while Lua wave controller is actively reporting
    int seq = 0;
    int chapter = 0;
    std::string mode;          // "wave" or "free"
    std::string state;         // "INIT", "PREPARE", "SPAWNING", "FIGHT", "INTERMISSION", "RESUPPLY", "VICTORY", "FREE_ROAM"
    int wave = 0;
    int max_wave = 5;
    int cycle = 1;
    std::string wave_title;
    int alive = 0;
    int total = 0;
    int kills = 0;
    int elapsed = 0;
    int countdown = 0;
    std::string boss_name;
    int boss_hp = -1;          // -1 = no boss active, 0..100 = percentage
    int resupply_count = 0;
    int wap_id = 9;
    int ammo_low = 0;          // 0 = OK, 1 = Primary empty, 2 = All empty
    bool has_waves = false;
};

class WaveBridge {
public:
    static WaveBridge& Instance();

    // Clears stale wave_state.txt from prior runs and stores mods directory path.
    void Initialize(const std::wstring& mods_dir);

    // Lightweight non-blocking poll (~150 ms cadence) called from DX11 Present loop.
    void PollStateIfDue();

    // Direct zero-I/O state push from hooked OutputDebugStringA ("LAMOD_HUD|...").
    bool UpdateFromCompactLine(const char* line);

    // Returns latest thread-safe snapshot for HUD & F8 UI rendering.
    WaveHudState GetState() const;

    // Sends a real-time command (RESUPPLY, NEXT_WAVE, RESTART, SPAWN_BOSS,
    // CLEAR_ENEMIES, START_WAVE, RELOAD_CFG) to the running Lua controller.
    bool SendCommand(const char* cmd, const char* toast_message = nullptr);

    // Returns true if a recent command toast should be displayed on HUD.
    bool GetActiveToast(std::string& out_message) const;

    uint64_t GetLastCommandSeq() const;

private:
    WaveBridge() = default;
};

}  // namespace core
