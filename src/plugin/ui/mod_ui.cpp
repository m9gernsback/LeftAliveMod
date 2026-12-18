#include "ui/mod_ui.h"

#include <imgui.h>
#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <string>

#include "core/config.h"
#include "core/gdat_patcher.h"
#include "core/logger.h"
#include "core/wave_bridge.h"
#include "hooks/dx11_overlay.h"
#include "hooks/file_hook.h"
#include "hooks/luajit_probe.h"

namespace ui {

static std::string g_ui_feedback;
static std::string g_ui_hint;
static bool g_ui_feedback_ok = true;

static void FormatTimerMMSS(int total_sec, char* buf, size_t buf_sz) {
    if (total_sec < 0) total_sec = 0;
    int mins = total_sec / 60;
    int secs = total_sec % 60;
    std::snprintf(buf, buf_sz, "%02d:%02d", mins, secs);
}

void RenderStartupToast() {
    ImGui::SetNextWindowPos(ImVec2(16.0f, 16.0f), ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.76f);
    constexpr ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
        ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoInputs;
    if (ImGui::Begin("##LeftAliveModToast", nullptr, flags)) {
        ImGui::TextColored(ImVec4(0.4f, 0.95f, 1.0f, 1.0f), "LeftAliveMod v0.4 (M4 Wave Skirmish)");
        ImGui::SameLine();
        if (core::ModArchiveManager::Instance().IsLoaded()) {
            const auto& cfg = core::ModConfig::Instance();
            ImGui::TextColored(ImVec4(0.35f, 1.0f, 0.55f, 1.0f),
                               "[Ch%03d | %s]",
                               cfg.SelectedMap().chapter_id,
                               cfg.wave_mode_enabled ? "WAVE MODE" : "FREE ROAM");
            ImGui::SameLine();
        }
        ImGui::TextDisabled("| F8 Hangar & Waves  |  F9 Resupply  |  F10 Next Wave  |  F11 Restart");
    }
    ImGui::End();
}

void RenderWaveCombatHud() {
    const auto& cfg = core::ModConfig::Instance();
    const auto st = core::WaveBridge::Instance().GetState();
    const ImVec2 disp = ImGui::GetIO().DisplaySize;

    constexpr ImGuiWindowFlags hud_flags =
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
        ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoInputs;

    // 1. Top-Center Tactical Wave Combat HUD (only while mission Lua controller is live)
    if (cfg.show_combat_hud && st.active) {
        ImGui::SetNextWindowPos(ImVec2(disp.x * 0.5f, 14.0f), ImGuiCond_Always, ImVec2(0.5f, 0.0f));
        ImGui::SetNextWindowBgAlpha(0.76f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 6.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14.0f, 8.0f));
        if (ImGui::Begin("##LeftAliveWaveHud", nullptr, hud_flags)) {
            char timer_buf[16] = {};
            FormatTimerMMSS(st.elapsed, timer_buf, sizeof(timer_buf));

            if (st.mode == "wave") {
                if (st.cycle > 1) {
                    ImGui::TextColored(ImVec4(1.0f, 0.80f, 0.25f, 1.0f), "[CYCLE %d]", st.cycle);
                    ImGui::SameLine();
                }
                ImGui::TextColored(ImVec4(0.40f, 0.95f, 1.0f, 1.0f),
                                   "WAVE %d / %d",
                                   std::max(1, st.wave),
                                   std::max(1, st.max_wave));
                ImGui::SameLine();
                ImGui::TextDisabled("|");
                ImGui::SameLine();
                ImGui::TextColored(ImVec4(0.98f, 0.90f, 0.48f, 1.0f), "%s", st.wave_title.c_str());
                ImGui::SameLine();
                ImGui::TextDisabled("|");
                ImGui::SameLine();
                ImGui::Text("KILLS: %d", st.kills);
                ImGui::SameLine();
                ImGui::TextDisabled("|");
                ImGui::SameLine();
                ImGui::Text("TIME: %s", timer_buf);
                ImGui::SameLine();
                ImGui::TextDisabled("|");
                ImGui::SameLine();
                ImGui::TextDisabled("Ch%03d", st.chapter);

                // Hostiles remaining progress bar during active combat
                if (st.state == "FIGHT" || st.state == "SPAWNING" || st.state == "ADD_GRP" || st.state == "ENGAGE") {
                    float frac = (st.total > 0)
                                     ? std::clamp(static_cast<float>(st.alive) / static_cast<float>(st.total), 0.0f, 1.0f)
                                     : 0.0f;
                    char overlay_txt[64] = {};
                    std::snprintf(overlay_txt, sizeof(overlay_txt),
                                  "HOSTILES REMAINING: %d / %d", st.alive, st.total);
                    ImGui::PushStyleColor(ImGuiCol_PlotHistogram, ImVec4(0.88f, 0.30f, 0.20f, 0.95f));
                    ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0.16f, 0.18f, 0.22f, 0.90f));
                    ImGui::ProgressBar(frac, ImVec2(480.0f, 18.0f), overlay_txt);
                    ImGui::PopStyleColor(2);
                } else if (st.state == "PREPARE" || st.state == "INTERMISSION") {
                    ImGui::TextColored(ImVec4(0.35f, 1.0f, 0.55f, 1.0f),
                                       ">> %s  (Deploying in %ds...)",
                                       st.wave_title.c_str(),
                                       std::max(0, st.countdown));
                } else if (st.state == "BOOT" || st.state == "SPAWN_WAP") {
                    ImGui::TextColored(ImVec4(0.45f, 0.90f, 1.0f, 1.0f),
                                       ">> %s", st.wave_title.c_str());
                } else if (st.state == "RESUPPLY") {
                    ImGui::TextColored(ImVec4(0.45f, 0.90f, 1.0f, 1.0f),
                                       ">> AIRDROPPING FRESH FULL-AMMO WANZER...");
                } else if (st.state == "VICTORY") {
                    ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.25f, 1.0f),
                                       ">> VICTORY! All Waves Cleared | Total Kills: %d | Time: %s | Press F11 to Replay",
                                       st.kills, timer_buf);
                }

                // Dedicated Svarog Boss HP Bar on Wave 5
                if (st.boss_hp >= 0 && !st.boss_name.empty()) {
                    float boss_frac = std::clamp(static_cast<float>(st.boss_hp) / 100.0f, 0.0f, 1.0f);
                    char boss_txt[96] = {};
                    std::snprintf(boss_txt, sizeof(boss_txt),
                                  "BOSS: %s  [%d%%]", st.boss_name.c_str(), st.boss_hp);
                    ImGui::PushStyleColor(ImGuiCol_PlotHistogram, ImVec4(0.85f, 0.12f, 0.18f, 0.98f));
                    ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0.24f, 0.08f, 0.10f, 0.92f));
                    ImGui::ProgressBar(boss_frac, ImVec2(480.0f, 20.0f), boss_txt);
                    ImGui::PopStyleColor(2);
                }
            } else {
                ImGui::TextColored(ImVec4(0.40f, 0.95f, 1.0f, 1.0f), "FREE ROAM SANDBOX");
                ImGui::SameLine();
                ImGui::TextDisabled("| Ch%03d | TIME: %s | Resupplies: %d",
                                    st.chapter, timer_buf, st.resupply_count);
                if (st.has_waves) {
                    ImGui::SameLine();
                    ImGui::TextColored(ImVec4(0.95f, 0.85f, 0.40f, 1.0f), "| Press F10 to Start Waves");
                }
            }

            if (st.ammo_low > 0) {
                ImGui::TextColored(ImVec4(1.0f, 0.65f, 0.15f, 1.0f),
                                   "[!] %s - Press F9 to Deploy Fresh Resupply Wanzer!",
                                   st.ammo_low >= 2 ? "ALL WEAPONS EMPTY" : "PRIMARY WEAPON LOW/EMPTY");
            }

            ImGui::TextDisabled("[F8] Hangar & Waves   [F9] Resupply Mech (#%d)   [F10] Next Wave   [F11] Restart",
                                st.resupply_count);
        }
        ImGui::End();
        ImGui::PopStyleVar(2);
    }

    // 2. Top-Right Hotkey / Command Confirmation Toast
    std::string toast;
    if (core::WaveBridge::Instance().GetActiveToast(toast)) {
        ImGui::SetNextWindowPos(ImVec2(disp.x - 16.0f, 16.0f), ImGuiCond_Always, ImVec2(1.0f, 0.0f));
        ImGui::SetNextWindowBgAlpha(0.82f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 5.0f);
        if (ImGui::Begin("##LeftAliveWaveToast", nullptr, hud_flags)) {
            ImGui::TextColored(ImVec4(0.35f, 1.0f, 0.60f, 1.0f), "%s", toast.c_str());
        }
        ImGui::End();
        ImGui::PopStyleVar();
    }
}

