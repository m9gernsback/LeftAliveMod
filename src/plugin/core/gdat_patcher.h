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

struct LoadoutApplyResult {
    bool ok = false;
    size_t memory_slots_updated = 0;
    size_t disk_slots_updated = 0;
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

class ModArchiveManager {
public:
    static ModArchiveManager& Instance();

    // Parse GDAT index of mods/GxArchivedFile004.mod.dat and cache the 11 M2
    // playerWapPlacementData%03d slots for instant in-memory + on-disk hot-swapping.
    bool Initialize(const std::wstring& mod_archive_path);

    // Re-encode all tracked playerWapPlacementData slots with current ModConfig,
    // update in-memory ReadFile overlay, persist loadout.ini, and patch disk archive.
    LoadoutApplyResult ApplyCurrentLoadout(bool write_disk_archive = true);

    // Called by Detour_ReadFile when the game reads from the redirected mod archive.
    // Copies any intersecting dynamic slot bytes into dst_buffer and returns bytes overlaid.
    size_t OverlayReadRange(uint64_t read_offset, uint8_t* dst_buffer, size_t read_len);

    bool IsLoaded() const;
    size_t GetTrackedSlotCount() const;
    size_t GetOverlayHitCount() const;
    const std::wstring& GetArchivePath() const;
    std::string GetLastApplyStatus() const;

private:
    ModArchiveManager() = default;
};

}  // namespace core
