#include "hooks/luajit_probe.h"

#include <windows.h>

#include <atomic>
#include <cstring>
#include <mutex>

#include "core/logger.h"
#include "core/mem_scanner.h"

namespace hooks {

static std::mutex g_probe_mutex;
static std::vector<ProbeAnchorResult> g_probe_results;
static std::atomic<bool> g_probe_done{false};

struct AnchorSpec {
    const char* label;
    const char* pattern;
    bool include_null;
};

static constexpr AnchorSpec kAnchors[] = {
    {"LuaJIT Panic",          "PANIC: unprotected error in call to Lua API (", false},
    {"LuaJIT Version",        "LuaJIT 2.0.4",                                  true},
    {"LuaJIT Bytecode",       "luaJIT_BC_%s",                                  true},
    {"Mission Lua Path",      "asset/mission/event/common/?.lua",              true},
    {"GDAT Archive Prefix",   "GxArchivedFile",                                true},
    {"EventScript rideWap",   "EventScriptDelegateConcreteEventScriptBasel_rideWap", true},
    {"EventScript addWapGrp", "EventScriptDelegateConcreteEventScriptBasel_addPlayerWapGroup", true},
    {"Mission CSV Format",    "asset/mission/csv/missionData%03d/%s%03d",      true},
    {"StageMission",          "StageMission",                                  true},
    {"StageChapterRetry",     "StageChapterRetry",                             true},
    {"StageTitle",            "StageTitle",                                    true},
};

void RunLuaJitAndEngineProbe() {
    LOG_INFO("[Probe] Starting read-only runtime memory scan of LEFTALIVE.exe...");

    const uintptr_t base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    core::PeSectionInfo link_sec{}, xcode_sec{};
    if (!core::FindMainModuleSection(".link", link_sec) ||
        !core::FindMainModuleSection(".xcode", xcode_sec)) {
        LOG_ERROR("[Probe] Could not locate .link or .xcode PE sections (base=0x%llx)",
                  static_cast<unsigned long long>(base));
        return;
    }

    LOG_INFO("[Probe] Module base=0x%llx | .link=0x%llx (%.2f MB) | .xcode=0x%llx (%.2f MB)",
             static_cast<unsigned long long>(base),
             static_cast<unsigned long long>(link_sec.start),
             static_cast<double>(link_sec.size) / (1024.0 * 1024.0),
             static_cast<unsigned long long>(xcode_sec.start),
             static_cast<double>(xcode_sec.size) / (1024.0 * 1024.0));

    std::vector<ProbeAnchorResult> results;
    results.reserve(sizeof(kAnchors) / sizeof(kAnchors[0]));

    for (const auto& spec : kAnchors) {
        ProbeAnchorResult r;
        r.label = spec.label;
        r.anchor_string = spec.pattern;

        const size_t pat_len = strlen(spec.pattern) + (spec.include_null ? 1 : 0);
        const uintptr_t str_addr = core::FindBytesInRange(
            xcode_sec.start,
            xcode_sec.size,
            reinterpret_cast<const uint8_t*>(spec.pattern),
            pat_len);

        if (str_addr != 0) {
            r.string_rva = str_addr - base;
            auto xrefs = core::FindRipLeaXrefs(link_sec.start, link_sec.size, str_addr, 16);
            r.total_xrefs = xrefs.size();
            if (!xrefs.empty()) {
                r.first_xref_rva = xrefs[0].rva;
                r.first_func_rva = xrefs[0].func_rva;
            }
            LOG_INFO("[Probe] %-22s | str_rva=0x%08llx | xrefs=%zu | first_xref=0x%08llx | func_rva=0x%08llx",
                     r.label.c_str(),
                     static_cast<unsigned long long>(r.string_rva),
                     r.total_xrefs,
                     static_cast<unsigned long long>(r.first_xref_rva),
                     static_cast<unsigned long long>(r.first_func_rva));
        } else {
            LOG_WARN("[Probe] %-22s | string NOT FOUND in .xcode", r.label.c_str());
        }

        results.push_back(std::move(r));
    }

    {
        std::lock_guard<std::mutex> lock(g_probe_mutex);
        g_probe_results = std::move(results);
    }
    g_probe_done.store(true, std::memory_order_release);
    LOG_INFO("[Probe] Runtime scan complete.");
}

std::vector<ProbeAnchorResult> GetProbeResults() {
    std::lock_guard<std::mutex> lock(g_probe_mutex);
    return g_probe_results;
}

bool HasProbeCompleted() {
    return g_probe_done.load(std::memory_order_acquire);
}

}  // namespace hooks
