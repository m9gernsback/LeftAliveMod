#include "core/wave_bridge.h"

#include <windows.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>

#include "core/logger.h"

namespace core {

namespace {

constexpr ULONGLONG kPollIntervalMs = 150;
constexpr ULONGLONG kActiveTimeoutMs = 6000;
constexpr ULONGLONG kToastDurationMs = 2800;
constexpr char kRamSigPrefix[] = "LAMOD_WSTATE_V1|";
constexpr size_t kRamSigPrefixLen = sizeof(kRamSigPrefix) - 1;
constexpr char kRamSigSuffix[] = "|END#";
constexpr size_t kRamSigSuffixLen = sizeof(kRamSigSuffix) - 1;

thread_local bool g_in_mod_heap_scan = false;

std::mutex g_bridge_mutex;
std::wstring g_mods_dir;
std::wstring g_state_path;
std::wstring g_cmd_path;

WaveHudState g_state{};
uint64_t g_last_seen_sid = 0;
int g_last_seen_seq = -1;
ULONGLONG g_last_poll_tick = 0;
ULONGLONG g_last_change_tick = 0;
std::atomic<uint64_t> g_cmd_seq{0};

bool IsNewerState(uint64_t sid, int seq, uint64_t prev_sid, int prev_seq) {
    if (sid != prev_sid) {
        return sid > prev_sid;
    }
    return seq > prev_seq;
}

std::string g_toast_msg;
ULONGLONG g_toast_expire_tick = 0;

// Background zero-IO RAM watcher thread state
HANDLE g_ram_thread = nullptr;
std::atomic<bool> g_ram_stop{false};
std::atomic<uintptr_t> g_cached_lua_region_base{0};
std::atomic<size_t> g_cached_lua_region_size{0};

void TrimRight(char* s) {
    size_t len = std::strlen(s);
    while (len > 0 && (s[len - 1] == '\r' || s[len - 1] == '\n' || s[len - 1] == ' ' || s[len - 1] == '\t')) {
        s[--len] = '\0';
    }
}

bool ParseCompactFields(const char* begin, size_t len, WaveHudState& out) {
    WaveHudState parsed{};
    bool got_seq = false;
    const char* p = begin;
    const char* end = begin + len;
    while (p < end) {
        const char* sep = static_cast<const char*>(std::memchr(p, '|', static_cast<size_t>(end - p)));
        const char* tok_end = sep ? sep : end;
        std::string tok(p, static_cast<size_t>(tok_end - p));
        while (!tok.empty() && (tok.back() == '\r' || tok.back() == '\n')) tok.pop_back();
        size_t eq = tok.find('=');
        if (eq != std::string::npos) {
            std::string k = tok.substr(0, eq);
            std::string v = tok.substr(eq + 1);
            if (k == "sid") { parsed.sid = std::strtoull(v.c_str(), nullptr, 10); }
            else if (k == "seq") { parsed.seq = std::atoi(v.c_str()); got_seq = true; }
            else if (k == "chapter") parsed.chapter = std::atoi(v.c_str());
            else if (k == "mode") parsed.mode = v;
            else if (k == "state") parsed.state = v;
            else if (k == "wave") parsed.wave = std::atoi(v.c_str());
            else if (k == "max_wave") parsed.max_wave = std::atoi(v.c_str());
            else if (k == "cycle") parsed.cycle = std::atoi(v.c_str());
            else if (k == "wave_title") parsed.wave_title = v;
            else if (k == "alive") parsed.alive = std::atoi(v.c_str());
            else if (k == "total") parsed.total = std::atoi(v.c_str());
            else if (k == "kills") parsed.kills = std::atoi(v.c_str());
            else if (k == "elapsed") parsed.elapsed = std::atoi(v.c_str());
            else if (k == "countdown") parsed.countdown = std::atoi(v.c_str());
            else if (k == "boss_name") parsed.boss_name = v;
            else if (k == "boss_hp") parsed.boss_hp = std::atoi(v.c_str());
            else if (k == "resupply_count") parsed.resupply_count = std::atoi(v.c_str());
            else if (k == "wap_id") parsed.wap_id = std::atoi(v.c_str());
            else if (k == "has_waves") parsed.has_waves = (std::atoi(v.c_str()) != 0);
        }
        if (!sep) break;
        p = sep + 1;
    }
    if (!got_seq || parsed.seq <= 0 || parsed.chapter <= 0) {
        return false;
    }
    out = std::move(parsed);
    return true;
}

bool ReadStateFile(const std::wstring& path, WaveHudState& out) {
    FILE* f = _wfopen(path.c_str(), L"rb");
    if (!f) {
        return false;
    }

    WaveHudState parsed{};
    bool got_seq = false;
    char line[256] = {};
    while (std::fgets(line, sizeof(line), f)) {
        char* eq = std::strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        char* k = line;
        char* v = eq + 1;
        TrimRight(v);

        if (std::strcmp(k, "sid") == 0) {
            parsed.sid = std::strtoull(v, nullptr, 10);
        } else if (std::strcmp(k, "seq") == 0) {
            parsed.seq = std::atoi(v);
            got_seq = true;
        } else if (std::strcmp(k, "chapter") == 0) {
            parsed.chapter = std::atoi(v);
        } else if (std::strcmp(k, "mode") == 0) {
            parsed.mode = v;
        } else if (std::strcmp(k, "state") == 0) {
            parsed.state = v;
        } else if (std::strcmp(k, "wave") == 0) {
            parsed.wave = std::atoi(v);
        } else if (std::strcmp(k, "max_wave") == 0) {
            parsed.max_wave = std::atoi(v);
        } else if (std::strcmp(k, "cycle") == 0) {
            parsed.cycle = std::atoi(v);
        } else if (std::strcmp(k, "wave_title") == 0) {
            parsed.wave_title = v;
        } else if (std::strcmp(k, "alive") == 0) {
            parsed.alive = std::atoi(v);
        } else if (std::strcmp(k, "total") == 0) {
            parsed.total = std::atoi(v);
        } else if (std::strcmp(k, "kills") == 0) {
            parsed.kills = std::atoi(v);
        } else if (std::strcmp(k, "elapsed") == 0) {
            parsed.elapsed = std::atoi(v);
        } else if (std::strcmp(k, "countdown") == 0) {
            parsed.countdown = std::atoi(v);
        } else if (std::strcmp(k, "boss_name") == 0) {
            parsed.boss_name = v;
        } else if (std::strcmp(k, "boss_hp") == 0) {
            parsed.boss_hp = std::atoi(v);
        } else if (std::strcmp(k, "resupply_count") == 0) {
            parsed.resupply_count = std::atoi(v);
        } else if (std::strcmp(k, "wap_id") == 0) {
            parsed.wap_id = std::atoi(v);
        } else if (std::strcmp(k, "ammo_low") == 0) {
            parsed.ammo_low = std::atoi(v);
        } else if (std::strcmp(k, "has_waves") == 0) {
            parsed.has_waves = (std::atoi(v) != 0);
        }
    }
    std::fclose(f);

    if (!got_seq) {
        return false;
    }
    out = std::move(parsed);
    return true;
}

// Pure-POD SEH-guarded scanner finding the highest (sid, seq) "LAMOD_WSTATE_V1|...|END#" inside one heap region.
struct RamBestMatch {
    uint64_t best_sid;
    int best_seq;
    size_t len;
    char buf[512];
};

void ScanRegionForWaveStateSEH(const uint8_t* base, size_t region_size, RamBestMatch* best) {
    if (!base || region_size < kRamSigPrefixLen + kRamSigSuffixLen + 8) {
        return;
    }
    g_in_mod_heap_scan = true;
    __try {
        const size_t search_end = region_size - kRamSigPrefixLen;
        size_t pos = 0;
        while (pos <= search_end) {
            const void* hit = std::memchr(base + pos, kRamSigPrefix[0], search_end - pos + 1);
            if (!hit) break;
            size_t idx = static_cast<size_t>(static_cast<const uint8_t*>(hit) - base);
            if (std::memcmp(base + idx, kRamSigPrefix, kRamSigPrefixLen) == 0) {
                const uint8_t* p_fields = base + idx + kRamSigPrefixLen;
                size_t max_rem = region_size - (idx + kRamSigPrefixLen);
                if (max_rem > sizeof(best->buf) - 1) max_rem = sizeof(best->buf) - 1;
                // Find "|END#" terminator
                for (size_t k = 0; k + kRamSigSuffixLen <= max_rem; ++k) {
                    if (p_fields[k] == '|' && std::memcmp(p_fields + k, kRamSigSuffix, kRamSigSuffixLen) == 0) {
                        uint64_t sid_val = 0;
                        size_t cursor = 0;
                        if (k >= 5 && std::memcmp(p_fields, "sid=", 4) == 0) {
                            cursor = 4;
                            while (cursor < k && p_fields[cursor] >= '0' && p_fields[cursor] <= '9') {
                                sid_val = sid_val * 10u + static_cast<uint64_t>(p_fields[cursor] - '0');
                                ++cursor;
                            }
                            if (cursor < k && p_fields[cursor] == '|') {
                                ++cursor;
                            }
                        }
                        if (cursor + 5 <= k && std::memcmp(p_fields + cursor, "seq=", 4) == 0) {
                            int seq_val = 0;
                            size_t d = cursor + 4;
                            while (d < k && p_fields[d] >= '0' && p_fields[d] <= '9') {
                                seq_val = seq_val * 10 + (p_fields[d] - '0');
                                ++d;
                            }
                            const bool is_better = (best->best_seq < 0) ||
                                                   (sid_val > best->best_sid) ||
                                                   (sid_val == best->best_sid && seq_val > best->best_seq);
                            if (seq_val > 0 && is_better && k < sizeof(best->buf)) {
                                best->best_sid = sid_val;
                                best->best_seq = seq_val;
                                best->len = k;
                                std::memcpy(best->buf, p_fields, k);
                                best->buf[k] = '\0';
                            }
                        }
                        break;
                    }
                }
            }
            pos = idx + 1;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    g_in_mod_heap_scan = false;
}

DWORD WINAPI RamWaveWatcherThread(LPVOID) {
    int idle_cycles = 0;
    while (!g_ram_stop.load(std::memory_order_acquire)) {
        Sleep(500);
        if (g_ram_stop.load(std::memory_order_acquire)) break;

        // Fast path: if file IPC or OutputDebugStringA updated within last 2s, no need to scan RAM
        {
            std::lock_guard<std::mutex> lock(g_bridge_mutex);
            if (g_last_change_tick != 0 && (GetTickCount64() - g_last_change_tick) < 1800 &&
                g_cached_lua_region_base.load(std::memory_order_relaxed) == 0) {
                continue;
            }
        }

        // First try cached Lua heap region (typically 1-5 ms)
        uintptr_t cached_base = g_cached_lua_region_base.load(std::memory_order_relaxed);
        if (cached_base != 0) {
            MEMORY_BASIC_INFORMATION mbi{};
            if (VirtualQuery(reinterpret_cast<LPCVOID>(cached_base), &mbi, sizeof(mbi)) == sizeof(mbi) &&
                mbi.State == MEM_COMMIT && mbi.Type == MEM_PRIVATE &&
                (mbi.Protect == PAGE_READWRITE || mbi.Protect == PAGE_EXECUTE_READWRITE)) {
                RamBestMatch best{};
                best.best_sid = 0;
                best.best_seq = -1;
                ScanRegionForWaveStateSEH(static_cast<const uint8_t*>(mbi.BaseAddress), mbi.RegionSize, &best);
                if (best.best_seq > 0) {
                    WaveHudState parsed{};
                    if (ParseCompactFields(best.buf, best.len, parsed)) {
                        std::lock_guard<std::mutex> lock(g_bridge_mutex);
                        if (IsNewerState(parsed.sid, parsed.seq, g_last_seen_sid, g_last_seen_seq)) {
                            const bool state_changed =
                                (g_state.chapter != parsed.chapter || g_state.sid != parsed.sid ||
                                 g_state.state != parsed.state || g_state.wave != parsed.wave);
                            g_last_seen_sid = parsed.sid;
                            g_last_seen_seq = parsed.seq;
                            g_last_change_tick = GetTickCount64();
                            parsed.active = true;
                            g_state = std::move(parsed);
                            if (state_changed) {
                                LOG_INFO("[WaveBridge][RAM] Ch%03d state=%s wave=%d/%d title='%s' alive=%d/%d kills=%d",
                                         g_state.chapter, g_state.state.c_str(), g_state.wave, g_state.max_wave,
                                         g_state.wave_title.c_str(), g_state.alive, g_state.total, g_state.kills);
                            }
                            idle_cycles = 0;
                            continue;
                        }
                    }
                }
            }
        }

        // Periodically do a full MEM_PRIVATE scan every 3s if cached region had no new updates
        if (++idle_cycles >= 6) {
            idle_cycles = 0;
            WaveBridge::Instance().ScanHeapForLatestWaveState(false);
        }
    }
    return 0;
}

}  // namespace

bool IsCurrentThreadInModHeapScan() {
    return g_in_mod_heap_scan;
}

void SetCurrentThreadInModHeapScan(bool active) {
    g_in_mod_heap_scan = active;
}

WaveBridge& WaveBridge::Instance() {
    static WaveBridge bridge;
    return bridge;
}

void WaveBridge::Initialize(const std::wstring& mods_dir) {
    {
        std::lock_guard<std::mutex> lock(g_bridge_mutex);
        g_mods_dir = mods_dir;
        g_state_path = mods_dir + L"\\wave_state.txt";
        g_cmd_path = mods_dir + L"\\wave_cmd.txt";
        g_state = WaveHudState{};
        g_last_seen_sid = 0;
        g_last_seen_seq = -1;
        g_last_poll_tick = 0;
        g_last_change_tick = 0;
        g_cached_lua_region_base.store(0, std::memory_order_relaxed);
        g_cached_lua_region_size.store(0, std::memory_order_relaxed);

        // Remove stale wave_state.txt from previous process so Title Menu starts clean
        DeleteFileW(g_state_path.c_str());

        uint64_t existing_seq = 0;
        if (FILE* f = _wfopen(g_cmd_path.c_str(), L"rb")) {
            char line[128] = {};
            while (std::fgets(line, sizeof(line), f)) {
                if (std::strncmp(line, "cmd_seq=", 8) == 0) {
                    existing_seq = std::strtoull(line + 8, nullptr, 10);
                    break;
                }
            }
            std::fclose(f);
        }
        g_cmd_seq.store(existing_seq, std::memory_order_relaxed);
        LOG_INFO("[WaveBridge] Initialized (mods=%ls, seed_cmd_seq=%llu)",
                 g_mods_dir.c_str(), static_cast<unsigned long long>(existing_seq));
    }

    g_ram_stop.store(false, std::memory_order_release);
    if (!g_ram_thread) {
        g_ram_thread = CreateThread(nullptr, 0, RamWaveWatcherThread, nullptr, 0, nullptr);
    }
}

void WaveBridge::Shutdown() {
    g_ram_stop.store(true, std::memory_order_release);
    if (g_ram_thread) {
        WaitForSingleObject(g_ram_thread, 1500);
        CloseHandle(g_ram_thread);
        g_ram_thread = nullptr;
    }
}

void WaveBridge::NotifyMapChange(int new_chapter) {
    std::lock_guard<std::mutex> lock(g_bridge_mutex);
    g_cached_lua_region_base.store(0, std::memory_order_relaxed);
    g_cached_lua_region_size.store(0, std::memory_order_relaxed);
    g_state.active = false;
    g_last_change_tick = 0;
    LOG_INFO("[WaveBridge] Map target switched to Ch%03d; cleared cached Lua heap region", new_chapter);
}

bool WaveBridge::ScanHeapForLatestWaveState(bool log_summary) {
    SYSTEM_INFO si{};
    GetSystemInfo(&si);
    uintptr_t addr = reinterpret_cast<uintptr_t>(si.lpMinimumApplicationAddress);
    const uintptr_t max_addr = reinterpret_cast<uintptr_t>(si.lpMaximumApplicationAddress);

    RamBestMatch best{};
    best.best_sid = 0;
    best.best_seq = -1;
    uintptr_t best_region_base = 0;
    size_t best_region_size = 0;
    MEMORY_BASIC_INFORMATION mbi{};
    constexpr size_t kMaxRegion = 4ull * 1024ull * 1024ull * 1024ull;

    while (addr < max_addr && VirtualQuery(reinterpret_cast<LPCVOID>(addr), &mbi, sizeof(mbi)) == sizeof(mbi)) {
        uintptr_t next_addr = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
        if (next_addr <= addr) break;

        const bool is_rw = (mbi.Protect == PAGE_READWRITE || mbi.Protect == PAGE_EXECUTE_READWRITE);
        if (mbi.State == MEM_COMMIT && mbi.Type == MEM_PRIVATE && is_rw &&
            mbi.RegionSize >= 64 && mbi.RegionSize <= kMaxRegion) {
            const uint64_t prev_sid = best.best_sid;
            const int prev_seq = best.best_seq;
            ScanRegionForWaveStateSEH(static_cast<const uint8_t*>(mbi.BaseAddress), mbi.RegionSize, &best);
            if (best.best_sid != prev_sid || best.best_seq != prev_seq) {
                best_region_base = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
                best_region_size = mbi.RegionSize;
            }
        }
        addr = next_addr;
    }

    if (best.best_seq <= 0) {
        if (log_summary) {
            LOG_INFO("[WaveBridge][RAM] No LAMOD_WSTATE_V1 found in process heap.");
        }
        return false;
    }

    if (log_summary) {
        LOG_INFO("[WaveBridge][RAM] Latest Lua state in heap (region=0x%llx): %s",
                 static_cast<unsigned long long>(best_region_base), best.buf);
    }

    if (best_region_base != 0) {
        g_cached_lua_region_base.store(best_region_base, std::memory_order_relaxed);
        g_cached_lua_region_size.store(best_region_size, std::memory_order_relaxed);
    }

    WaveHudState parsed{};
    if (!ParseCompactFields(best.buf, best.len, parsed)) {
        return false;
    }

    std::lock_guard<std::mutex> lock(g_bridge_mutex);
    if (IsNewerState(parsed.sid, parsed.seq, g_last_seen_sid, g_last_seen_seq)) {
        const bool state_changed =
            (g_state.chapter != parsed.chapter || g_state.sid != parsed.sid ||
             g_state.state != parsed.state || g_state.wave != parsed.wave);
        g_last_seen_sid = parsed.sid;
        g_last_seen_seq = parsed.seq;
        g_last_change_tick = GetTickCount64();
        parsed.active = true;
        g_state = std::move(parsed);
        if (state_changed) {
            LOG_INFO("[WaveBridge][RAM] Ch%03d state=%s wave=%d/%d title='%s' alive=%d/%d kills=%d",
                     g_state.chapter, g_state.state.c_str(), g_state.wave, g_state.max_wave,
                     g_state.wave_title.c_str(), g_state.alive, g_state.total, g_state.kills);
        }
    }
    return true;
}

void WaveBridge::PollStateIfDue() {
    const ULONGLONG now = GetTickCount64();
    if (now - g_last_poll_tick < kPollIntervalMs) {
        return;
    }

    std::lock_guard<std::mutex> lock(g_bridge_mutex);
    if (now - g_last_poll_tick < kPollIntervalMs) {
        return;
    }
    g_last_poll_tick = now;

    if (g_state_path.empty()) {
        return;
    }

    WaveHudState parsed{};
    if (ReadStateFile(g_state_path, parsed)) {
        if (parsed.sid != g_last_seen_sid || parsed.seq != g_last_seen_seq) {
            g_last_seen_sid = parsed.sid;
            g_last_seen_seq = parsed.seq;
            g_last_change_tick = now;
        }
        parsed.active = (g_last_change_tick != 0 && (now - g_last_change_tick) <= kActiveTimeoutMs);
        g_state = std::move(parsed);
    } else if (g_last_change_tick != 0 && (now - g_last_change_tick) <= kActiveTimeoutMs) {
        g_state.active = true;
    } else {
        g_state.active = false;
    }
}

bool WaveBridge::UpdateFromCompactLine(const char* line) {
    if (!line) return false;
    const char* p = std::strstr(line, kRamSigPrefix);
    if (!p) return false;
    p += kRamSigPrefixLen;
    const char* end = std::strstr(p, kRamSigSuffix);
    size_t len = end ? static_cast<size_t>(end - p) : std::strlen(p);

    WaveHudState parsed{};
    if (!ParseCompactFields(p, len, parsed)) {
        return false;
    }

    std::lock_guard<std::mutex> lock(g_bridge_mutex);
    const bool state_changed =
        (g_state.chapter != parsed.chapter || g_state.sid != parsed.sid ||
         g_state.state != parsed.state || g_state.wave != parsed.wave);
    g_last_seen_sid = parsed.sid;
    g_last_seen_seq = parsed.seq;
    g_last_change_tick = GetTickCount64();
    parsed.active = true;
    g_state = std::move(parsed);
    if (state_changed) {
        LOG_INFO("[WaveBridge][DBG] Ch%03d state=%s wave=%d/%d title='%s' alive=%d/%d kills=%d",
                 g_state.chapter, g_state.state.c_str(), g_state.wave, g_state.max_wave,
                 g_state.wave_title.c_str(), g_state.alive, g_state.total, g_state.kills);
    }
    return true;
}

WaveHudState WaveBridge::GetState() const {
    std::lock_guard<std::mutex> lock(g_bridge_mutex);
    return g_state;
}

bool WaveBridge::SendCommand(const char* cmd, const char* toast_message) {
    if (!cmd || !*cmd) {
        return false;
    }
    std::lock_guard<std::mutex> lock(g_bridge_mutex);
    if (g_mods_dir.empty()) {
        return false;
    }
    CreateDirectoryW(g_mods_dir.c_str(), nullptr);

    const uint64_t next_seq = g_cmd_seq.fetch_add(1, std::memory_order_relaxed) + 1;
    std::wstring tmp_path = g_cmd_path + L".tmp";
    FILE* f = _wfopen(tmp_path.c_str(), L"wb");
    if (!f) {
        f = _wfopen(g_cmd_path.c_str(), L"wb");
        if (!f) {
            LOG_ERROR("[WaveBridge] Failed to write command '%s'", cmd);
            return false;
        }
        std::fprintf(f, "cmd_seq=%llu\ncmd=%s\n",
                     static_cast<unsigned long long>(next_seq), cmd);
        std::fclose(f);
    } else {
        std::fprintf(f, "cmd_seq=%llu\ncmd=%s\n",
                     static_cast<unsigned long long>(next_seq), cmd);
        std::fclose(f);
        MoveFileExW(tmp_path.c_str(), g_cmd_path.c_str(), MOVEFILE_REPLACE_EXISTING);
    }

    if (toast_message && *toast_message) {
        g_toast_msg = toast_message;
        g_toast_expire_tick = GetTickCount64() + kToastDurationMs;
    }
    LOG_INFO("[WaveBridge] Sent command #%llu: %s",
             static_cast<unsigned long long>(next_seq), cmd);
    return true;
}

bool WaveBridge::GetActiveToast(std::string& out_message) const {
    std::lock_guard<std::mutex> lock(g_bridge_mutex);
    if (g_toast_msg.empty() || GetTickCount64() > g_toast_expire_tick) {
        return false;
    }
    out_message = g_toast_msg;
    return true;
}

uint64_t WaveBridge::GetLastCommandSeq() const {
    return g_cmd_seq.load(std::memory_order_relaxed);
}

}  // namespace core
