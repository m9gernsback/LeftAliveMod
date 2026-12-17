#include "proxy/version_proxy.h"

#include <string>

extern "C" {
FARPROC g_orig_GetFileVersionInfoA        = nullptr;
FARPROC g_orig_GetFileVersionInfoByHandle = nullptr;
FARPROC g_orig_GetFileVersionInfoExA      = nullptr;
FARPROC g_orig_GetFileVersionInfoExW      = nullptr;
FARPROC g_orig_GetFileVersionInfoSizeA    = nullptr;
FARPROC g_orig_GetFileVersionInfoSizeExA  = nullptr;
FARPROC g_orig_GetFileVersionInfoSizeExW  = nullptr;
FARPROC g_orig_GetFileVersionInfoSizeW    = nullptr;
FARPROC g_orig_GetFileVersionInfoW        = nullptr;
FARPROC g_orig_VerFindFileA               = nullptr;
FARPROC g_orig_VerFindFileW               = nullptr;
FARPROC g_orig_VerInstallFileA            = nullptr;
FARPROC g_orig_VerInstallFileW            = nullptr;
FARPROC g_orig_VerLanguageNameA           = nullptr;
FARPROC g_orig_VerLanguageNameW           = nullptr;
FARPROC g_orig_VerQueryValueA             = nullptr;
FARPROC g_orig_VerQueryValueW             = nullptr;
}

namespace proxy {

static HMODULE g_real_version_dll = nullptr;

bool InitVersionProxy() {
    if (g_real_version_dll != nullptr) {
        return true;
    }

    wchar_t sys_dir[MAX_PATH] = {};
    UINT len = GetSystemDirectoryW(sys_dir, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) {
        return false;
    }

    std::wstring dll_path = std::wstring(sys_dir) + L"\\version.dll";
    g_real_version_dll = LoadLibraryW(dll_path.c_str());
    if (!g_real_version_dll) {
        return false;
    }

    g_orig_GetFileVersionInfoA        = GetProcAddress(g_real_version_dll, "GetFileVersionInfoA");
    g_orig_GetFileVersionInfoByHandle = GetProcAddress(g_real_version_dll, "GetFileVersionInfoByHandle");
    g_orig_GetFileVersionInfoExA      = GetProcAddress(g_real_version_dll, "GetFileVersionInfoExA");
    g_orig_GetFileVersionInfoExW      = GetProcAddress(g_real_version_dll, "GetFileVersionInfoExW");
    g_orig_GetFileVersionInfoSizeA    = GetProcAddress(g_real_version_dll, "GetFileVersionInfoSizeA");
    g_orig_GetFileVersionInfoSizeExA  = GetProcAddress(g_real_version_dll, "GetFileVersionInfoSizeExA");
    g_orig_GetFileVersionInfoSizeExW  = GetProcAddress(g_real_version_dll, "GetFileVersionInfoSizeExW");
    g_orig_GetFileVersionInfoSizeW    = GetProcAddress(g_real_version_dll, "GetFileVersionInfoSizeW");
    g_orig_GetFileVersionInfoW        = GetProcAddress(g_real_version_dll, "GetFileVersionInfoW");
    g_orig_VerFindFileA               = GetProcAddress(g_real_version_dll, "VerFindFileA");
    g_orig_VerFindFileW               = GetProcAddress(g_real_version_dll, "VerFindFileW");
    g_orig_VerInstallFileA            = GetProcAddress(g_real_version_dll, "VerInstallFileA");
    g_orig_VerInstallFileW            = GetProcAddress(g_real_version_dll, "VerInstallFileW");
    g_orig_VerLanguageNameA           = GetProcAddress(g_real_version_dll, "VerLanguageNameA");
    g_orig_VerLanguageNameW           = GetProcAddress(g_real_version_dll, "VerLanguageNameW");
    g_orig_VerQueryValueA             = GetProcAddress(g_real_version_dll, "VerQueryValueA");
    g_orig_VerQueryValueW             = GetProcAddress(g_real_version_dll, "VerQueryValueW");
    return true;
}

void ShutdownVersionProxy() {
    if (g_real_version_dll) {
        FreeLibrary(g_real_version_dll);
        g_real_version_dll = nullptr;
    }
}

}  // namespace proxy
