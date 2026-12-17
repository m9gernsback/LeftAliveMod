#include "core/mem_scanner.h"

#include <cstring>

namespace core {

static bool IsPageReadable(DWORD protect) {
    if (protect & (PAGE_GUARD | PAGE_NOACCESS)) {
        return false;
    }
    const DWORD mask = PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY |
                       PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
    return (protect & mask) != 0;
}

std::vector<PeSectionInfo> GetMainModuleSections() {
    std::vector<PeSectionInfo> out;
    auto base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    if (!base) {
        return out;
    }

    auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) {
        return out;
    }
    auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) {
        return out;
    }

    const IMAGE_SECTION_HEADER* sec = IMAGE_FIRST_SECTION(nt);
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
        char name_buf[9] = {};
        memcpy(name_buf, sec[i].Name, 8);
        PeSectionInfo info;
        info.name = name_buf;
        info.start = base + sec[i].VirtualAddress;
        info.size = sec[i].Misc.VirtualSize;
        out.push_back(info);
    }
    return out;
}

bool FindMainModuleSection(const char* name_prefix, PeSectionInfo& out) {
    auto secs = GetMainModuleSections();
    const size_t plen = strlen(name_prefix);
    for (const auto& s : secs) {
        if (s.name.size() >= plen && strncmp(s.name.c_str(), name_prefix, plen) == 0) {
            out = s;
            return true;
        }
    }
    return false;
}

uintptr_t FindBytesInRange(uintptr_t start, size_t size, const uint8_t* pattern, size_t pat_len) {
    if (!start || size < pat_len || pat_len == 0) {
        return 0;
    }

    const uintptr_t end = start + size;
    uintptr_t cur = start;
    while (cur < end) {
        MEMORY_BASIC_INFORMATION mbi{};
        if (VirtualQuery(reinterpret_cast<LPCVOID>(cur), &mbi, sizeof(mbi)) == 0) {
            break;
        }
        const uintptr_t region_end = std::min(end, reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize);
        if (mbi.State == MEM_COMMIT && IsPageReadable(mbi.Protect) && region_end > cur + pat_len) {
            const uint8_t* p = reinterpret_cast<const uint8_t*>(cur);
            const size_t chunk_len = region_end - cur;
            for (size_t i = 0; i + pat_len <= chunk_len; ++i) {
                if (p[i] == pattern[0] && memcmp(p + i, pattern, pat_len) == 0) {
                    return cur + i;
                }
            }
        }
        cur = region_end;
    }
    return 0;
}

std::vector<XrefHit> FindRipLeaXrefs(uintptr_t code_start, size_t code_size, uintptr_t target_addr, size_t max_hits) {
    std::vector<XrefHit> hits;
    if (!code_start || code_size < 7 || !target_addr) {
        return hits;
    }

    const uintptr_t module_base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    const uintptr_t end = code_start + code_size;
    uintptr_t cur = code_start;

    while (cur < end && hits.size() < max_hits) {
        MEMORY_BASIC_INFORMATION mbi{};
        if (VirtualQuery(reinterpret_cast<LPCVOID>(cur), &mbi, sizeof(mbi)) == 0) {
            break;
        }
        const uintptr_t region_end = std::min(end, reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize);
        if (mbi.State == MEM_COMMIT && IsPageReadable(mbi.Protect) && region_end > cur + 7) {
            const uint8_t* p = reinterpret_cast<const uint8_t*>(cur);
            const size_t chunk_len = region_end - cur;
            for (size_t i = 0; i + 7 <= chunk_len && hits.size() < max_hits; ++i) {
                if ((p[i] == 0x48 || p[i] == 0x4C) && p[i + 1] == 0x8D && (p[i + 2] & 0xC7) == 0x05) {
                    int32_t disp = 0;
                    memcpy(&disp, p + i + 3, sizeof(disp));
                    const uintptr_t insn = cur + i;
                    const uintptr_t resolved = static_cast<uintptr_t>(static_cast<intptr_t>(insn + 7) + disp);
                    if (resolved == target_addr) {
                        XrefHit hit;
                        hit.insn_addr = insn;
                        hit.rva = insn - module_base;
                        DWORD64 img_base = 0;
                        PRUNTIME_FUNCTION rf = RtlLookupFunctionEntry(insn, &img_base, nullptr);
                        if (rf && img_base) {
                            hit.func_start = static_cast<uintptr_t>(img_base) + rf->BeginAddress;
                            hit.func_rva = rf->BeginAddress;
                        }
                        hits.push_back(hit);
                    }
                }
            }
        }
        cur = region_end;
    }
    return hits;
}

uint32_t ComputeGdatHash(const char* asset_path_no_ext) {
    uint32_t h = 37;
    for (const unsigned char* p = reinterpret_cast<const unsigned char*>(asset_path_no_ext); *p; ++p) {
        unsigned char c = (*p == '\\') ? '/' : *p;
        h = h * 37u + c;
    }
    return h;
}

}  // namespace core
