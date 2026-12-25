#pragma once

#include <cstddef>
#include <mutex>
#include <string>
#include <vector>

namespace podman_appimage_builder {

enum class LogLevel {
    Info,
    Command,
    Output,
    Warning,
    Error,
    Success
};

struct LogEntry {
    std::string timestamp;
    LogLevel level;
    std::string text;
};

class LogBuffer {
public:
    explicit LogBuffer(std::size_t max_lines = 5000);

    void append(LogLevel level, const std::string& text);
    void append_multiline(LogLevel level, const std::string& chunk);
    void clear();

    std::vector<LogEntry> snapshot() const;
    std::string full_text() const;
    std::size_t size() const;
    bool consume_dirty();

private:
    std::size_t max_lines_;
    mutable std::mutex mutex_;
    std::vector<LogEntry> entries_;
    std::string partial_line_;
    bool dirty_ = false;
};

} // namespace podman_appimage_builder
