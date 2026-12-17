#include "hooks/file_hook.h"

#include <MinHook.h>
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <deque>
#include <mutex>

#include "core/config.h"
#include "core/logger.h"

namespace hooks {

using CreateFileW_t = HANDLE(WINAPI*)(
    LPCWSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE);
using CreateFileA_t = HANDLE(WINAPI*)(
    LPCSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE);

static CreateFileW_t g_orig_CreateFileW = nullptr;
static CreateFileA_t g_orig_CreateFileA = nullptr;

static std::mutex g_trace_mutex;
static std::deque<FileTraceEntry> g_traces;
static constexpr size_t kMaxTraces = 250;
static std::atomic<size_t> g_total_traces{0};
static std::atomic<size_t> g_redirected_count{0};

static thread_local bool g_in_file_hook = false;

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
            return candidate;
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
    LPCWSTR effective_path = redirected_path.empty() ? lpFileName : redirected_path.c_str();

    HANDLE h = g_orig_CreateFileW(
        effective_path, dwDesiredAccess, dwShareMode, lpSecurityAttributes,
        dwCreationDisposition, dwFlagsAndAttributes, hTemplateFile);

    if (interesting && core::ModConfig::Instance().trace_file_io) {
        const bool ok = (h != INVALID_HANDLE_VALUE);
        const bool was_redir = !redirected_path.empty();
        RecordTrace(utf8, was_redir, ok);
        if (was_redir) {
            LOG_INFO("[FileHook] REDIRECTED CreateFileW '%s' -> '%s' (ok=%d)",
                     utf8.c_str(), WideToUtf8(redirected_path.c_str()).c_str(), ok ? 1 : 0);
        } else {
            LOG_INFO("[FileHook] CreateFileW '%s' (ok=%d)", utf8.c_str(), ok ? 1 : 0);
        }
    }

    g_in_file_hook = false;
    return h;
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
            return WideToUtf8(candidate.c_str());
        }
    }
    return {};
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
    LPCSTR effective_path = redirected.empty() ? lpFileName : redirected.c_str();

    HANDLE h = g_orig_CreateFileA(
        effective_path, dwDesiredAccess, dwShareMode, lpSecurityAttributes,
        dwCreationDisposition, dwFlagsAndAttributes, hTemplateFile);

    if (interesting && core::ModConfig::Instance().trace_file_io) {
        const bool ok = (h != INVALID_HANDLE_VALUE);
        const bool was_redir = !redirected.empty();
        RecordTrace(path_str, was_redir, ok);
        if (was_redir) {
            LOG_INFO("[FileHook] REDIRECTED CreateFileA '%s' -> '%s' (ok=%d)",
                     path_str.c_str(), redirected.c_str(), ok ? 1 : 0);
        } else {
            LOG_INFO("[FileHook] CreateFileA '%s' (ok=%d)", path_str.c_str(), ok ? 1 : 0);
        }
    }

    g_in_file_hook = false;
    return h;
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

}  // namespace hooks
