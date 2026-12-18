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
constexpr ULONGLONG kActiveTimeoutMs = 4500;
constexpr ULONGLONG kToastDurationMs = 2800;

std::mutex g_bridge_mutex;
std::wstring g_mods_dir;
std::wstring g_state_path;
std::wstring g_cmd_path;

WaveHudState g_state{};
int g_last_seen_seq = -1;
ULONGLONG g_last_poll_tick = 0;
ULONGLONG g_last_change_tick = 0;
std::atomic<uint64_t> g_cmd_seq{0};

std::string g_toast_msg;
ULONGLONG g_toast_expire_tick = 0;

void TrimRight(char* s) {
    size_t len = std::strlen(s);
    while (len > 0 && (s[len - 1] == '\r' || s[len - 1] == '\n' || s[len - 1] == ' ' || s[len - 1] == '\t')) {
        s[--len] = '\0';
    }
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

        if (std::strcmp(k, "seq") == 0) {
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

}  // namespace

WaveBridge& WaveBridge::Instance() {
    static WaveBridge bridge;
    return bridge;
}

void WaveBridge::Initialize(const std::wstring& mods_dir) {
    std::lock_guard<std::mutex> lock(g_bridge_mutex);
    g_mods_dir = mods_dir;
    g_state_path = mods_dir + L"\\wave_state.txt";
    g_cmd_path = mods_dir + L"\\wave_cmd.txt";
    g_state = WaveHudState{};
    g_last_seen_seq = -1;
    g_last_poll_tick = 0;
    g_last_change_tick = 0;

    // Remove stale wave_state.txt from previous process so Title Menu starts clean
    DeleteFileW(g_state_path.c_str());

    // Seed cmd_seq from existing wave_cmd.txt if present so monotonic sequence never regresses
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
        if (parsed.seq != g_last_seen_seq) {
            g_last_seen_seq = parsed.seq;
            g_last_change_tick = now;
        }
        parsed.active = (g_last_change_tick != 0 && (now - g_last_change_tick) <= kActiveTimeoutMs);
        g_state = std::move(parsed);
    } else if (g_last_change_tick != 0 && (now - g_last_change_tick) <= kActiveTimeoutMs) {
        // Keep active if recently updated via OutputDebugStringA channel
        g_state.active = true;
    } else {
        g_state.active = false;
    }
}

bool WaveBridge::UpdateFromCompactLine(const char* line) {
    if (!line) return false;
    const char* p = std::strstr(line, "LAMOD_HUD|");
    if (!p) return false;
    p += 10;

    WaveHudState parsed{};
    bool got_seq = false;
    while (*p) {
        const char* sep = std::strchr(p, '|');
        std::string tok = sep ? std::string(p, static_cast<size_t>(sep - p)) : std::string(p);
        while (!tok.empty() && (tok.back() == '\r' || tok.back() == '\n')) tok.pop_back();
        size_t eq = tok.find('=');
        if (eq != std::string::npos) {
            std::string k = tok.substr(0, eq);
            std::string v = tok.substr(eq + 1);
            if (k == "seq") { parsed.seq = std::atoi(v.c_str()); got_seq = true; }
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
    if (!got_seq) return false;

    std::lock_guard<std::mutex> lock(g_bridge_mutex);
    const bool state_changed = (g_state.state != parsed.state || g_state.wave != parsed.wave);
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
