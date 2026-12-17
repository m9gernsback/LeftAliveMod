#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace hooks {

struct ProbeAnchorResult {
    std::string label;
    std::string anchor_string;
    uintptr_t string_rva = 0;
    uintptr_t first_xref_rva = 0;
    uintptr_t first_func_rva = 0;
    size_t total_xrefs = 0;
};

// Runs a read-only scan of LEFTALIVE.exe's decrypted .link & .xcode sections to locate
// LuaJIT 2.0.4, GxArchivedFile loader, EventScript bindings, and Stage transitions.
void RunLuaJitAndEngineProbe();

std::vector<ProbeAnchorResult> GetProbeResults();
bool HasProbeCompleted();

}  // namespace hooks
