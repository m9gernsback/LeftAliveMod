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

constexpr char kMissionParamRow10Sig[] = "LAMOD_MP_ROW10:";
constexpr size_t kMissionParamRow10SigLen = sizeof(kMissionParamRow10Sig) - 1;
constexpr size_t kMissionParamRow1Bytes = 256;

struct ChapterSlotMeta {
    int chapter_id;
    int primary_wap_id;
};

// Must match SUPPORTED_M3_CHAPTERS[*]["mod_wap_id"] in tools/build_m2_patch.py (all 16 chapters)
constexpr ChapterSlotMeta kM3Chapters[] = {
    {10, 9},  {20, 9},  {21, 9},  {30, 9},  {40, 9},  {50, 9},  {60, 9},  {70, 9},
    {80, 9},  {90, 9},  {100, 9}, {110, 9}, {120, 9}, {130, 2}, {140, 9}, {141, 9},
};

struct ChapterMissionParam {
    int chapter_id;
    int map_id;
    const char* loading_key;
    int next_chapter_id;       // -1 = None
    int col9_flag;             // -1 = None
    const char* aipath;        // nullptr = None
    int col13_flag;            // -1 = None
    const char* protagonist;   // chr001 / chr002 / chr003
    int col15_flag;            // 0 or 1
    const char* alert_flag;    // nullptr = None
    const char* npc_graph;     // nullptr = None
    const char* weather_snd;
    const char* reverb_preset;
};

// Verified 1-to-1 against official asset/mission/csv/missionParamData
constexpr ChapterMissionParam kChapterMissionParams[] = {
    {10,  10, "event_string_menu_mission_start_chapter10",  20,  1, "chapter010_aipath", -1, "chr002", 0, "G_FLAG_ALERTMAP_CH010", nullptr,      "amb_weather_city",     "suburban_outdoor"},
    {20,  30, "event_string_menu_mission_start_chapter20",  21, -1, nullptr,             -1, "chr003", 0, "G_FLAG_ALERTMAP_CH020", nullptr,      "amb_weather_slum",     "slum_outdoor"},
    {21,  30, "event_string_menu_mission_start_chapter21",  30,  1, "chapter020_aipath", -1, "chr003", 1, nullptr,                 "chapter020", "amb_weather_slum",     "slum_outdoor"},
    {30,  10, "event_string_menu_mission_start_chapter30",  40,  1, "chapter030_aipath", -1, "chr002", 0, nullptr,                 "chapter030", "amb_weather_city",     "suburban_outdoor"},
    {40,  20, "event_string_menu_mission_start_chapter40",  50,  1, "chapter040_aipath", -1, "chr003", 1, nullptr,                 "chapter040", "amb_weather_city",     "city_outdoor"},
    {50,  20, "event_string_menu_mission_start_chapter50",  60,  1, "chapter050_aipath", -1, "chr001", 0, nullptr,                 "chapter050", "amb_weather_city",     "city_outdoor"},
    {60,  20, "event_string_menu_mission_start_chapter60",  70,  1, "chapter060_aipath", -1, "chr002", 0, nullptr,                 "chapter060", "amb_weather_city",     "city_outdoor"},
    {70,  40, "event_string_menu_mission_start_chapter70",  80,  1, "chapter070_aipath", -1, "chr003", 1, nullptr,                 "chapter070", "amb_weather_harbour",  "port_outdoor"},
    {80,  30, "event_string_menu_mission_start_chapter80",  90,  1, "chapter080_aipath", -1, "chr002", 0, nullptr,                 "chapter080", "amb_weather_slum",     "slum_outdoor"},
    {90,  10, "event_string_menu_mission_start_chapter90", 100,  1, "chapter090_aipath", -1, "chr001", 0, nullptr,                 "chapter090", "amb_weather_city",     "suburban_outdoor"},
    {100, 40, "event_string_menu_mission_start_chapter100",110,  1, "chapter100_aipath", -1, "chr002", 0, nullptr,                 "chapter100", "amb_weather_harbour",  "port_outdoor"},
    {110, 40, "event_string_menu_mission_start_chapter110",120,  1, "chapter110_aipath",  2, "chr001", 0, nullptr,                 "chapter110", "amb_weather_harbour",  "port_outdoor"},
    {120, 50, "event_string_menu_mission_start_chapter120",130,  1, "chapter120_aipath", -1, "chr003", 1, nullptr,                 nullptr,      "amb_weather_new_city", "newcity_outdoor"},
    {130, 50, "event_string_menu_mission_start_chapter130",140,  1, "chapter130_aipath",  2, "chr002", 0, nullptr,                 nullptr,      "amb_weather_new_city", "newcity_outdoor"},
    {140, 50, "event_string_menu_mission_start_chapter140",141, -1, "chapter140_aipath", -1, "chr001", 0, nullptr,                 nullptr,      "amb_weather_new_city", "newcity_outdoor"},
    {141, 60, "event_string_menu_mission_start_chapter141", -1, -1, "chapter141_aipath", -1, "chr001", 0, nullptr,                 nullptr,      "amb_weather_new_city", "newcity_outdoor"},
};

