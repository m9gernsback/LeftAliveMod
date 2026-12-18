#include <MinHook.h>
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cwctype>
#include <string>

#include "core/config.h"
#include "core/gdat_patcher.h"
#include "core/logger.h"
#include "core/wave_bridge.h"
#include "hooks/dx11_overlay.h"
#include "hooks/file_hook.h"
#include "proxy/version_proxy.h"

namespace {

HMODULE g_self_module = nullptr;
HANDLE g_init_thread = nullptr;
std::atomic<bool> g_shutting_down{false};
std::atomic<bool> g_hooks_active{false};

std::wstring GetModuleDir(HMODULE mod) {
    wchar_t buf[MAX_PATH] = {};
    GetModuleFileNameW(mod, buf, MAX_PATH);
    std::wstring path(buf);
    size_t pos = path.find_last_of(L"\\/");
    return (pos == std::wstring::npos) ? L"." : path.substr(0, pos);
}

bool IsTargetProcess() {
    wchar_t exe_path[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, exe_path, MAX_PATH);
    std::wstring lower(exe_path);
    std::transform(lower.begin(), lower.end(), lower.begin(), [](wchar_t c) {
        return static_cast<wchar_t>(std::towlower(c));
    });
    if (lower.find(L"leftalive.exe") != std::wstring::npos) {
        return true;
    }
    wchar_t env_buf[8] = {};
    return GetEnvironmentVariableW(L"LEFTALIVE_MOD_FORCE_INIT", env_buf, 8) > 0 && env_buf[0] == L'1';
}

DWORD WINAPI ModInitThread(LPVOID) {
    auto& cfg = core::ModConfig::Instance();
    cfg.game_bin_dir = GetModuleDir(g_self_module);
    cfg.mods_dir = cfg.game_bin_dir + L"\\mods";

    core::Logger::Instance().Init(cfg.game_bin_dir + L"\\LeftAliveMod.log");
    LOG_INFO("========================================================");
    LOG_INFO("LeftAliveMod v0.4 (M4 Wave Skirmish) loaded into PID=%lu", GetCurrentProcessId());
    LOG_INFO("========================================================");

    // Load persisted Wanzer loadout & pre-index mods/GxArchivedFile004.mod.dat if present
    cfg.LoadFromDisk();
    core::WaveBridge::Instance().Initialize(cfg.mods_dir);
    if (core::ModArchiveManager::Instance().Initialize(cfg.mods_dir + L"\\GxArchivedFile004.mod.dat")) {
        core::ModArchiveManager::Instance().ApplyCurrentLoadout(true, false);
    }

    if (MH_Initialize() != MH_OK) {
        LOG_ERROR("[Init] MH_Initialize failed");
        return 1;
    }
    g_hooks_active.store(true, std::memory_order_release);

    // Experiment A: File I/O trace + non-destructive GDAT redirect
    hooks::InstallFileHooks();

    // Wait for d3d11.dll to be loaded by the game (up to 60s), polling with shutdown check.
    for (int i = 0; i < 600 && !g_shutting_down.load(std::memory_order_acquire); ++i) {
        if (GetModuleHandleW(L"d3d11.dll") != nullptr) {
            break;
        }
        Sleep(100);
    }

    if (g_shutting_down.load(std::memory_order_acquire)) {
        return 0;
    }

    if (GetModuleHandleW(L"d3d11.dll") != nullptr) {
        hooks::InstallDx11Overlay();
    } else {
        LOG_WARN("[Init] d3d11.dll not loaded within 60s; overlay skipped.");
    }

    return 0;
}

}  // namespace

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID reserved) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_self_module = hModule;
        DisableThreadLibraryCalls(hModule);

        // Always forward real System32\version.dll exports cleanly for any host process.
        if (!proxy::InitVersionProxy()) {
            return FALSE;
        }

        if (IsTargetProcess()) {
            g_init_thread = CreateThread(nullptr, 0, ModInitThread, nullptr, 0, nullptr);
        }
    } else if (reason == DLL_PROCESS_DETACH) {
        g_shutting_down.store(true, std::memory_order_release);

        // Per Win32 DllMain rules: when reserved != nullptr the process is terminating;
        // worker threads may already be killed and calling FreeLibrary/MH_Uninitialize is unsafe.
        if (reserved == nullptr) {
            if (g_init_thread) {
                WaitForSingleObject(g_init_thread, 2000);
                CloseHandle(g_init_thread);
                g_init_thread = nullptr;
            }
            if (g_hooks_active.exchange(false)) {
                hooks::UninstallDx11Overlay();
                hooks::UninstallFileHooks();
                MH_DisableHook(MH_ALL_HOOKS);
                MH_Uninitialize();
            }
            core::Logger::Instance().Shutdown();
            proxy::ShutdownVersionProxy();
        } else {
            // Process exit: only flush log if logger was initialized.
            core::Logger::Instance().Shutdown();
        }
    }
    return TRUE;
}
