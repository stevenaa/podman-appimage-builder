#include "podman_appimage_builder/log_buffer.hpp"
#include "podman_appimage_builder/repo_config.hpp"

#include <sstream>

namespace podman_appimage_builder {

LogBuffer::LogBuffer(std::size_t max_lines)
    : max_lines_(max_lines) {}

void LogBuffer::append(LogLevel level, const std::string& text) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!partial_line_.empty()) {
        entries_.push_back(LogEntry{current_timestamp_utc(), LogLevel::Output, partial_line_});
        partial_line_.clear();
    }
    entries_.push_back(LogEntry{current_timestamp_utc(), level, text});
    while (entries_.size() > max_lines_) {
        entries_.erase(entries_.begin());
    }
    dirty_ = true;
}

void LogBuffer::append_multiline(LogLevel level, const std::string& chunk) {
    std::lock_guard<std::mutex> lock(mutex_);
    std::string combined = partial_line_ + chunk;
    partial_line_.clear();

    std::size_t start = 0;
    while (start < combined.size()) {
        std::size_t nl = combined.find('\n', start);
        if (nl == std::string::npos) {
            partial_line_ = combined.substr(start);
            break;
        }
        std::string line = combined.substr(start, nl - start);
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        entries_.push_back(LogEntry{current_timestamp_utc(), level, std::move(line)});
        start = nl + 1;
    }

    while (entries_.size() > max_lines_) {
        entries_.erase(entries_.begin());
    }
    dirty_ = true;
}

void LogBuffer::clear() {
    std::lock_guard<std::mutex> lock(mutex_);
    entries_.clear();
    partial_line_.clear();
    dirty_ = true;
}

std::vector<LogEntry> LogBuffer::snapshot() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<LogEntry> copy = entries_;
    if (!partial_line_.empty()) {
        copy.push_back(LogEntry{current_timestamp_utc(), LogLevel::Output, partial_line_});
    }
    return copy;
}

std::string LogBuffer::full_text() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::ostringstream oss;
    for (const auto& e : entries_) {
        oss << "[" << e.timestamp << "] " << e.text << "\n";
    }
    if (!partial_line_.empty()) {
        oss << partial_line_ << "\n";
    }
    return oss.str();
}

std::size_t LogBuffer::size() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return entries_.size() + (partial_line_.empty() ? 0 : 1);
}

bool LogBuffer::consume_dirty() {
    std::lock_guard<std::mutex> lock(mutex_);
    bool was_dirty = dirty_;
    dirty_ = false;
    return was_dirty;
}

} // namespace podman_appimage_builder
