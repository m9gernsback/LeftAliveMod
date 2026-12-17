#include "core/gdat_patcher.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <mutex>

#include "core/config.h"
#include "core/logger.h"

namespace core {

namespace {

constexpr uint32_t kDt2H2 = 0xC9460C63u;
constexpr size_t kDt2HeaderSize = 128;
constexpr size_t kBilzHeaderSize = 16;
constexpr size_t kFixedPresetAndPadBytes = 48;
constexpr char kPadPrefix[] = "LAMOD:";

struct ChapterSlotMeta {
    int chapter_id;
    int primary_wap_id;
};

// Must match SUPPORTED_M2_CHAPTERS[*]["mod_wap_id"] in tools/build_m2_patch.py
constexpr ChapterSlotMeta kM2Chapters[] = {
    {10, 9},  {30, 9},  {60, 9},  {70, 9},  {80, 9}, {90, 9},
    {100, 9}, {110, 9}, {120, 9}, {130, 2}, {140, 9},
};

uint32_t GdatHash(const char* path) {
    uint32_t h = 37u;
    for (const unsigned char* p = reinterpret_cast<const unsigned char*>(path); *p; ++p) {
        h = h * 37u + static_cast<uint32_t>(*p);
    }
    return h;
}

uint16_t ReadU16LE(const uint8_t* p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

void WriteU16LE(uint8_t* p, uint16_t v) {
    p[0] = static_cast<uint8_t>(v & 0xFFu);
    p[1] = static_cast<uint8_t>((v >> 8) & 0xFFu);
}

uint32_t ReadU32LE(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

uint32_t ReadU32BE(const uint8_t* p) {
    return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) | static_cast<uint32_t>(p[3]);
}

uint64_t ReadU64LE(const uint8_t* p) {
    return static_cast<uint64_t>(ReadU32LE(p)) | (static_cast<uint64_t>(ReadU32LE(p + 4)) << 32);
}

size_t AlignedStrLen(const char* s) {
    size_t raw = std::strlen(s) + 1;
    return (raw + 3u) & ~size_t(3u);
}

std::mutex g_mgr_mutex;
std::wstring g_archive_path;
std::vector<DynamicWapSlot> g_slots;
bool g_loaded = false;
std::atomic<size_t> g_overlay_hits{0};
std::string g_last_status = "Not initialized";

}  // namespace

bool PatchFixedSizePlayerWapBlob(
    std::vector<uint8_t>& blob,
    int target_wap_id,
    const char* preset_id,
    int weapon_r_arm,
    int weapon_l_arm,
    int weapon_r_shd,
    int weapon_l_shd) {
    if (!preset_id || blob.size() < kDt2HeaderSize + kBilzHeaderSize + 16) {
        return false;
    }
    const uint8_t* bilz = blob.data() + kDt2HeaderSize;
    if (std::memcmp(bilz, "BILZ", 4) != 0) {
        return false;
    }
    uint32_t uncomp_sz = ReadU32BE(bilz + 4);
    uint32_t flag = ReadU32BE(bilz + 12);
    if (flag != 0 || kDt2HeaderSize + kBilzHeaderSize + uncomp_sz > blob.size()) {
        return false;
    }

    uint8_t* body = blob.data() + kDt2HeaderSize + kBilzHeaderSize;
    uint32_t num_rows = ReadU32LE(body + 4);
    if (num_rows < 2 || 8u + num_rows * 8u > uncomp_sz) {
        return false;
    }

    // Locate the target row whose col[0] == target_wap_id
    uint32_t found_row = 0;
    for (uint32_t r = 1; r < num_rows; ++r) {
        uint8_t* desc = body + 8 + r * 8;
        uint32_t data_off = ReadU32LE(desc);
        uint8_t col_cnt = desc[4];
        uint32_t meta_off = static_cast<uint32_t>(desc[5]) |
                            (static_cast<uint32_t>(desc[6]) << 8) |
                            (static_cast<uint32_t>(desc[7]) << 16);
        if (col_cnt < 12 || meta_off + col_cnt * 2u > uncomp_sz) {
            continue;
        }
        uint16_t tag0 = ReadU16LE(body + meta_off);
        uint8_t dt0 = static_cast<uint8_t>((tag0 >> 12) & 0xFu);
        uint32_t pos0 = data_off + (tag0 & 0xFFFu);
        int id_val = -1;
        if (dt0 == 5 && pos0 + 1 <= uncomp_sz) {
            id_val = body[pos0];
        } else if (dt0 == 6 && pos0 + 2 <= uncomp_sz) {
            id_val = static_cast<int16_t>(ReadU16LE(body + pos0));
        } else if (dt0 == 2 && pos0 + 4 <= uncomp_sz) {
            id_val = static_cast<int32_t>(ReadU32LE(body + pos0));
        }
        if (id_val == target_wap_id) {
            found_row = r;
            break;
        }
    }
    if (found_row == 0) {
        return false;
    }

    uint8_t* desc = body + 8 + found_row * 8;
    uint32_t data_off = ReadU32LE(desc);
    uint8_t col_cnt = desc[4];
    uint32_t meta_off = static_cast<uint32_t>(desc[5]) |
                        (static_cast<uint32_t>(desc[6]) << 8) |
                        (static_cast<uint32_t>(desc[7]) << 16);
    if (col_cnt < 12) {
        return false;
    }

    // Validate col[1] (LAMOD: pad string) and col[2] (preset_id) occupy exact 48-byte span
    uint16_t tag1 = ReadU16LE(body + meta_off + 2);
    uint16_t tag2 = ReadU16LE(body + meta_off + 4);
    uint16_t tag3 = ReadU16LE(body + meta_off + 6);
    if (((tag1 >> 12) & 0xFu) != 0 || ((tag2 >> 12) & 0xFu) != 0) {
        return false;
    }
    uint32_t rel1 = tag1 & 0xFFFu;
    uint32_t rel3 = tag3 & 0xFFFu;
    if (rel3 < rel1 || (rel3 - rel1) != kFixedPresetAndPadBytes) {
        return false;
    }
    if (data_off + rel1 + kFixedPresetAndPadBytes > uncomp_sz) {
        return false;
    }
    if (std::memcmp(body + data_off + rel1, kPadPrefix, sizeof(kPadPrefix) - 1) != 0) {
        return false;
    }

    // Validate weapon slots col[8..11] are all dtype=6 (int16)
    const int weapons[4] = {weapon_r_arm, weapon_l_arm, weapon_r_shd, weapon_l_shd};
    uint32_t weapon_offsets[4] = {};
    for (int i = 0; i < 4; ++i) {
        uint16_t tag = ReadU16LE(body + meta_off + (8 + i) * 2);
        if (((tag >> 12) & 0xFu) != 6) {
            return false;
        }
        uint32_t pos = data_off + (tag & 0xFFFu);
        if (pos + 2 > uncomp_sz) {
            return false;
        }
        weapon_offsets[i] = pos;
    }

    // Compute new complementary pad + preset lengths
    size_t preset_aligned = AlignedStrLen(preset_id);
    if (preset_aligned >= kFixedPresetAndPadBytes) {
        return false;
    }
    size_t pad_aligned = kFixedPresetAndPadBytes - preset_aligned;
    if (pad_aligned < AlignedStrLen(kPadPrefix)) {
        return false;
    }

    // Rewrite [rel1 .. rel1 + 48) in place
    uint8_t* span = body + data_off + rel1;
    std::memset(span, 0, kFixedPresetAndPadBytes);
    size_t prefix_len = sizeof(kPadPrefix) - 1;
    std::memcpy(span, kPadPrefix, prefix_len);
    size_t spaces = (pad_aligned - 1) - prefix_len;
    if (spaces > 0) {
        std::memset(span + prefix_len, ' ', spaces);
    }
    span[pad_aligned - 1] = '\0';

    std::memcpy(span + pad_aligned, preset_id, std::strlen(preset_id) + 1);

    // Update col[2] meta tag relative offset (col[3..end] remain unchanged!)
    uint16_t new_tag2 = static_cast<uint16_t>((rel1 + pad_aligned) & 0xFFFu);
    WriteU16LE(body + meta_off + 4, new_tag2);

    // Rewrite 4 weapon IDs as int16 little-endian
    for (int i = 0; i < 4; ++i) {
        WriteU16LE(body + weapon_offsets[i], static_cast<uint16_t>(static_cast<int16_t>(weapons[i])));
    }

    return true;
}

ModArchiveManager& ModArchiveManager::Instance() {
    static ModArchiveManager mgr;
    return mgr;
}

bool ModArchiveManager::Initialize(const std::wstring& mod_archive_path) {
    std::lock_guard<std::mutex> lock(g_mgr_mutex);
    g_archive_path = mod_archive_path;
    g_slots.clear();
    g_loaded = false;

    FILE* f = _wfopen(mod_archive_path.c_str(), L"rb");
    if (!f) {
        g_last_status = "GxArchivedFile004.mod.dat not found (run tools/build_m2_patch.py)";
        LOG_WARN("[ModArchive] %s", g_last_status.c_str());
        return false;
    }

    uint8_t header[8] = {};
    if (std::fread(header, 1, 8, f) != 8 || std::memcmp(header, "GDAT", 4) != 0) {
        std::fclose(f);
        g_last_status = "Invalid GDAT header in GxArchivedFile004.mod.dat";
        LOG_ERROR("[ModArchive] %s", g_last_status.c_str());
        return false;
    }

    uint32_t count = ReadU32LE(header + 4);
    std::vector<uint8_t> table(static_cast<size_t>(count) * 20u);
    if (std::fread(table.data(), 1, table.size(), f) != table.size()) {
        std::fclose(f);
        g_last_status = "Truncated GDAT entry table";
        LOG_ERROR("[ModArchive] %s", g_last_status.c_str());
        return false;
    }

    // Precompute target h1 hashes for all 11 M2 chapters
    struct TargetHash {
        int chapter_id;
        int wap_id;
        uint32_t h1;
    };
    std::vector<TargetHash> targets;
    targets.reserve(sizeof(kM2Chapters) / sizeof(kM2Chapters[0]));
    for (const auto& meta : kM2Chapters) {
        char path_buf[128] = {};
        std::snprintf(path_buf, sizeof(path_buf),
                      "asset/mission/csv/missionData%03d/playerWapPlacementData%03d",
                      meta.chapter_id, meta.chapter_id);
        targets.push_back({meta.chapter_id, meta.primary_wap_id, GdatHash(path_buf)});
    }

    for (uint32_t i = 0; i < count; ++i) {
        const uint8_t* e = table.data() + static_cast<size_t>(i) * 20u;
        uint32_t h1 = ReadU32LE(e + 0);
        uint32_t h2 = ReadU32LE(e + 4);
        if (h2 != kDt2H2) continue;
        for (const auto& t : targets) {
            if (t.h1 == h1) {
                uint64_t off = ReadU64LE(e + 8);
                uint32_t sz = ReadU32LE(e + 16);
                std::vector<uint8_t> blob(sz);
                if (_fseeki64(f, static_cast<__int64>(off), SEEK_SET) == 0 &&
                    std::fread(blob.data(), 1, sz, f) == sz) {
                    g_slots.push_back({t.chapter_id, t.wap_id, h1, off, sz, std::move(blob)});
                }
                break;
            }
        }
    }

    std::fclose(f);
    g_loaded = !g_slots.empty();
    char msg[160] = {};
    std::snprintf(msg, sizeof(msg), "Loaded GxArchivedFile004.mod.dat (%u entries, %zu dynamic Wanzer slots)",
                  count, g_slots.size());
    g_last_status = msg;
    LOG_INFO("[ModArchive] %s", g_last_status.c_str());
    return g_loaded;
}

LoadoutApplyResult ModArchiveManager::ApplyCurrentLoadout(bool write_disk_archive) {
    std::lock_guard<std::mutex> lock(g_mgr_mutex);
    LoadoutApplyResult res;
    const auto& cfg = ModConfig::Instance();
    cfg.SaveToDisk();

    if (!g_loaded || g_slots.empty()) {
        res.ok = false;
        res.message = "Mod archive not loaded; saved loadout.ini for next launch.";
        g_last_status = res.message;
        return res;
    }

    const char* preset = cfg.SelectedWanzer().preset_id;
    size_t mem_ok = 0;
    for (auto& slot : g_slots) {
        if (PatchFixedSizePlayerWapBlob(slot.current_blob,
                                        slot.primary_wap_id,
                                        preset,
                                        cfg.weapon_r_arm,
                                        cfg.weapon_l_arm,
                                        cfg.weapon_r_shd,
                                        cfg.weapon_l_shd)) {
            ++mem_ok;
        }
    }

    size_t disk_ok = 0;
    if (write_disk_archive && mem_ok > 0 && !g_archive_path.empty()) {
        HANDLE h = CreateFileW(g_archive_path.c_str(),
                               GENERIC_WRITE,
                               FILE_SHARE_READ | FILE_SHARE_WRITE,
                               nullptr,
                               OPEN_EXISTING,
                               FILE_ATTRIBUTE_NORMAL,
                               nullptr);
        if (h != INVALID_HANDLE_VALUE) {
            for (const auto& slot : g_slots) {
                LARGE_INTEGER li{};
                li.QuadPart = static_cast<LONGLONG>(slot.file_offset);
                if (SetFilePointerEx(h, li, nullptr, FILE_BEGIN)) {
                    DWORD written = 0;
                    if (WriteFile(h, slot.current_blob.data(),
                                  static_cast<DWORD>(slot.current_blob.size()),
                                  &written, nullptr) &&
                        written == slot.current_blob.size()) {
                        ++disk_ok;
                    }
                }
            }
            FlushFileBuffers(h);
            CloseHandle(h);
        }
    }

    res.ok = (mem_ok > 0);
    res.memory_slots_updated = mem_ok;
    res.disk_slots_updated = disk_ok;
    char buf[220] = {};
    std::snprintf(buf, sizeof(buf),
                  "Applied %s [%d/%d/%d/%d] -> mem=%zu/%zu, disk=%zu/%zu",
                  preset, cfg.weapon_r_arm, cfg.weapon_l_arm, cfg.weapon_r_shd, cfg.weapon_l_shd,
                  mem_ok, g_slots.size(), disk_ok, g_slots.size());
    res.message = buf;
    g_last_status = res.message;
    LOG_INFO("[ModArchive] %s", res.message.c_str());
    return res;
}

size_t ModArchiveManager::OverlayReadRange(uint64_t read_offset, uint8_t* dst_buffer, size_t read_len) {
    if (!dst_buffer || read_len == 0) return 0;
    std::lock_guard<std::mutex> lock(g_mgr_mutex);
    if (!g_loaded || g_slots.empty()) return 0;

    uint64_t read_end = read_offset + read_len;
    size_t total_overlaid = 0;
    for (const auto& slot : g_slots) {
        uint64_t slot_start = slot.file_offset;
        uint64_t slot_end = slot.file_offset + slot.current_blob.size();
        if (read_end <= slot_start || read_offset >= slot_end) {
            continue;
        }
        uint64_t ov_start = std::max(read_offset, slot_start);
        uint64_t ov_end = std::min(read_end, slot_end);
        size_t copy_len = static_cast<size_t>(ov_end - ov_start);
        std::memcpy(dst_buffer + (ov_start - read_offset),
                    slot.current_blob.data() + (ov_start - slot_start),
                    copy_len);
        total_overlaid += copy_len;
        g_overlay_hits.fetch_add(1, std::memory_order_relaxed);
    }
    return total_overlaid;
}

bool ModArchiveManager::IsLoaded() const {
    std::lock_guard<std::mutex> lock(g_mgr_mutex);
    return g_loaded;
}

size_t ModArchiveManager::GetTrackedSlotCount() const {
    std::lock_guard<std::mutex> lock(g_mgr_mutex);
    return g_slots.size();
}

size_t ModArchiveManager::GetOverlayHitCount() const {
    return g_overlay_hits.load(std::memory_order_relaxed);
}

const std::wstring& ModArchiveManager::GetArchivePath() const {
    return g_archive_path;
}

std::string ModArchiveManager::GetLastApplyStatus() const {
    std::lock_guard<std::mutex> lock(g_mgr_mutex);
    return g_last_status;
}

}  // namespace core