static bool RenderWeaponCombo(const char* label,
                              int& weapon_id,
                              const core::WeaponOption* list,
                              size_t count,
                              bool* out_is_two_handed = nullptr) {
    const char* preview = "(Custom ID)";
    for (size_t i = 0; i < count; ++i) {
        if (list[i].id == weapon_id) {
            preview = list[i].label;
            break;
        }
    }
    bool changed = false;
    if (ImGui::BeginCombo(label, preview)) {
        for (size_t i = 0; i < count; ++i) {
            const bool selected = (list[i].id == weapon_id);
            if (ImGui::Selectable(list[i].label, selected)) {
                weapon_id = list[i].id;
                changed = true;
                if (out_is_two_handed) *out_is_two_handed = list[i].two_handed;
            }
            if (selected) ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    }
    return changed;
}

static void SelectMapByChapterId(int chapter_id) {
    size_t count = 0;
    const auto* maps = core::GetMapOptions(count);
    for (size_t i = 0; i < count; ++i) {
        if (maps[i].chapter_id == chapter_id) {
            core::ModConfig::Instance().selected_map_idx = static_cast<int>(i);
            return;
        }
    }
}

static void ApplyAndReport() {
    auto res = core::ModArchiveManager::Instance().ApplyCurrentLoadout(true);
    // Notify any active mission Lua script to reload runtime mode flags immediately
    core::WaveBridge::Instance().SendCommand("RELOAD_CFG");

    g_ui_feedback_ok = res.ok;
    g_ui_feedback = res.message;

    if (!res.ok) {
        g_ui_hint = "Mod archive not loaded; check mods\\GxArchivedFile004.mod.dat.";
    } else if (res.mission_param_ram_patched > 0) {
        char buf[220] = {};
        std::snprintf(buf, sizeof(buf),
                      "Live RAM patched! Return to Title Menu -> 'New Game' to launch Ch%03d in %s.",
                      res.target_chapter_id,
                      core::ModConfig::Instance().wave_mode_enabled ? "Wave Skirmish" : "Free Roam");
        g_ui_hint = buf;
    } else {
        char buf[220] = {};
        std::snprintf(buf, sizeof(buf),
                      "Saved to disk & ReadFile overlay for Ch%03d. Click 'New Game' to launch.",
                      res.target_chapter_id);
        g_ui_hint = buf;
    }
}

static void RenderWaveSkirmishTab() {
    auto& cfg = core::ModConfig::Instance();
    const auto st = core::WaveBridge::Instance().GetState();

    ImGui::TextColored(ImVec4(0.40f, 0.95f, 1.0f, 1.0f),
                       "M4 Wave Skirmish Controller (5 Escalating Waves + Boss Svarog + Endless Loop)");
    ImGui::TextDisabled("All 15 combat chapters support 5-Wave Skirmish with 4 rotating resupply Wanzers & 3x ammo.");
    ImGui::Separator();

    // 1. Live Battle Telemetry
    ImGui::TextColored(ImVec4(0.95f, 0.85f, 0.40f, 1.0f), "1. Live Mission Status:");
    if (st.active) {
        char timer_buf[16] = {};
        FormatTimerMMSS(st.elapsed, timer_buf, sizeof(timer_buf));
        ImGui::TextColored(ImVec4(0.35f, 1.0f, 0.55f, 1.0f),
                           "ACTIVE on Ch%03d | Mode: %s | State: %s | Cycle: %d",
                           st.chapter, st.mode.c_str(), st.state.c_str(), st.cycle);
        ImGui::Text("Wave: %d / %d (%s) | Hostiles: %d / %d | Total Kills: %d | Time: %s | Resupplies: %d",
                    st.wave, st.max_wave, st.wave_title.c_str(),
                    st.alive, st.total, st.kills, timer_buf, st.resupply_count);
        if (st.boss_hp >= 0 && !st.boss_name.empty()) {
            ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.35f, 1.0f),
                               "Active Boss: %s (%d%% HP)", st.boss_name.c_str(), st.boss_hp);
        }
    } else {
        ImGui::TextDisabled("No active mission detected (enter any chapter via 'New Game' to start Wave Skirmish).");
    }

    ImGui::Spacing();
    ImGui::Separator();

    // 2. Real-time Tactical Commands
    ImGui::TextColored(ImVec4(0.95f, 0.85f, 0.40f, 1.0f), "2. Live Tactical Commands (Instant IPC):");

    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.16f, 0.48f, 0.68f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.22f, 0.60f, 0.82f, 1.0f));
    if (ImGui::Button("[F9] Resupply Fresh Wanzer", ImVec2(220, 32))) {
        core::WaveBridge::Instance().SendCommand("RESUPPLY", "[F9] Deploying Fresh Resupply Wanzer...");
    }
    ImGui::PopStyleColor(2);

    ImGui::SameLine();
    if (ImGui::Button("[F10] Skip / Next Wave", ImVec2(190, 32))) {
        core::WaveBridge::Instance().SendCommand("NEXT_WAVE", "[F10] Advancing to Next Wave...");
    }

    ImGui::SameLine();
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.62f, 0.18f, 0.18f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.78f, 0.24f, 0.24f, 1.0f));
    if (ImGui::Button("Summon Boss Svarog Now", ImVec2(210, 32))) {
        core::WaveBridge::Instance().SendCommand("SPAWN_BOSS", "Summoning Final Boss Svarog (Wave 5)!");
    }
    ImGui::PopStyleColor(2);

    if (ImGui::Button("[F11] Restart From Wave 1", ImVec2(220, 30))) {
        core::WaveBridge::Instance().SendCommand("RESTART", "[F11] Restarting Wave Skirmish (Wave 1)...");
    }
    ImGui::SameLine();
    if (ImGui::Button("Start Wave Mode (From Free Roam)", ImVec2(240, 30))) {
        core::WaveBridge::Instance().SendCommand("START_WAVE", "Starting Wave Skirmish (Wave 1)!");
    }
    ImGui::SameLine();
    if (ImGui::Button("Clear All Enemies", ImVec2(160, 30))) {
        core::WaveBridge::Instance().SendCommand("CLEAR_ENEMIES", "Cleared All Active Wave Enemies.");
    }

    ImGui::Spacing();
    ImGui::Separator();

    // 3. Wave Mode Options (persisted to loadout.ini + wanzer_runtime.cfg)
    ImGui::TextColored(ImVec4(0.95f, 0.85f, 0.40f, 1.0f), "3. Wave Mode Settings:");
    bool dirty = false;
    dirty |= ImGui::Checkbox("Enable Wave Skirmish Mode on Mission Start (uncheck for Free Roam)", &cfg.wave_mode_enabled);
    dirty |= ImGui::Checkbox("Endless Mode (Loop to Cycle 2+ after defeating Boss Svarog)", &cfg.wave_endless_mode);
    dirty |= ImGui::Checkbox("Auto-Resupply Fresh Full-HP/Ammo Wanzer Between Waves", &cfg.wave_auto_resupply);
    dirty |= ImGui::Checkbox("Clear Vanilla Map Patrols on Wave Start (Pure Arena Mode)", &cfg.wave_clear_vanilla);
    dirty |= ImGui::Checkbox("Show On-Screen Tactical Combat HUD", &cfg.show_combat_hud);

    if (dirty || ImGui::Button("Save Wave Settings & Sync Live", ImVec2(260, 28))) {
        cfg.SaveToDisk();
        core::WaveBridge::Instance().SendCommand("RELOAD_CFG", "Synced Wave Mode Settings.");
    }

    ImGui::Spacing();
    ImGui::Separator();

    // 4. Wave Composition Reference Table
    ImGui::TextColored(ImVec4(0.95f, 0.85f, 0.40f, 1.0f), "4. 5-Wave Escalation Roster:");
    if (ImGui::BeginTable("WaveRoster", 3, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg)) {
        ImGui::TableSetupColumn("Wave", ImGuiTableColumnFlags_WidthFixed, 70.0f);
        ImGui::TableSetupColumn("Codename", ImGuiTableColumnFlags_WidthFixed, 175.0f);
        ImGui::TableSetupColumn("Enemy Composition");
        ImGui::TableHeadersRow();

        static const char* kRoster[5][3] = {
            {"Wave 1", "Recon Vanguard",      "3x Assault Troopers + 1x Elite Soldier + 1x Attack Drone"},
            {"Wave 2", "Armored Column",      "2x Main Battle Tanks (tank01) + 3x Elite Anti-Armor Troopers"},
            {"Wave 3", "Wanzer Squadron",     "2x Enemy Wanzers (Zhelanie Green + Black) + 2x Elite Escorts"},
            {"Wave 4", "Heavy Assault Force", "2x Heavy Wanzers (Volk + Zhelanie Black) + 2x Tanks + 1x Drone"},
            {"Wave 5", "Boss: Svarog",        "Final Boss Svarog (Red on Ch130 / Black elsewhere) + Wanzer Escorts"},
        };
        for (int i = 0; i < 5; ++i) {
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            if (st.active && st.wave == i + 1) {
                ImGui::TextColored(ImVec4(0.35f, 1.0f, 0.55f, 1.0f), ">> %s", kRoster[i][0]);
            } else {
                ImGui::TextUnformatted(kRoster[i][0]);
            }
            ImGui::TableSetColumnIndex(1);
            ImGui::TextUnformatted(kRoster[i][1]);
            ImGui::TableSetColumnIndex(2);
            ImGui::TextUnformatted(kRoster[i][2]);
        }
        ImGui::EndTable();
    }
}

