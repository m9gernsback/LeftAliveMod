#pragma once
#include <windows.h>

#include <cstdint>
#include <string>
#include <vector>

namespace core {

struct PeSectionInfo {
    std::string name;
    uintptr_t start = 0;
    size_t size = 0;
};

struct XrefHit {
    uintptr_t insn_addr = 0;
    uintptr_t func_start = 0;  // Resolved via RtlLookupFunctionEntry (.pdata), or 0
    uintptr_t rva = 0;
    uintptr_t func_rva = 0;
};

// Enumerates PE sections of the main executable (LEFTALIVE.exe).
std::vector<PeSectionInfo> GetMainModuleSections();
bool FindMainModuleSection(const char* name_prefix, PeSectionInfo& out);

// Safely searches a readable memory range for an exact ASCII string (null-terminated optional).
uintptr_t FindBytesInRange(uintptr_t start, size_t size, const uint8_t* pattern, size_t pat_len);

// Safely searches a code section for RIP-relative LEA instructions (48/4C 8D [rip+disp32])
// referencing target_addr. Uses VirtualQuery to skip unreadable/guarded pages.
std::vector<XrefHit> FindRipLeaXrefs(uintptr_t code_start, size_t code_size, uintptr_t target_addr, size_t max_hits = 16);

// Computes OROCHI 4 GDAT h1 hash (seed=37, mul=37).
uint32_t ComputeGdatHash(const char* asset_path_no_ext);

}  // namespace core
