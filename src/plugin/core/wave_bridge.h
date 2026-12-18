#pragma once
#include <cstdint>
#include <string>

namespace core {

struct WaveHudState {
    bool active = false;       // True while Lua wave controller is actively reporting
    uint64_t sid = 0;          // Session ID (mission launch timestamp) to separate back-to-back runs
    int seq = 0;
    int chapter = 0;
    std::string mode;          // "wave" or "free"
    std::string state;         // "BOOT", "SPAWN_WAP", "PREPARE", "SPAWNING", "ADD_GRP", "ENGAGE", "FIGHT", "INTERMISSION", "RESUPPLY", "VICTORY", "FREE_ROAM"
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

// Thread-local flag set during our own SEH-guarded MEM_PRIVATE heap scans so
// the VEH crash logger ignores expected guarded page faults inside our scanner.
bool IsCurrentThreadInModHeapScan();
void SetCurrentThreadInModHeapScan(bool active);

class WaveBridge {
public:
    static WaveBridge& Instance();

    // Clears stale wave_state.txt, stores mods directory, and starts zero-IO RAM watcher thread.
    void Initialize(const std::wstring& mods_dir);
    void Shutdown();

    // Lightweight non-blocking poll (~150 ms cadence) called from DX11 Present loop.
    void PollStateIfDue();

    // Direct zero-I/O state push from hooked OutputDebugStringA or RAM signature scan.
    bool UpdateFromCompactLine(const char* line);

    // Scans MEM_PRIVATE RW heaps for the highest-seq "LAMOD_WSTATE_V1|...|END#" Lua string
    // and updates HUD state (works even when game strips Lua `io` and `l_debugDrawString`).
    bool ScanHeapForLatestWaveState(bool log_summary = false);

    // Clears cached Lua heap pointer & active HUD when switching chapters in-game.
    void NotifyMapChange(int new_chapter);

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