static void RenderHangarTab() {
    auto& cfg = core::ModConfig::Instance();
    auto& mgr = core::ModArchiveManager::Instance();

    if (mgr.IsLoaded()) {
        ImGui::TextColored(ImVec4(0.35f, 1.0f, 0.55f, 1.0f),
                           "M4 Patch Active: %zu/16 maps (15 Wave-Ready) | F9 Resupply | 3x Ammo | Map Redirect: %s",
                           mgr.GetTrackedSlotCount(),
                           mgr.HasMissionParamSlot() ? "READY" : "OFF");
    } else {
        ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.35f, 1.0f),
                           "M4 Patch Not Found: mods\\GxArchivedFile004.mod.dat missing!");
    }
    ImGui::TextDisabled("Pick Battle Map + Mode + Wanzer + 4 Weapons -> Apply -> Title 'New Game' (story saves protected).");
    ImGui::Separator();

    // 1. Battle Map / Chapter Selector
    size_t map_cnt = 0;
    const auto* maps = core::GetMapOptions(map_cnt);
    if (cfg.selected_map_idx < 0 || static_cast<size_t>(cfg.selected_map_idx) >= map_cnt) {
        cfg.selected_map_idx = 0;
    }
    ImGui::TextColored(ImVec4(0.95f, 0.85f, 0.4f, 1.0f), "1. Battle Map & Mode (New Game Target):");
    if (ImGui::BeginCombo("Target Chapter", maps[cfg.selected_map_idx].label)) {
        for (size_t i = 0; i < map_cnt; ++i) {
            bool sel = (static_cast<int>(i) == cfg.selected_map_idx);
            if (ImGui::Selectable(maps[i].label, sel)) {
                cfg.selected_map_idx = static_cast<int>(i);
            }
            if (sel) ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    }
    ImGui::Text("Quick Maps:");
    ImGui::SameLine();
    if (ImGui::SmallButton("Ch010 Plaza"))    { SelectMapByChapterId(10);  ApplyAndReport(); }
    ImGui::SameLine();
    if (ImGui::SmallButton("Ch021 Slum War")) { SelectMapByChapterId(21);  ApplyAndReport(); }
    ImGui::SameLine();
    if (ImGui::SmallButton("Ch040 Repkin"))   { SelectMapByChapterId(40);  ApplyAndReport(); }
    ImGui::SameLine();
    if (ImGui::SmallButton("Ch130 Main St"))  { SelectMapByChapterId(130); ApplyAndReport(); }
    ImGui::SameLine();
    if (ImGui::SmallButton("Ch141 Svarog"))   { SelectMapByChapterId(141); ApplyAndReport(); }

    ImGui::Checkbox("Wave Skirmish Mode (5 Waves + Svarog Boss)", &cfg.wave_mode_enabled);
    ImGui::SameLine();
    ImGui::Checkbox("Endless Loop", &cfg.wave_endless_mode);
    ImGui::SameLine();
    ImGui::Checkbox("Auto-Resupply", &cfg.wave_auto_resupply);

    if (maps[cfg.selected_map_idx].chapter_id == 20) {
        ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.35f, 1.0f),
                           "  [Note] Ch020 has no vanilla enemy spawn points -> runs in Free Roam mode.");
    } else if (!maps[cfg.selected_map_idx].has_native_player_wap) {
        ImGui::TextColored(ImVec4(0.55f, 0.90f, 1.0f, 1.0f),
                           "  [M4 Wave Arena] Native pedestrian map upgraded with Wanzer + 5-Wave Skirmish!");
    }

    ImGui::Separator();

    // 2. Quick Loadout Presets & Wanzer Frame Selector
    ImGui::TextColored(ImVec4(0.95f, 0.85f, 0.4f, 1.0f), "2. Wanzer Frame & 4-Slot Armament (3x Ammo Active):");
    ImGui::Text("Quick Builds:");
    ImGui::SameLine();
    if (ImGui::SmallButton("Volk Balanced")) {
        cfg.selected_wanzer_idx = 0;  // Volk
        cfg.weapon_r_arm = 5010;
        cfg.weapon_l_arm = 5300;
        cfg.weapon_r_shd = 5200;
        cfg.weapon_l_shd = 5100;
        ApplyAndReport();
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("Zenith Dual-Rifle")) {
        cfg.selected_wanzer_idx = 1;  // Zenith HW2
        cfg.weapon_r_arm = 5030;
        cfg.weapon_l_arm = 5030;
        cfg.weapon_r_shd = 5211;
        cfg.weapon_l_shd = 5100;
        ApplyAndReport();
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("Zhelanie Heavy")) {
        cfg.selected_wanzer_idx = 2;  // Zhelanie P3
        cfg.weapon_r_arm = 5510;      // Bazooka [2H]
        cfg.weapon_l_arm = 255;       // Empty
        cfg.weapon_r_shd = 5231;      // Grenade R
        cfg.weapon_l_shd = 5220;      // Rocket L
        ApplyAndReport();
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("Arcade Infinite")) {
        cfg.selected_wanzer_idx = 0;  // Volk
        cfg.weapon_r_arm = 5000;      // 9999 MG
        cfg.weapon_l_arm = 5419;      // 999 Pile Bunker
        cfg.weapon_r_shd = 5200;      // Railgun
        cfg.weapon_l_shd = 5210;      // Gatling L
        ApplyAndReport();
    }

    size_t wap_cnt = 0;
    const auto* waps = core::GetWanzerPresets(wap_cnt);
    if (cfg.selected_wanzer_idx < 0 || static_cast<size_t>(cfg.selected_wanzer_idx) >= wap_cnt) {
        cfg.selected_wanzer_idx = 0;
    }
    if (ImGui::BeginCombo("Wanzer Frame", waps[cfg.selected_wanzer_idx].display_name)) {
        for (size_t i = 0; i < wap_cnt; ++i) {
            bool sel = (static_cast<int>(i) == cfg.selected_wanzer_idx);
            if (ImGui::Selectable(waps[i].display_name, sel)) {
                cfg.selected_wanzer_idx = static_cast<int>(i);
            }
            if (sel) ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    }
    ImGui::TextDisabled("  Preset ID: %s | Entity: %s",
                        waps[cfg.selected_wanzer_idx].preset_id,
                        waps[cfg.selected_wanzer_idx].entity_id);

    size_t rarm_cnt = 0, larm_cnt = 0, rshd_cnt = 0, lshd_cnt = 0;
    const auto* rarms = core::GetRightArmWeapons(rarm_cnt);
    const auto* larms = core::GetLeftArmWeapons(larm_cnt);
    const auto* rshds = core::GetRightShoulderWeapons(rshd_cnt);
    const auto* lshds = core::GetLeftShoulderWeapons(lshd_cnt);

    bool picked_2h = false;
    if (RenderWeaponCombo("Slot 0 - Right Arm", cfg.weapon_r_arm, rarms, rarm_cnt, &picked_2h)) {
        if (picked_2h) {
            cfg.weapon_l_arm = 255;  // Two-handed weapon clears Left Arm automatically
        }
    }
    RenderWeaponCombo("Slot 1 - Left Arm", cfg.weapon_l_arm, larms, larm_cnt);
    RenderWeaponCombo("Slot 2 - Right Shoulder", cfg.weapon_r_shd, rshds, rshd_cnt);
    RenderWeaponCombo("Slot 3 - Left Shoulder", cfg.weapon_l_shd, lshds, lshd_cnt);
    ImGui::TextDisabled("  Note: Railgun (5200) is Right-Shoulder only (unlocked for all frames). Press F9 anytime to resupply.");

    ImGui::Spacing();
    ImGui::Separator();

    ImGui::Checkbox("Auto-board Wanzer on start (l_rideWap)", &cfg.auto_board_on_start);
    ImGui::SameLine();
    ImGui::Checkbox("Disable Story Auto-Save", &cfg.disable_story_autosave);
    ImGui::SameLine();
    ImGui::Checkbox("Combat HUD", &cfg.show_combat_hud);

    ImGui::Spacing();
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.15f, 0.52f, 0.28f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.20f, 0.65f, 0.35f, 1.0f));
    if (ImGui::Button("Apply Map & Loadout Now (Hot-Swap + Save)", ImVec2(360, 34))) {
        ApplyAndReport();
    }
    ImGui::PopStyleColor(2);

    ImGui::SameLine();
    ImGui::TextDisabled("Overlays: %zu | RAM mp: %zu",
                        mgr.GetOverlayHitCount(),
                        mgr.GetLastRamMissionParamPatched());

    if (!g_ui_feedback.empty()) {
        ImGui::TextColored(
            g_ui_feedback_ok ? ImVec4(0.35f, 1.0f, 0.55f, 1.0f) : ImVec4(1.0f, 0.55f, 0.3f, 1.0f),
            "%s", g_ui_feedback.c_str());
        if (!g_ui_hint.empty()) {
            ImGui::TextWrapped("%s", g_ui_hint.c_str());
        }
    } else {
        ImGui::TextDisabled("Status: %s", mgr.GetLastApplyStatus().c_str());
    }
}

