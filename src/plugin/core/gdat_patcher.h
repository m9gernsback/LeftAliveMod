#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace core {

struct DynamicWapSlot {
    int chapter_id = 0;
    int primary_wap_id = 0;
    uint32_t h1 = 0;
    uint64_t file_offset = 0;
    uint32_t byte_size = 0;
    std::vector<uint8_t> current_blob;
};

struct DynamicMissionParamSlot {
    bool loaded = false;
    uint32_t h1 = 0;
    uint64_t file_offset = 0;
    uint32_t byte_size = 0;
    std::vector<uint8_t> current_blob;
};

struct LoadoutApplyResult {
    bool ok = false;
    int target_chapter_id = 10;
    size_t memory_slots_updated = 0;
    size_t disk_slots_updated = 0;
    bool mission_param_updated = false;
    bool mission_param_disk_updated = false;
    size_t mission_param_ram_patched = 0;
    std::string message;
};

// Pure C++ in-place fixed-size dt2 encoder for playerWapPlacementData%03d blobs
// produced by tools/build_m2_patch.py (BILZ flag=0, 48-byte LAMOD: + preset budget,
// int16 weapon slots at col[8..11]). Preserves exact byte size.
bool PatchFixedSizePlayerWapBlob(
    std::vector<uint8_t>& blob,
    int target_wap_id,
    const char* preset_id,
    int weapon_r_arm,
    int weapon_l_arm,
    int weapon_r_shd,
    int weapon_l_shd);

// Pure C++ in-place fixed-size dt2 encoder for asset/mission/csv/missionParamData
// Row 1 (col[0] == 10, Title Menu `New Game` entry). Mirrors col[2..20] from any
// of the 16 story chapters (Ch010..Ch141) while keeping col[0]=10, col[21]=0,
// and exact byte size invariant.
bool PatchFixedSizeMissionParamBlob(
    std::vector<uint8_t>& blob,
    int target_chapter_id);

class ModArchiveManager {
public:
    static ModArchiveManager& Instance();

    // Parse GDAT index of mods/GxArchivedFile004.mod.dat and cache all 16 M3
    // playerWapPlacementData%03d slots + missionParamData for instant hot-swapping.
    bool Initialize(const std::wstring& mod_archive_path);

    // Re-encode all tracked playerWapPlacementData slots and missionParamData Row 1
    // with current ModConfig, update ReadFile memory overlay, patch live in-RAM
    // missionParamData heap cache (if loaded), persist loadout.ini, and patch disk archive.
    LoadoutApplyResult ApplyCurrentLoadout(bool write_disk_archive = true, bool patch_live_ram = true);

    // Called by Detour_ReadFile when the game reads from the redirected mod archive.
    // Copies any intersecting dynamic slot bytes into dst_buffer and returns bytes overlaid.
    size_t OverlayReadRange(uint64_t read_offset, uint8_t* dst_buffer, size_t read_len);

    bool IsLoaded() const;
    bool HasMissionParamSlot() const;
    size_t GetTrackedSlotCount() const;
    size_t GetOverlayHitCount() const;
    size_t GetMissionParamReadCount() const;
    size_t GetLastRamMissionParamPatched() const;
    const std::wstring& GetArchivePath() const;
    std::string GetLastApplyStatus() const;

private:
    ModArchiveManager() = default;
};

}  // namespace core
