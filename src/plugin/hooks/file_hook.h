#pragma once
#include <string>
#include <vector>

namespace hooks {

struct FileTraceEntry {
    std::string path;
    bool redirected = false;
    bool succeeded = false;
};

bool InstallFileHooks();
void UninstallFileHooks();

std::vector<FileTraceEntry> GetRecentFileTraces();
size_t GetTotalFileTraceCount();
size_t GetRedirectedFileCount();
size_t GetModArchiveReadCount();

}  // namespace hooks
