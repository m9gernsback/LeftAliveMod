#include "ui/mod_ui.h"

#include <imgui.h>
#include <windows.h>

#include <cstdio>

#include "core/config.h"
#include "core/logger.h"
#include "hooks/dx11_overlay.h"
#include "hooks/file_hook.h"
#include "hooks/luajit_probe.h"

namespace ui {

void RenderStartupToast() {
    ImGui::SetNextWindowPos(ImVec2(16.0f, 16.0f), ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.70f);
    constexpr ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
        ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoInputs;
    if (ImGui::Begin("##LeftAliveModToast", nullptr, flags)) {
        ImGui::TextColored(ImVec4(0.4f, 0.9f, 1.0f, 1.0f), "LeftAliveMod v0.1 (M1)");
        ImGui::SameLine();
        ImGui::TextDisabled("| Press F8 for Wanzer Mode & Diagnostics");
    }
    ImGui::End();
}

static void RenderWeaponCombo(const char* label, int& weapon_id, bool shoulder) {
    size_t count = 0;
    const auto* list = shoulder ? core::GetShoulderWeapons(count) : core::GetArmWeapons(count);
    const char* preview = "(Custom ID)";
    for (size_t i = 0; i < count; ++i) {
        if (list[i].id == weapon_id) {
            preview = list[i].label;
            break;
        }
    }
    if (ImGui::BeginCombo(label, preview)) {
        for (size_t i = 0; i < count; ++i) {
            const bool selected = (list[i].id == weapon_id);
            if (ImGui::Selectable(list[i].label, selected)) {
                weapon_id = list[i].id;
            }
            if (selected) ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    }
}

static void RenderHangarTab() {
    auto& cfg = core::ModConfig::Instance();

    ImGui::TextWrapped(
        "Wanzer Free Battle Mode configuration (M1 UI skeleton -> active injection in M2/M3).");
    ImGui::Separator();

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
    ImGui::Text("4-Slot Armament Loadout:");
    RenderWeaponCombo("Left Arm", cfg.weapon_l_arm, false);
    RenderWeaponCombo("Right Arm", cfg.weapon_r_arm, false);
    RenderWeaponCombo("Left Shoulder", cfg.weapon_l_shd, true);
    RenderWeaponCombo("Right Shoulder", cfg.weapon_r_shd, true);

    ImGui::Spacing();
    ImGui::Separator();

    // 2. Map selector
    size_t map_cnt = 0;
    const auto* maps = core::GetMapOptions(map_cnt);
    if (cfg.selected_map_idx < 0 || static_cast<size_t>(cfg.selected_map_idx) >= map_cnt) {
        cfg.selected_map_idx = 0;
    }
    if (ImGui::BeginCombo("Target Map / Chapter", maps[cfg.selected_map_idx].label)) {
        for (size_t i = 0; i < map_cnt; ++i) {
            bool sel = (static_cast<int>(i) == cfg.selected_map_idx);
            if (ImGui::Selectable(maps[i].label, sel)) {
                cfg.selected_map_idx = static_cast<int>(i);
            }
            if (sel) ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    }
    ImGui::TextDisabled("  Chapter ID: %03d | Native PlayerWanzer: %s",
                        maps[cfg.selected_map_idx].chapter_id,
                        maps[cfg.selected_map_idx].has_native_player_wap ? "Yes" : "Needs missionUnit merge (M3)");

    ImGui::Checkbox("Auto-board Wanzer on mission start (l_rideWap)", &cfg.auto_board_on_start);
    ImGui::Checkbox("Disable Story Auto-Save (Protect main save)", &cfg.disable_story_autosave);
}

static void RenderDiagnosticsTab() {
    auto& cfg = core::ModConfig::Instance();

    // Experiment A: File I/O & GDAT Redirect
    ImGui::TextColored(ImVec4(0.4f, 0.9f, 1.0f, 1.0f), "Experiment A: File I/O & GDAT Override");
    ImGui::Checkbox("Trace Game Resource Opens (CreateFileW/A)", &cfg.trace_file_io);
    ImGui::SameLine();
    ImGui::Checkbox("Redirect GxArchivedFile004.dat -> mods/", &cfg.enable_gdat_redirect);
    ImGui::Text("Traced opens: %zu | Redirected: %zu",
                hooks::GetTotalFileTraceCount(),
                hooks::GetRedirectedFileCount());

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

    // Experiment B: LuaJIT & Engine Probe
    ImGui::TextColored(ImVec4(0.4f, 0.9f, 1.0f, 1.0f), "Experiment B: Decrypted .link / LuaJIT 2.0.4 Probe");
    if (ImGui::Button("Re-Scan Memory Now")) {
        hooks::RunLuaJitAndEngineProbe();
    }
    ImGui::SameLine();
    ImGui::TextDisabled(hooks::HasProbeCompleted() ? "(Scan complete)" : "(Pending...)");

    if (ImGui::BeginTable("ProbeTable", 5, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY, ImVec2(0, 190))) {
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
    ImGui::SetNextWindowSize(ImVec2(760, 560), ImGuiCond_FirstUseEver);
    bool open = hooks::IsOverlayVisible();
    if (ImGui::Begin("LeftAliveMod - Wanzer Free Battle [M1]", &open)) {
        if (ImGui::BeginTabBar("MainTabs")) {
            if (ImGui::BeginTabItem("Wanzer Hangar (M2)")) {
                RenderHangarTab();
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("M1 Diagnostics")) {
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
