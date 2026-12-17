#pragma once
#include <deque>
#include <mutex>
#include <string>
#include <vector>

namespace core {

class Logger {
public:
    static Logger& Instance();

    void Init(const std::wstring& log_file_path);
    void Shutdown();

    void Log(const char* level, const char* fmt, ...);
    std::vector<std::string> GetRecentLines() const;
    void ClearBuffer();

private:
    Logger() = default;
    mutable std::mutex mutex_;
    FILE* file_ = nullptr;
    std::deque<std::string> ring_;
    static constexpr size_t kMaxRingLines = 600;
};

}  // namespace core

#define LOG_INFO(fmt, ...)  ::core::Logger::Instance().Log("INFO", fmt, ##__VA_ARGS__)
#define LOG_WARN(fmt, ...)  ::core::Logger::Instance().Log("WARN", fmt, ##__VA_ARGS__)
#define LOG_ERROR(fmt, ...) ::core::Logger::Instance().Log("ERR ", fmt, ##__VA_ARGS__)
