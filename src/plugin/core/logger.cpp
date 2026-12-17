#include "core/logger.h"

#include <windows.h>

#include <cstdarg>
#include <cstdio>

namespace core {

Logger& Logger::Instance() {
    static Logger inst;
    return inst;
}

void Logger::Init(const std::wstring& log_file_path) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (file_) {
        fclose(file_);
        file_ = nullptr;
    }
    file_ = _wfopen(log_file_path.c_str(), L"wb");
    if (file_) {
        setvbuf(file_, nullptr, _IOLBF, 4096);
    }
}

void Logger::Shutdown() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (file_) {
        fflush(file_);
        fclose(file_);
        file_ = nullptr;
    }
}

void Logger::Log(const char* level, const char* fmt, ...) {
    SYSTEMTIME st{};
    GetLocalTime(&st);

    char msg[2048];
    va_list args;
    va_start(args, fmt);
    vsnprintf(msg, sizeof(msg), fmt, args);
    va_end(args);

    char line[2304];
    snprintf(
        line,
        sizeof(line),
        "[%02u:%02u:%02u.%03u][%s] %s",
        st.wHour,
        st.wMinute,
        st.wSecond,
        st.wMilliseconds,
        level,
        msg);

    std::lock_guard<std::mutex> lock(mutex_);
    if (file_) {
        fprintf(file_, "%s\n", line);
        fflush(file_);
    }
    ring_.emplace_back(line);
    if (ring_.size() > kMaxRingLines) {
        ring_.pop_front();
    }
}

std::vector<std::string> Logger::GetRecentLines() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return std::vector<std::string>(ring_.begin(), ring_.end());
}

void Logger::ClearBuffer() {
    std::lock_guard<std::mutex> lock(mutex_);
    ring_.clear();
}

}  // namespace core
