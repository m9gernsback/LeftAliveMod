#include "hooks/file_hook.h"

#include <MinHook.h>
#include <windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <deque>
#include <mutex>

#include "core/config.h"
#include "core/gdat_patcher.h"
#include "core/logger.h"
#include "core/wave_bridge.h"

namespace hooks {

using CreateFileW_t = HANDLE(WINAPI*)(
    LPCWSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE);
using CreateFileA_t = HANDLE(WINAPI*)(
    LPCSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE);
using ReadFile_t = BOOL(WINAPI*)(
    HANDLE, LPVOID, DWORD, LPDWORD, LPOVERLAPPED);
using OutputDebugStringA_t = VOID(WINAPI*)(LPCSTR);

static CreateFileW_t g_orig_CreateFileW = nullptr;
static CreateFileA_t g_orig_CreateFileA = nullptr;
static ReadFile_t g_orig_ReadFile = nullptr;
static OutputDebugStringA_t g_orig_OutputDebugStringA = nullptr;

static std::mutex g_trace_mutex;
static std::deque<FileTraceEntry> g_traces;
static constexpr size_t kMaxTraces = 250;
static std::atomic<size_t> g_total_traces{0};
static std::atomic<size_t> g_redirected_count{0};
static std::atomic<size_t> g_mod_archive_reads{0};

// Lock-free ring buffer of recently opened redirected GxArchivedFile004.mod.dat handles
// so Detour_ReadFile has zero lock overhead on unrelated file I/O.
static constexpr size_t kHandleSlots = 8;
static std::array<std::atomic<uintptr_t>, kHandleSlots> g_mod_handles{};
static std::atomic<uint32_t> g_mod_handle_cursor{0};
static std::atomic<bool> g_has_mod_handles{false};

static thread_local bool g_in_file_hook = false;

static void RegisterModArchiveHandle(HANDLE h) {
    if (h == INVALID_HANDLE_VALUE || h == nullptr) return;
    uintptr_t val = reinterpret_cast<uintptr_t>(h);
    for (auto& slot : g_mod_handles) {
        if (slot.load(std::memory_order_relaxed) == val) {
            return;
        }
    }
    uint32_t idx = g_mod_handle_cursor.fetch_add(1, std::memory_order_relaxed) % kHandleSlots;
    g_mod_handles[idx].store(val, std::memory_order_release);
    g_has_mod_handles.store(true, std::memory_order_release);
}

static bool IsModArchiveHandle(HANDLE h) {
    if (!g_has_mod_handles.load(std::memory_order_acquire) ||
        h == INVALID_HANDLE_VALUE || h == nullptr) {
        return false;
    }
    uintptr_t val = reinterpret_cast<uintptr_t>(h);
    for (const auto& slot : g_mod_handles) {
        if (slot.load(std::memory_order_relaxed) == val) {
            return true;
        }
    }
    return false;
}

static std::string WideToUtf8(const wchar_t* ws) {
    if (!ws || !*ws) return {};
    int needed = WideCharToMultiByte(CP_UTF8, 0, ws, -1, nullptr, 0, nullptr, nullptr);
    if (needed <= 1) return {};
    std::string out(static_cast<size_t>(needed - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, ws, -1, out.data(), needed, nullptr, nullptr);
    return out;
}

static std::string ToLowerAscii(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

static bool IsInterestingPath(const std::string& lower_path) {
    return lower_path.find("gxarchivedfile") != std::string::npos ||
           lower_path.find("masterwin64") != std::string::npos ||
           lower_path.find("finalizedwin64") != std::string::npos ||
           lower_path.find(".lua") != std::string::npos ||
           lower_path.find(".dt2") != std::string::npos ||
           lower_path.find("mission") != std::string::npos;
}

static bool FileExistsW(const std::wstring& path) {
    DWORD attr = GetFileAttributesW(path.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY);
}

static void EnsureModArchivePrepared(const std::wstring& mod_archive_path) {
    auto& mgr = core::ModArchiveManager::Instance();
    if (!mgr.IsLoaded()) {
        if (mgr.Initialize(mod_archive_path)) {
            // Sync saved loadout.ini to both memory overlay and on-disk archive before game reads it
            mgr.ApplyCurrentLoadout(true);
        }
    }
}

static std::wstring TryResolveRedirectW(const wchar_t* original_path) {
    const auto& cfg = core::ModConfig::Instance();
    if (!cfg.enable_gdat_redirect || !original_path) {
        return {};
    }

    std::string lower = ToLowerAscii(WideToUtf8(original_path));
    if (lower.find("gxarchivedfile004.dat") != std::string::npos &&
        lower.find(".mod.dat") == std::string::npos) {
        std::wstring candidate = cfg.mods_dir + L"\\GxArchivedFile004.mod.dat";
        if (FileExistsW(candidate)) {
            EnsureModArchivePrepared(candidate);
            return candidate;
        }
    }
    return {};
}

static std::string TryResolveRedirectA(const char* original_path) {
    const auto& cfg = core::ModConfig::Instance();
    if (!cfg.enable_gdat_redirect || !original_path) {
        return {};
    }

    std::string lower = ToLowerAscii(std::string(original_path));
    if (lower.find("gxarchivedfile004.dat") != std::string::npos &&
        lower.find(".mod.dat") == std::string::npos) {
        std::wstring candidate = cfg.mods_dir + L"\\GxArchivedFile004.mod.dat";
        if (FileExistsW(candidate)) {
            EnsureModArchivePrepared(candidate);
            return WideToUtf8(candidate.c_str());
        }
    }
    return {};
}

static void RecordTrace(const std::string& utf8_path, bool redirected, bool ok) {
    g_total_traces.fetch_add(1, std::memory_order_relaxed);
    if (redirected) {
        g_redirected_count.fetch_add(1, std::memory_order_relaxed);
    }
    std::lock_guard<std::mutex> lock(g_trace_mutex);
    g_traces.push_back({utf8_path, redirected, ok});
    if (g_traces.size() > kMaxTraces) {
        g_traces.pop_front();
    }
}

static HANDLE WINAPI Detour_CreateFileW(
    LPCWSTR lpFileName,
    DWORD dwDesiredAccess,
    DWORD dwShareMode,
    LPSECURITY_ATTRIBUTES lpSecurityAttributes,
    DWORD dwCreationDisposition,
    DWORD dwFlagsAndAttributes,
    HANDLE hTemplateFile) {
    if (g_in_file_hook || !lpFileName) {
        return g_orig_CreateFileW(
            lpFileName, dwDesiredAccess, dwShareMode, lpSecurityAttributes,
            dwCreationDisposition, dwFlagsAndAttributes, hTemplateFile);
    }

    g_in_file_hook = true;
    std::string utf8 = WideToUtf8(lpFileName);
    std::string lower = ToLowerAscii(utf8);
    bool interesting = IsInterestingPath(lower);

    std::wstring redirected_path = TryResolveRedirectW(lpFileName);
    const bool was_redir = !redirected_path.empty();
    LPCWSTR effective_path = was_redir ? redirected_path.c_str() : lpFileName;
    DWORD effective_share = was_redir ? (dwShareMode | FILE_SHARE_READ | FILE_SHARE_WRITE) : dwShareMode;

    HANDLE h = g_orig_CreateFileW(
        effective_path, dwDesiredAccess, effective_share, lpSecurityAttributes,
        dwCreationDisposition, dwFlagsAndAttributes, hTemplateFile);

    if (was_redir && h != INVALID_HANDLE_VALUE) {
        RegisterModArchiveHandle(h);
    }

    if (interesting && core::ModConfig::Instance().trace_file_io) {
        const bool ok = (h != INVALID_HANDLE_VALUE);
        RecordTrace(utf8, was_redir, ok);
        if (was_redir) {
            LOG_INFO("[FileHook] REDIRECTED CreateFileW '%s' -> '%s' (ok=%d, handle=%p)",
                     utf8.c_str(), WideToUtf8(redirected_path.c_str()).c_str(), ok ? 1 : 0, h);
        } else {
            LOG_INFO("[FileHook] CreateFileW '%s' (ok=%d)", utf8.c_str(), ok ? 1 : 0);
        }
    }

    g_in_file_hook = false;
    return h;
}

static HANDLE WINAPI Detour_CreateFileA(
    LPCSTR lpFileName,
    DWORD dwDesiredAccess,
    DWORD dwShareMode,
    LPSECURITY_ATTRIBUTES lpSecurityAttributes,
    DWORD dwCreationDisposition,
    DWORD dwFlagsAndAttributes,
    HANDLE hTemplateFile) {
    if (g_in_file_hook || !lpFileName) {
        return g_orig_CreateFileA(
            lpFileName, dwDesiredAccess, dwShareMode, lpSecurityAttributes,
            dwCreationDisposition, dwFlagsAndAttributes, hTemplateFile);
    }

    g_in_file_hook = true;
    std::string path_str(lpFileName);
    std::string lower = ToLowerAscii(path_str);
    bool interesting = IsInterestingPath(lower);

    std::string redirected = TryResolveRedirectA(lpFileName);
    const bool was_redir = !redirected.empty();
    LPCSTR effective_path = was_redir ? redirected.c_str() : lpFileName;
    DWORD effective_share = was_redir ? (dwShareMode | FILE_SHARE_READ | FILE_SHARE_WRITE) : dwShareMode;

    HANDLE h = g_orig_CreateFileA(
        effective_path, dwDesiredAccess, effective_share, lpSecurityAttributes,
        dwCreationDisposition, dwFlagsAndAttributes, hTemplateFile);

    if (was_redir && h != INVALID_HANDLE_VALUE) {
        RegisterModArchiveHandle(h);
    }

    if (interesting && core::ModConfig::Instance().trace_file_io) {
        const bool ok = (h != INVALID_HANDLE_VALUE);
        RecordTrace(path_str, was_redir, ok);
        if (was_redir) {
            LOG_INFO("[FileHook] REDIRECTED CreateFileA '%s' -> '%s' (ok=%d, handle=%p)",
                     path_str.c_str(), redirected.c_str(), ok ? 1 : 0, h);
        } else {
            LOG_INFO("[FileHook] CreateFileA '%s' (ok=%d)", path_str.c_str(), ok ? 1 : 0);
        }
    }

    g_in_file_hook = false;
    return h;
}

static BOOL WINAPI Detour_ReadFile(
    HANDLE hFile,
    LPVOID lpBuffer,
    DWORD nNumberOfBytesToRead,
    LPDWORD lpNumberOfBytesRead,
    LPOVERLAPPED lpOverlapped) {
    // Fast path for 99.99% of calls not targeting the redirected mod archive
    if (g_in_file_hook || !IsModArchiveHandle(hFile)) {
        return g_orig_ReadFile(hFile, lpBuffer, nNumberOfBytesToRead, lpNumberOfBytesRead, lpOverlapped);
    }

    g_in_file_hook = true;
    uint64_t read_offset = 0;
    bool have_offset = false;
    if (lpOverlapped != nullptr) {
        read_offset = (static_cast<uint64_t>(lpOverlapped->OffsetHigh) << 32) |
                      static_cast<uint64_t>(lpOverlapped->Offset);
        have_offset = true;
    } else {
        LARGE_INTEGER zero{};
        LARGE_INTEGER cur{};
        if (SetFilePointerEx(hFile, zero, &cur, FILE_CURRENT)) {
            read_offset = static_cast<uint64_t>(cur.QuadPart);
            have_offset = true;
        }
    }

    BOOL ok = g_orig_ReadFile(hFile, lpBuffer, nNumberOfBytesToRead, lpNumberOfBytesRead, lpOverlapped);
    g_mod_archive_reads.fetch_add(1, std::memory_order_relaxed);

    if (ok && have_offset && lpBuffer && lpNumberOfBytesRead && *lpNumberOfBytesRead > 0) {
        size_t overlaid = core::ModArchiveManager::Instance().OverlayReadRange(
            read_offset,
            static_cast<uint8_t*>(lpBuffer),
            static_cast<size_t>(*lpNumberOfBytesRead));
        if (overlaid > 0) {
            LOG_INFO("[FileHook] Hot-overlaid %zu bytes at GDAT004 offset 0x%llx",
                     overlaid, static_cast<unsigned long long>(read_offset));
        }
    }

    g_in_file_hook = false;
    return ok;
}

static VOID WINAPI Detour_OutputDebugStringA(LPCSTR lpOutputString) {
    if (lpOutputString && *lpOutputString && !g_in_file_hook) {
        g_in_file_hook = true;
        if (!core::WaveBridge::Instance().UpdateFromCompactLine(lpOutputString)) {
            std::string msg(lpOutputString);
            while (!msg.empty() && (msg.back() == '\r' || msg.back() == '\n')) msg.pop_back();
            if (!msg.empty()) {
                LOG_INFO("[GameDbg] %s", msg.c_str());
            }
        }
        g_in_file_hook = false;
    }
    if (g_orig_OutputDebugStringA) {
        g_orig_OutputDebugStringA(lpOutputString);
    }
}

bool InstallFileHooks() {
    HMODULE kb = GetModuleHandleW(L"kernelbase.dll");
    HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
    HMODULE mod = kb ? kb : k32;
    if (!mod) {
        LOG_ERROR("[FileHook] Failed to locate kernelbase/kernel32");
        return false;
    }

    void* pCreateFileW = reinterpret_cast<void*>(GetProcAddress(mod, "CreateFileW"));
    void* pCreateFileA = reinterpret_cast<void*>(GetProcAddress(mod, "CreateFileA"));
    void* pReadFile = reinterpret_cast<void*>(GetProcAddress(mod, "ReadFile"));
    void* pOutputDebugStringA = reinterpret_cast<void*>(GetProcAddress(mod, "OutputDebugStringA"));

    bool ok = true;
    if (pCreateFileW) {
        if (MH_CreateHook(pCreateFileW, &Detour_CreateFileW, reinterpret_cast<void**>(&g_orig_CreateFileW)) == MH_OK &&
            MH_EnableHook(pCreateFileW) == MH_OK) {
            LOG_INFO("[FileHook] Hooked CreateFileW @ %p", pCreateFileW);
        } else {
            LOG_ERROR("[FileHook] Failed to hook CreateFileW");
            ok = false;
        }
    }
    if (pCreateFileA) {
        if (MH_CreateHook(pCreateFileA, &Detour_CreateFileA, reinterpret_cast<void**>(&g_orig_CreateFileA)) == MH_OK &&
            MH_EnableHook(pCreateFileA) == MH_OK) {
            LOG_INFO("[FileHook] Hooked CreateFileA @ %p", pCreateFileA);
        } else {
            LOG_WARN("[FileHook] Failed to hook CreateFileA (non-fatal)");
        }
    }
    if (pReadFile) {
        if (MH_CreateHook(pReadFile, &Detour_ReadFile, reinterpret_cast<void**>(&g_orig_ReadFile)) == MH_OK &&
            MH_EnableHook(pReadFile) == MH_OK) {
            LOG_INFO("[FileHook] Hooked ReadFile @ %p (M2 live loadout overlay)", pReadFile);
        } else {
            LOG_WARN("[FileHook] Failed to hook ReadFile (disk-only fallback)");
        }
    }
    if (pOutputDebugStringA) {
        if (MH_CreateHook(pOutputDebugStringA, &Detour_OutputDebugStringA,
                          reinterpret_cast<void**>(&g_orig_OutputDebugStringA)) == MH_OK &&
            MH_EnableHook(pOutputDebugStringA) == MH_OK) {
            LOG_INFO("[FileHook] Hooked OutputDebugStringA @ %p (M4 zero-IO HUD & debug trace)", pOutputDebugStringA);
        }
    }
    return ok;
}

void UninstallFileHooks() {
    // MinHook global disable/uninit handles cleanup safely on detach.
}

std::vector<FileTraceEntry> GetRecentFileTraces() {
    std::lock_guard<std::mutex> lock(g_trace_mutex);
    return std::vector<FileTraceEntry>(g_traces.begin(), g_traces.end());
}

size_t GetTotalFileTraceCount() {
    return g_total_traces.load(std::memory_order_relaxed);
}

size_t GetRedirectedFileCount() {
    return g_redirected_count.load(std::memory_order_relaxed);
}

size_t GetModArchiveReadCount() {
    return g_mod_archive_reads.load(std::memory_order_relaxed);
}

}  // namespace hooks