static void RenderDiagnosticsTab() {
    auto& cfg = core::ModConfig::Instance();
    auto& mgr = core::ModArchiveManager::Instance();
    const auto st = core::WaveBridge::Instance().GetState();

    ImGui::TextColored(ImVec4(0.4f, 0.9f, 1.0f, 1.0f), "File I/O, GDAT Redirect & Wave IPC [M4]");
    ImGui::Checkbox("Trace Game Resource Opens (CreateFileW/A)", &cfg.trace_file_io);
    ImGui::SameLine();
    ImGui::Checkbox("Redirect GxArchivedFile004.dat -> mods/", &cfg.enable_gdat_redirect);
    ImGui::Text("Traced: %zu | Redirected: %zu | Mod004 Reads: %zu | Overlays: %zu | mp RAM: %zu | WaveIPC: %s (seq=%d, cmd=%llu)",
                hooks::GetTotalFileTraceCount(),
                hooks::GetRedirectedFileCount(),
                hooks::GetModArchiveReadCount(),
                mgr.GetOverlayHitCount(),
                mgr.GetLastRamMissionParamPatched(),
                st.active ? "LIVE" : "IDLE",
                st.seq,
                static_cast<unsigned long long>(core::WaveBridge::Instance().GetLastCommandSeq()));

    if (ImGui::BeginChild("FileTraceBox", ImVec2(0, 140), true)) {
        auto traces = hooks::GetRecentFileTraces();
        for (const auto& t : traces) {
            if (t.redirected) {
                ImGui::TextColored(ImVec4(0.3f, 1.0f, 0.5f, 1.0f), "[REDIR][%s] %s",
                                   t.succeeded ? "OK" : "FAIL", t.path.c_str());
            } else {
                ImGui::Text("[%s] %s", t.succeeded ? "OK" : "MISS", t.path.c_str());
            }
        }
    }
    ImGui::EndChild();

    ImGui::Spacing();
    ImGui::Separator();

    ImGui::TextColored(ImVec4(0.4f, 0.9f, 1.0f, 1.0f), "Decrypted .link / LuaJIT 2.0.4 Probe");
    if (ImGui::Button("Re-Scan Memory Now")) {
        hooks::RunLuaJitAndEngineProbe();
    }
    ImGui::SameLine();
    ImGui::TextDisabled(hooks::HasProbeCompleted() ? "(Scan complete)" : "(Pending...)");

    if (ImGui::BeginTable("ProbeTable", 5, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY, ImVec2(0, 180))) {
        ImGui::TableSetupColumn("Anchor");
        ImGui::TableSetupColumn("Str RVA");
        ImGui::TableSetupColumn("Xrefs");
        ImGui::TableSetupColumn("First Xref RVA");
        ImGui::TableSetupColumn("Func Start RVA");
        ImGui::TableHeadersRow();

        auto results = hooks::GetProbeResults();
        for (const auto& r : results) {
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::TextUnformatted(r.label.c_str());
            ImGui::TableSetColumnIndex(1);
            ImGui::Text("0x%08llx", static_cast<unsigned long long>(r.string_rva));
            ImGui::TableSetColumnIndex(2);
            ImGui::Text("%zu", r.total_xrefs);
            ImGui::TableSetColumnIndex(3);
            if (r.first_xref_rva)
                ImGui::TextColored(ImVec4(0.3f, 1.0f, 0.5f, 1.0f), "0x%08llx", static_cast<unsigned long long>(r.first_xref_rva));
            else
                ImGui::TextDisabled("-");
            ImGui::TableSetColumnIndex(4);
            if (r.first_func_rva)
                ImGui::Text("0x%08llx", static_cast<unsigned long long>(r.first_func_rva));
            else
                ImGui::TextDisabled("-");
        }
        ImGui::EndTable();
    }
}