const ChapterMissionParam* FindChapterMissionParam(int chapter_id) {
    for (const auto& mp : kChapterMissionParams) {
        if (mp.chapter_id == chapter_id) {
            return &mp;
        }
    }
    return nullptr;
}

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

// Helper writers for fixed-capacity missionParamData Row 1 (256-byte layout matching build_m2_patch.py)
void WriteRow1I16(uint8_t* meta, uint8_t* payload, int col, uint16_t off, int value) {
    WriteU16LE(payload + off, static_cast<uint16_t>(static_cast<int16_t>(value)));
    WriteU16LE(meta + col * 2, static_cast<uint16_t>((6u << 12) | (off & 0xFFFu)));
}

void WriteRow1OptI16(uint8_t* meta, uint8_t* payload, int col, uint16_t off, int value) {
    if (value < 0) {
        WriteU16LE(meta + col * 2, 0x8000u);
    } else {
        WriteRow1I16(meta, payload, col, off, value);
    }
}

void WriteRow1U8(uint8_t* meta, uint8_t* payload, int col, uint16_t off, int value) {
    payload[off] = static_cast<uint8_t>(value & 0xFF);
    WriteU16LE(meta + col * 2, static_cast<uint16_t>((5u << 12) | (off & 0xFFFu)));
}

void WriteRow1OptU8(uint8_t* meta, uint8_t* payload, int col, uint16_t off, int value) {
    if (value < 0) {
        WriteU16LE(meta + col * 2, 0x8000u);
    } else {
        WriteRow1U8(meta, payload, col, off, value);
    }
}

bool WriteRow1Str(uint8_t* meta, uint8_t* payload, int col, uint16_t off, size_t cap, const char* s) {
    if (!s) {
        WriteU16LE(meta + col * 2, 0x8000u);
        return true;
    }
    size_t len = std::strlen(s) + 1;
    if (len > cap) return false;
    std::memset(payload + off, 0, cap);
    std::memcpy(payload + off, s, len);
    WriteU16LE(meta + col * 2, static_cast<uint16_t>(off & 0xFFFu));
    return true;
}

