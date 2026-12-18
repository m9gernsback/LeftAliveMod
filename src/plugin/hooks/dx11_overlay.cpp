#include "hooks/dx11_overlay.h"

#include <MinHook.h>
#include <d3d11.h>
#include <dxgi.h>
#include <imgui.h>
#include <imgui_impl_dx11.h>
#include <imgui_impl_win32.h>
#include <windows.h>

#include <atomic>

#include "core/config.h"
#include "core/logger.h"
#include "core/wave_bridge.h"
#include "hooks/luajit_probe.h"
#include "ui/mod_ui.h"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(
    HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace hooks {

using Present_t = HRESULT(WINAPI*)(IDXGISwapChain*, UINT, UINT);
using ResizeBuffers_t = HRESULT(WINAPI*)(IDXGISwapChain*, UINT, UINT, UINT, DXGI_FORMAT, UINT);

static Present_t g_orig_Present = nullptr;
static ResizeBuffers_t g_orig_ResizeBuffers = nullptr;

static ID3D11Device* g_device = nullptr;
static ID3D11DeviceContext* g_context = nullptr;
static ID3D11RenderTargetView* g_rtv = nullptr;
static HWND g_hwnd = nullptr;
static WNDPROC g_orig_wndproc = nullptr;

static bool g_imgui_initialized = false;
static std::atomic<bool> g_overlay_visible{false};
static std::atomic<bool> g_probe_launched{false};
static ULONGLONG g_first_frame_tick = 0;

static void CleanupRenderTarget() {
    if (g_rtv) {
        g_rtv->Release();
        g_rtv = nullptr;
    }
}

static void CreateRenderTarget(IDXGISwapChain* swapchain) {
    ID3D11Texture2D* back_buffer = nullptr;
    if (SUCCEEDED(swapchain->GetBuffer(0, IID_PPV_ARGS(&back_buffer))) && back_buffer) {
        g_device->CreateRenderTargetView(back_buffer, nullptr, &g_rtv);
        back_buffer->Release();
    }
}

static LRESULT CALLBACK Detour_WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    const bool is_fresh_keydown = (msg == WM_KEYDOWN) && (((lParam >> 30) & 1) == 0);
    if (is_fresh_keydown && wParam == VK_F8) {
        bool next = !g_overlay_visible.load(std::memory_order_relaxed);
        g_overlay_visible.store(next, std::memory_order_relaxed);
        return 0;
    }

    // M4 Wave Skirmish combat hotkeys (active in-game without opening F8 menu)
    if (is_fresh_keydown && !g_overlay_visible.load(std::memory_order_relaxed)) {
        if (wParam == VK_F9) {
            core::WaveBridge::Instance().SendCommand("RESUPPLY", "[F9] Deploying Fresh Resupply Wanzer...");
            return 0;
        }
        if (wParam == VK_F10) {
            core::WaveBridge::Instance().SendCommand("NEXT_WAVE", "[F10] Advancing to Next Wave...");
            return 0;
        }
        if (wParam == VK_F11) {
            core::WaveBridge::Instance().SendCommand("RESTART", "[F11] Restarting Wave Skirmish (Wave 1)...");
            return 0;
        }
    }

    if (g_overlay_visible.load(std::memory_order_relaxed)) {
        if (msg == WM_KEYDOWN && wParam == VK_ESCAPE) {
            g_overlay_visible.store(false, std::memory_order_relaxed);
            return 0;
        }
        if (ImGui_ImplWin32_WndProcHandler(hWnd, msg, wParam, lParam)) {
            return 1;
        }
        // Block mouse/keyboard clicks from leaking into the game while menu is open
        switch (msg) {
            case WM_LBUTTONDOWN:
            case WM_LBUTTONUP:
            case WM_RBUTTONDOWN:
            case WM_RBUTTONUP:
            case WM_MBUTTONDOWN:
            case WM_MBUTTONUP:
            case WM_MOUSEWHEEL:
            case WM_MOUSEMOVE:
            case WM_KEYDOWN:
            case WM_KEYUP:
            case WM_CHAR:
                return 0;
            default:
                break;
        }
    }

    return CallWindowProcW(g_orig_wndproc, hWnd, msg, wParam, lParam);
}

static DWORD WINAPI ProbeWorkerThread(LPVOID) {
    // Wait briefly so game finishes initial frame presentation
    Sleep(500);
    RunLuaJitAndEngineProbe();
    return 0;
}

static void InitImGuiOnSwapChain(IDXGISwapChain* swapchain) {
    if (FAILED(swapchain->GetDevice(IID_PPV_ARGS(&g_device))) || !g_device) {
        return;
    }
    g_device->GetImmediateContext(&g_context);

    DXGI_SWAP_CHAIN_DESC desc{};
    swapchain->GetDesc(&desc);
    g_hwnd = desc.OutputWindow;

    CreateRenderTarget(swapchain);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.IniFilename = nullptr;  // Keep game directory clean
    ImGui::StyleColorsDark();

    ImGui_ImplWin32_Init(g_hwnd);
    ImGui_ImplDX11_Init(g_device, g_context);

    g_orig_wndproc = reinterpret_cast<WNDPROC>(
        SetWindowLongPtrW(g_hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(Detour_WndProc)));

    g_first_frame_tick = GetTickCount64();
    g_imgui_initialized = true;
    LOG_INFO("[DX11] ImGui initialized on HWND=%p (F8 toggles overlay)", g_hwnd);

    if (!g_probe_launched.exchange(true)) {
        HANDLE th = CreateThread(nullptr, 0, ProbeWorkerThread, nullptr, 0, nullptr);
        if (th) CloseHandle(th);
    }
}