static void RenderLogTab() {
    if (ImGui::Button("Clear Display Buffer")) {
        core::Logger::Instance().ClearBuffer();
    }
    ImGui::Separator();
    if (ImGui::BeginChild("LogScroll", ImVec2(0, 0), true, ImGuiWindowFlags_HorizontalScrollbar)) {
        auto lines = core::Logger::Instance().GetRecentLines();
        for (const auto& line : lines) {
            ImGui::TextUnformatted(line.c_str());
        }
        if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY()) {
            ImGui::SetScrollHereY(1.0f);
        }
    }
    ImGui::EndChild();
}

void RenderModOverlay() {
    ImGui::SetNextWindowSize(ImVec2(820, 680), ImGuiCond_FirstUseEver);
    bool open = hooks::IsOverlayVisible();
    if (ImGui::Begin("LeftAliveMod - Wanzer Wave Skirmish [M4]", &open)) {
        if (ImGui::BeginTabBar("MainTabs")) {
            if (ImGui::BeginTabItem("Wanzer Hangar [M4]")) {
                RenderHangarTab();
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Wave Skirmish [M4]")) {
                RenderWaveSkirmishTab();
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Diagnostics")) {
                RenderDiagnosticsTab();
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Live Log")) {
                RenderLogTab();
                ImGui::EndTabItem();
            }
            ImGui::EndTabBar();
        }
    }
    ImGui::End();
    if (!open) {
        hooks::SetOverlayVisible(false);
    }
}

}  // namespace ui