// Patches a decompressed missionParamData dt2 body (starting at max_cols, num_rows) in-place.
bool PatchMissionParamDt2BodyInPlace(uint8_t* body, size_t body_len, int target_chapter_id) {
    const ChapterMissionParam* mp = FindChapterMissionParam(target_chapter_id);
    if (!mp || !body || body_len < 16 + kMissionParamRow1Bytes) {
        return false;
    }
    uint32_t max_cols = ReadU32LE(body + 0);
    uint32_t num_rows = ReadU32LE(body + 4);
    if (max_cols < 22 || num_rows < 17 || 8u + num_rows * 8u > body_len) {
        return false;
    }

    const uint8_t* desc1 = body + 8 + 1 * 8;
    uint32_t data_off = ReadU32LE(desc1);
    uint8_t col_cnt = desc1[4];
    uint32_t meta_off = static_cast<uint32_t>(desc1[5]) |
                        (static_cast<uint32_t>(desc1[6]) << 8) |
                        (static_cast<uint32_t>(desc1[7]) << 16);
    if (col_cnt != 22 || meta_off + 44u > body_len || data_off + kMissionParamRow1Bytes > body_len) {
        return false;
    }

    uint8_t* payload = body + data_off;
    uint8_t* meta = body + meta_off;

    // Verify unmistakable LAMOD_MP_ROW10: signature at col[1] (offset 4)
    if (std::memcmp(payload + 4, kMissionParamRow10Sig, kMissionParamRow10SigLen) != 0) {
        return false;
    }

    // Rewrite all 22 columns at fixed offsets (total 256 bytes, exact byte size preserved)
    std::memset(payload, 0, kMissionParamRow1Bytes);
    WriteRow1I16(meta, payload, 0, 0, 10);
    if (!WriteRow1Str(meta, payload, 1, 4, 20, kMissionParamRow10Sig)) return false;
    WriteRow1I16(meta, payload, 2, 24, mp->chapter_id);
    WriteRow1I16(meta, payload, 3, 28, mp->chapter_id);
    WriteRow1I16(meta, payload, 4, 32, mp->map_id);
    WriteRow1I16(meta, payload, 5, 36, mp->map_id);
    if (!WriteRow1Str(meta, payload, 6, 40, 48, mp->loading_key)) return false;
    WriteRow1I16(meta, payload, 7, 88, 200);
    WriteRow1OptI16(meta, payload, 8, 92, mp->next_chapter_id);
    WriteRow1OptU8(meta, payload, 9, 96, mp->col9_flag);
    WriteRow1U8(meta, payload, 10, 100, 1);
    if (!WriteRow1Str(meta, payload, 11, 104, 24, mp->aipath)) return false;
    WriteRow1U8(meta, payload, 12, 128, 1);
    WriteRow1OptU8(meta, payload, 13, 132, mp->col13_flag);
    if (!WriteRow1Str(meta, payload, 14, 136, 12, mp->protagonist)) return false;
    WriteRow1U8(meta, payload, 15, 148, mp->col15_flag);
    if (!WriteRow1Str(meta, payload, 16, 152, 28, mp->alert_flag)) return false;
    if (!WriteRow1Str(meta, payload, 17, 180, 16, mp->npc_graph)) return false;
    if (!WriteRow1Str(meta, payload, 18, 196, 28, mp->weather_snd)) return false;
    if (!WriteRow1Str(meta, payload, 19, 224, 24, mp->reverb_preset)) return false;
    WriteRow1U8(meta, payload, 20, 248, 1);
    WriteRow1U8(meta, payload, 21, 252, 0);
    return true;
}

struct ExpectedMpLayout {
    uint32_t max_cols;
    uint32_t num_rows;
    uint32_t r1_data_off;
    uint32_t r1_meta_off;
    uint32_t body_len;
    const uint8_t* exclude_start;
    const uint8_t* exclude_end;
};