static HRESULT WINAPI Detour_Present(IDXGISwapChain* swapchain, UINT sync_interval, UINT flags) {
    if (!g_imgui_initialized) {
        InitImGuiOnSwapChain(swapchain);
    }

    if (g_imgui_initialized && g_rtv) {
        core::WaveBridge::Instance().PollStateIfDue();
        const auto wave_st = core::WaveBridge::Instance().GetState();
        std::string active_toast;
        const bool has_cmd_toast = core::WaveBridge::Instance().GetActiveToast(active_toast);

        const bool visible = g_overlay_visible.load(std::memory_order_relaxed);
        const bool show_startup_toast = !visible && !wave_st.active &&
                                        (GetTickCount64() - g_first_frame_tick < 12000);
        const bool show_combat_hud =
            (core::ModConfig::Instance().show_combat_hud && wave_st.active) || has_cmd_toast;

        if (visible || show_startup_toast || show_combat_hud) {
            ImGui_ImplDX11_NewFrame();
            ImGui_ImplWin32_NewFrame();
            ImGui::NewFrame();

            ImGui::GetIO().MouseDrawCursor = visible;

            if (show_combat_hud) {
                ui::RenderWaveCombatHud();
            }
            if (visible) {
                ui::RenderModOverlay();
            } else if (show_startup_toast) {
                ui::RenderStartupToast();
            }

            ImGui::Render();
            g_context->OMSetRenderTargets(1, &g_rtv, nullptr);
            ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        }
    }

    return g_orig_Present(swapchain, sync_interval, flags);
}

static HRESULT WINAPI Detour_ResizeBuffers(
    IDXGISwapChain* swapchain,
    UINT buffer_count,
    UINT width,
    UINT height,
    DXGI_FORMAT new_format,
    UINT swapchain_flags) {
    if (g_imgui_initialized) {
        CleanupRenderTarget();
    }
    HRESULT hr = g_orig_ResizeBuffers(swapchain, buffer_count, width, height, new_format, swapchain_flags);
    if (g_imgui_initialized && SUCCEEDED(hr)) {
        CreateRenderTarget(swapchain);
    }
    return hr;
}

bool InstallDx11Overlay() {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_CLASSDC;
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"LeftAliveModDummyDX11";
    RegisterClassExW(&wc);

    HWND dummy_hwnd = CreateWindowW(
        wc.lpszClassName, L"", WS_OVERLAPPEDWINDOW,
        0, 0, 100, 100, nullptr, nullptr, wc.hInstance, nullptr);
    if (!dummy_hwnd) {
        LOG_ERROR("[DX11] Failed to create dummy window");
        UnregisterClassW(wc.lpszClassName, wc.hInstance);
        return false;
    }

    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount = 1;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = dummy_hwnd;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    IDXGISwapChain* dummy_sc = nullptr;
    ID3D11Device* dummy_dev = nullptr;
    ID3D11DeviceContext* dummy_ctx = nullptr;
    D3D_FEATURE_LEVEL fl{};

    HRESULT hr = D3D11CreateDeviceAndSwapChain(
        nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0,
        nullptr, 0, D3D11_SDK_VERSION,
        &sd, &dummy_sc, &dummy_dev, &fl, &dummy_ctx);

    if (FAILED(hr) || !dummy_sc) {
        LOG_ERROR("[DX11] D3D11CreateDeviceAndSwapChain dummy failed: 0x%08lx", static_cast<unsigned long>(hr));
        DestroyWindow(dummy_hwnd);
        UnregisterClassW(wc.lpszClassName, wc.hInstance);
        return false;
    }

    void** vtable = *reinterpret_cast<void***>(dummy_sc);
    void* pPresent = vtable[8];
    void* pResizeBuffers = vtable[13];

    dummy_sc->Release();
    dummy_ctx->Release();
    dummy_dev->Release();
    DestroyWindow(dummy_hwnd);
    UnregisterClassW(wc.lpszClassName, wc.hInstance);

    if (MH_CreateHook(pPresent, &Detour_Present, reinterpret_cast<void**>(&g_orig_Present)) != MH_OK ||
        MH_EnableHook(pPresent) != MH_OK) {
        LOG_ERROR("[DX11] Failed to hook IDXGISwapChain::Present @ %p", pPresent);
        return false;
    }
    LOG_INFO("[DX11] Hooked IDXGISwapChain::Present @ %p", pPresent);

    if (MH_CreateHook(pResizeBuffers, &Detour_ResizeBuffers, reinterpret_cast<void**>(&g_orig_ResizeBuffers)) == MH_OK &&
        MH_EnableHook(pResizeBuffers) == MH_OK) {
        LOG_INFO("[DX11] Hooked IDXGISwapChain::ResizeBuffers @ %p", pResizeBuffers);
    } else {
        LOG_WARN("[DX11] Failed to hook ResizeBuffers (non-fatal)");
    }

    return true;
}

void UninstallDx11Overlay() {
    if (g_imgui_initialized) {
        if (g_hwnd && g_orig_wndproc) {
            SetWindowLongPtrW(g_hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(g_orig_wndproc));
            g_orig_wndproc = nullptr;
        }
        ImGui_ImplDX11_Shutdown();
        ImGui_ImplWin32_Shutdown();
        ImGui::DestroyContext();
        CleanupRenderTarget();
        if (g_context) { g_context->Release(); g_context = nullptr; }
        if (g_device) { g_device->Release(); g_device = nullptr; }
        g_imgui_initialized = false;
    }
}

bool IsOverlayVisible() {
    return g_overlay_visible.load(std::memory_order_relaxed);
}

void SetOverlayVisible(bool visible) {
    g_overlay_visible.store(visible, std::memory_order_relaxed);
}

}  // namespace hooks
