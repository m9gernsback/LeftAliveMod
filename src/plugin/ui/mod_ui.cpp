#include "ui/mod_ui.h"

#include <imgui.h>
#include <windows.h>

#include <cstdio>
#include <string>

#include "core/config.h"
#include "core/gdat_patcher.h"
#include "core/logger.h"
#include "hooks/dx11_overlay.h"
#include "hooks/file_hook.h"
#include "hooks/luajit_probe.h"

namespace ui {

static std::string g_ui_feedback;
static bool g_ui_feedback_ok = true;

void RenderStartupToast() {
    ImGui::SetNextWindowPos(ImVec2(16.0f, 16.0f), ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.72f);
    constexpr ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
        ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoInputs;
    if (ImGui::Begin("##LeftAliveModToast", nullptr, flags)) {
        ImGui::TextColored(ImVec4(0.4f, 0.95f, 1.0f, 1.0f), "LeftAliveMod v0.2 (M2)");
        ImGui::SameLine();
        if (core::ModArchiveManager::Instance().IsLoaded()) {
            ImGui::TextColored(ImVec4(0.35f, 1.0f, 0.55f, 1.0f), "[Patch Active]");
            ImGui::SameLine();
        }
        ImGui::TextDisabled("| Press F8 for Wanzer Hangar");
    }
    ImGui::End();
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

static void ApplyAndReport() {
    auto res = core::ModArchiveManager::Instance().ApplyCurrentLoadout(true);
    g_ui_feedback_ok = res.ok;
    g_ui_feedback = res.message;
}

static void RenderHangarTab() {
    auto& cfg = core::ModConfig::Instance();
    auto& mgr = core::ModArchiveManager::Instance();

    if (mgr.IsLoaded()) {
        ImGui::TextColored(ImVec4(0.35f, 1.0f, 0.55f, 1.0f),
                           "M2 Patch Active: %zu Wanzer chapters ready (Ch010 New Game + Ch030/060~140)",
                           mgr.GetTrackedSlotCount());
    } else {
        ImGui::TextColored(ImVec4(1.0f, 0.45f, 0.35f, 1.0f),
                           "M2 Patch Not Found: mods\\GxArchivedFile004.mod.dat missing!");
    }
    ImGui::TextDisabled("Tip: Configure chassis & weapons below, click Apply, then start New Game (Ch010) or load any Wanzer chapter.");
    ImGui::Separator();

    // Quick Loadout Presets
    ImGui::Text("Quick Presets:");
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

    ImGui::Spacing();

    // 1. Wanzer Preset selector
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

    ImGui::Spacing();
    ImGui::Text("4-Slot Armament Loadout (Validated against equipParam):");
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
    ImGui::TextDisabled("  Note: Railgun (5200) is Right-Shoulder only (unlocked for all frames).");

    ImGui::Spacing();
    ImGui::Separator();

    ImGui::Checkbox("Auto-board Wanzer on mission start (l_rideWap)", &cfg.auto_board_on_start);
    ImGui::Checkbox("Disable Story Auto-Save (Protect main save)", &cfg.disable_story_autosave);

    ImGui::Spacing();
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.15f, 0.52f, 0.28f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.20f, 0.65f, 0.35f, 1.0f));
    if (ImGui::Button("Apply Loadout Now (Hot-Swap + Save)", ImVec2(320, 34))) {
        ApplyAndReport();
    }
    ImGui::PopStyleColor(2);

    ImGui::SameLine();
    ImGui::TextDisabled("Live ReadFile overlays: %zu", mgr.GetOverlayHitCount());

    if (!g_ui_feedback.empty()) {
        ImGui::TextColored(
            g_ui_feedback_ok ? ImVec4(0.35f, 1.0f, 0.55f, 1.0f) : ImVec4(1.0f, 0.55f, 0.3f, 1.0f),
            "%s", g_ui_feedback.c_str());
    } else {
        ImGui::TextDisabled("Status: %s", mgr.GetLastApplyStatus().c_str());
    }
}

static void RenderDiagnosticsTab() {
    auto& cfg = core::ModConfig::Instance();
    auto& mgr = core::ModArchiveManager::Instance();

    ImGui::TextColored(ImVec4(0.4f, 0.9f, 1.0f, 1.0f), "File I/O, GDAT Redirect & Live Hot-Overlay");
    ImGui::Checkbox("Trace Game Resource Opens (CreateFileW/A)", &cfg.trace_file_io);
    ImGui::SameLine();
    ImGui::Checkbox("Redirect GxArchivedFile004.dat -> mods/", &cfg.enable_gdat_redirect);
    ImGui::Text("Traced opens: %zu | Redirected: %zu | Mod004 ReadFile calls: %zu | Overlay hits: %zu",
                hooks::GetTotalFileTraceCount(),
                hooks::GetRedirectedFileCount(),
                hooks::GetModArchiveReadCount(),
                mgr.GetOverlayHitCount());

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
    ImGui::SetNextWindowSize(ImVec2(780, 580), ImGuiCond_FirstUseEver);
    bool open = hooks::IsOverlayVisible();
    if (ImGui::Begin("LeftAliveMod - Wanzer Free Battle [M2]", &open)) {
        if (ImGui::BeginTabBar("MainTabs")) {
            if (ImGui::BeginTabItem("Wanzer Hangar [M2]")) {
                RenderHangarTab();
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