// Pure-POD SEH-guarded heap region scanner for Orochi 4's live ResCsvParam missionParamData cache.
// Never touches MEM_IMAGE executable code or Denuvo sections (only MEM_PRIVATE RW data heaps).
size_t ScanAndPatchHeapRegionSEH(
    uint8_t* base,
    size_t region_size,
    const ExpectedMpLayout* exp,
    int target_chapter_id,
    size_t* out_raw_sig_hits) {
    size_t patched = 0;
    size_t raw_hits = 0;
    const size_t sig_rel_in_body = static_cast<size_t>(exp->r1_data_off) + 4u;
    if (region_size < kMissionParamRow10SigLen) {
        return 0;
    }

    __try {
        const size_t search_end = region_size - kMissionParamRow10SigLen;
        size_t pos = 0;
        while (pos <= search_end) {
            void* hit = std::memchr(base + pos, kMissionParamRow10Sig[0], search_end - pos + 1);
            if (!hit) break;
            size_t idx = static_cast<size_t>(static_cast<uint8_t*>(hit) - base);
            if (std::memcmp(base + idx, kMissionParamRow10Sig, kMissionParamRow10SigLen) == 0) {
                uint8_t* hit_ptr = base + idx;
                // Skip our own ModArchiveManager buffer
                if (hit_ptr >= exp->exclude_start && hit_ptr < exp->exclude_end) {
                    pos = idx + 1;
                    continue;
                }
                ++raw_hits;
                if (idx >= sig_rel_in_body) {
                    uint8_t* candidate_body = base + (idx - sig_rel_in_body);
                    if (candidate_body >= base &&
                        static_cast<size_t>(candidate_body - base) + exp->body_len <= region_size) {
                        // Strict header + Row 1 descriptor match prevents any false positive
                        if (ReadU32LE(candidate_body + 0) == exp->max_cols &&
                            ReadU32LE(candidate_body + 4) == exp->num_rows) {
                            const uint8_t* d1 = candidate_body + 16;
                            uint32_t d_off = ReadU32LE(d1);
                            uint8_t c_cnt = d1[4];
                            uint32_t m_off = static_cast<uint32_t>(d1[5]) |
                                             (static_cast<uint32_t>(d1[6]) << 8) |
                                             (static_cast<uint32_t>(d1[7]) << 16);
                            if (d_off == exp->r1_data_off && c_cnt == 22 && m_off == exp->r1_meta_off) {
                                if (PatchMissionParamDt2BodyInPlace(candidate_body, exp->body_len, target_chapter_id)) {
                                    ++patched;
                                }
                            }
                        }
                    }
                }
            }
            pos = idx + 1;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        // Ignore pages concurrently decommitted by another game thread
    }
    if (out_raw_sig_hits) *out_raw_sig_hits += raw_hits;
    return patched;
}

std::mutex g_mgr_mutex;
std::wstring g_archive_path;
std::vector<DynamicWapSlot> g_slots;
DynamicMissionParamSlot g_mission_param_slot;
bool g_loaded = false;
std::atomic<size_t> g_overlay_hits{0};
std::atomic<size_t> g_mp_read_count{0};
std::atomic<size_t> g_last_ram_mp_patched{0};
std::string g_last_status = "Not initialized";

size_t PatchLiveMissionParamInHeap(int target_chapter_id) {
    if (!g_mission_param_slot.loaded ||
        g_mission_param_slot.current_blob.size() < kDt2HeaderSize + kBilzHeaderSize + 32) {
        return 0;
    }
    const uint8_t* bilz = g_mission_param_slot.current_blob.data() + kDt2HeaderSize;
    if (std::memcmp(bilz, "BILZ", 4) != 0) return 0;
    uint32_t uncomp_sz = ReadU32BE(bilz + 4);
    uint32_t flag = ReadU32BE(bilz + 12);
    if (flag != 0 || kDt2HeaderSize + kBilzHeaderSize + uncomp_sz > g_mission_param_slot.current_blob.size()) {
        return 0;
    }

    const uint8_t* body = g_mission_param_slot.current_blob.data() + kDt2HeaderSize + kBilzHeaderSize;
    const uint8_t* d1 = body + 16;
    ExpectedMpLayout exp{};
    exp.max_cols = ReadU32LE(body + 0);
    exp.num_rows = ReadU32LE(body + 4);
    exp.r1_data_off = ReadU32LE(d1);
    exp.r1_meta_off = static_cast<uint32_t>(d1[5]) |
                      (static_cast<uint32_t>(d1[6]) << 8) |
                      (static_cast<uint32_t>(d1[7]) << 16);
    exp.body_len = uncomp_sz;
    exp.exclude_start = g_mission_param_slot.current_blob.data();
    exp.exclude_end = exp.exclude_start + g_mission_param_slot.current_blob.size();

    SYSTEM_INFO si{};
    GetSystemInfo(&si);
    uintptr_t addr = reinterpret_cast<uintptr_t>(si.lpMinimumApplicationAddress);
    const uintptr_t max_addr = reinterpret_cast<uintptr_t>(si.lpMaximumApplicationAddress);

    const ULONGLONG t0 = GetTickCount64();
    size_t total_patched = 0;
    size_t total_raw_hits = 0;
    size_t regions_scanned = 0;
    uint64_t bytes_scanned = 0;
    MEMORY_BASIC_INFORMATION mbi{};
    // Orochi 4 allocates large TLSFAllocatorHeap arenas (> 64 MB), so allow up to 4 GB MEM_PRIVATE RW regions.
    constexpr size_t kMaxHeapRegionBytes = 4ull * 1024ull * 1024ull * 1024ull;

    while (addr < max_addr && VirtualQuery(reinterpret_cast<LPCVOID>(addr), &mbi, sizeof(mbi)) == sizeof(mbi)) {
        uintptr_t next_addr = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
        if (next_addr <= addr) break;

        const bool is_rw = (mbi.Protect == PAGE_READWRITE || mbi.Protect == PAGE_EXECUTE_READWRITE);
        if (mbi.State == MEM_COMMIT &&
            mbi.Type == MEM_PRIVATE &&
            is_rw &&
            mbi.RegionSize >= exp.body_len &&
            mbi.RegionSize <= kMaxHeapRegionBytes) {
            ++regions_scanned;
            bytes_scanned += mbi.RegionSize;
            total_patched += ScanAndPatchHeapRegionSEH(
                static_cast<uint8_t*>(mbi.BaseAddress),
                mbi.RegionSize,
                &exp,
                target_chapter_id,
                &total_raw_hits);
        }
        addr = next_addr;
    }

    const ULONGLONG elapsed_ms = GetTickCount64() - t0;
    LOG_INFO("[ModArchive] Heap scan for missionParamData: regions=%zu, scanned=%.1f MB, raw_sig_hits=%zu, dt2_patched=%zu (%llu ms)",
             regions_scanned,
             static_cast<double>(bytes_scanned) / (1024.0 * 1024.0),
             total_raw_hits,
             total_patched,
             static_cast<unsigned long long>(elapsed_ms));
    return total_patched;
}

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

bool PatchFixedSizeMissionParamBlob(std::vector<uint8_t>& blob, int target_chapter_id) {
    if (blob.size() < kDt2HeaderSize + kBilzHeaderSize + 32) {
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
    return PatchMissionParamDt2BodyInPlace(body, uncomp_sz, target_chapter_id);
}

ModArchiveManager& ModArchiveManager::Instance() {
    static ModArchiveManager mgr;
    return mgr;
}

bool ModArchiveManager::Initialize(const std::wstring& mod_archive_path) {
    std::lock_guard<std::mutex> lock(g_mgr_mutex);
    g_archive_path = mod_archive_path;
    g_slots.clear();
    g_mission_param_slot = DynamicMissionParamSlot{};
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

    // Precompute target h1 hashes for all 16 M3 chapters + missionParamData
    struct TargetHash {
        int chapter_id;
        int wap_id;
        uint32_t h1;
    };
    std::vector<TargetHash> targets;
    targets.reserve(sizeof(kM3Chapters) / sizeof(kM3Chapters[0]));
    for (const auto& meta : kM3Chapters) {
        char path_buf[128] = {};
        std::snprintf(path_buf, sizeof(path_buf),
                      "asset/mission/csv/missionData%03d/playerWapPlacementData%03d",
                      meta.chapter_id, meta.chapter_id);
        targets.push_back({meta.chapter_id, meta.primary_wap_id, GdatHash(path_buf)});
    }
    const uint32_t mp_h1 = GdatHash("asset/mission/csv/missionParamData");

    for (uint32_t i = 0; i < count; ++i) {
        const uint8_t* e = table.data() + static_cast<size_t>(i) * 20u;
        uint32_t h1 = ReadU32LE(e + 0);
        uint32_t h2 = ReadU32LE(e + 4);
        if (h2 != kDt2H2) continue;

        if (h1 == mp_h1) {
            uint64_t off = ReadU64LE(e + 8);
            uint32_t sz = ReadU32LE(e + 16);
            std::vector<uint8_t> blob(sz);
            if (_fseeki64(f, static_cast<__int64>(off), SEEK_SET) == 0 &&
                std::fread(blob.data(), 1, sz, f) == sz) {
                g_mission_param_slot.loaded = true;
                g_mission_param_slot.h1 = h1;
                g_mission_param_slot.file_offset = off;
                g_mission_param_slot.byte_size = sz;
                g_mission_param_slot.current_blob = std::move(blob);
            }
            continue;
        }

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
    char msg[200] = {};
    std::snprintf(msg, sizeof(msg),
                  "Loaded GxArchivedFile004.mod.dat (%u entries, %zu/16 Wanzer chapters, missionParam=%s)",
                  count, g_slots.size(), g_mission_param_slot.loaded ? "OK" : "MISSING");
    g_last_status = msg;
    LOG_INFO("[ModArchive] %s", g_last_status.c_str());
    return g_loaded;
}

LoadoutApplyResult ModArchiveManager::ApplyCurrentLoadout(bool write_disk_archive, bool patch_live_ram) {
    std::lock_guard<std::mutex> lock(g_mgr_mutex);
    LoadoutApplyResult res;
    const auto& cfg = ModConfig::Instance();
    cfg.SaveToDisk();

    const int target_ch = cfg.SelectedMap().chapter_id;
    res.target_chapter_id = target_ch;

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

    bool mp_ok = false;
    if (g_mission_param_slot.loaded) {
        mp_ok = PatchFixedSizeMissionParamBlob(g_mission_param_slot.current_blob, target_ch);
    }

    // Attempt live zero-restart patch of Orochi 4's in-RAM ResCsvParam missionParamData cache
    size_t mp_ram_patched = 0;
    if (mp_ok && patch_live_ram) {
        mp_ram_patched = PatchLiveMissionParamInHeap(target_ch);
        g_last_ram_mp_patched.store(mp_ram_patched, std::memory_order_relaxed);
    }

    size_t disk_ok = 0;
    bool mp_disk_ok = false;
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
            if (mp_ok) {
                LARGE_INTEGER li{};
                li.QuadPart = static_cast<LONGLONG>(g_mission_param_slot.file_offset);
                if (SetFilePointerEx(h, li, nullptr, FILE_BEGIN)) {
                    DWORD written = 0;
                    if (WriteFile(h, g_mission_param_slot.current_blob.data(),
                                  static_cast<DWORD>(g_mission_param_slot.current_blob.size()),
                                  &written, nullptr) &&
                        written == g_mission_param_slot.current_blob.size()) {
                        mp_disk_ok = true;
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
    res.mission_param_updated = mp_ok;
    res.mission_param_disk_updated = mp_disk_ok;
    res.mission_param_ram_patched = mp_ram_patched;

    char buf[280] = {};
    std::snprintf(buf, sizeof(buf),
                  "Applied Map=Ch%03d | %s [%d/%d/%d/%d] -> wap=%zu/%zu, mp_disk=%s, mp_ram=%zu",
                  target_ch, preset,
                  cfg.weapon_r_arm, cfg.weapon_l_arm, cfg.weapon_r_shd, cfg.weapon_l_shd,
                  mem_ok, g_slots.size(),
                  mp_disk_ok ? "OK" : "NO",
                  mp_ram_patched);
    res.message = buf;
    g_last_status = res.message;
    LOG_INFO("[ModArchive] %s", res.message.c_str());
    return res;
}

size_t ModArchiveManager::OverlayReadRange(uint64_t read_offset, uint8_t* dst_buffer, size_t read_len) {
    if (!dst_buffer || read_len == 0) return 0;
    std::lock_guard<std::mutex> lock(g_mgr_mutex);
    if (!g_loaded) return 0;

    uint64_t read_end = read_offset + read_len;
    size_t total_overlaid = 0;

    auto apply_slot = [&](uint64_t slot_start, const std::vector<uint8_t>& blob, bool is_mp) {
        uint64_t slot_end = slot_start + blob.size();
        if (read_end <= slot_start || read_offset >= slot_end) {
            return;
        }
        uint64_t ov_start = std::max(read_offset, slot_start);
        uint64_t ov_end = std::min(read_end, slot_end);
        size_t copy_len = static_cast<size_t>(ov_end - ov_start);
        std::memcpy(dst_buffer + (ov_start - read_offset),
                    blob.data() + (ov_start - slot_start),
                    copy_len);
        total_overlaid += copy_len;
        g_overlay_hits.fetch_add(1, std::memory_order_relaxed);
        if (is_mp) {
            size_t cnt = g_mp_read_count.fetch_add(1, std::memory_order_relaxed) + 1;
            LOG_INFO("[ModArchive] Game read missionParamData via ReadFile (#%zu, overlaid %zuB)", cnt, copy_len);
        }
    };

    for (const auto& slot : g_slots) {
        apply_slot(slot.file_offset, slot.current_blob, false);
    }
    if (g_mission_param_slot.loaded) {
        apply_slot(g_mission_param_slot.file_offset, g_mission_param_slot.current_blob, true);
    }
    return total_overlaid;
}

bool ModArchiveManager::IsLoaded() const {
    std::lock_guard<std::mutex> lock(g_mgr_mutex);
    return g_loaded;
}

bool ModArchiveManager::HasMissionParamSlot() const {
    std::lock_guard<std::mutex> lock(g_mgr_mutex);
    return g_mission_param_slot.loaded;
}

size_t ModArchiveManager::GetTrackedSlotCount() const {
    std::lock_guard<std::mutex> lock(g_mgr_mutex);
    return g_slots.size();
}

size_t ModArchiveManager::GetOverlayHitCount() const {
    return g_overlay_hits.load(std::memory_order_relaxed);
}

size_t ModArchiveManager::GetMissionParamReadCount() const {
    return g_mp_read_count.load(std::memory_order_relaxed);
}

size_t ModArchiveManager::GetLastRamMissionParamPatched() const {
    return g_last_ram_mp_patched.load(std::memory_order_relaxed);
}

const std::wstring& ModArchiveManager::GetArchivePath() const {
    return g_archive_path;
}

std::string ModArchiveManager::GetLastApplyStatus() const {
    std::lock_guard<std::mutex> lock(g_mgr_mutex);
    return g_last_status;
}

}  // namespace core
