#pragma once

#include <atomic>
#include <functional>
#include <string>
#include <vector>

namespace podman_appimage_builder {

struct ProcessResult {
    int exit_code = -1;
    bool cancelled = false;
    std::string error_message;
};

// Runs a process with argv (no shell injection), streaming combined stdout+stderr
// line by line to on_output. Blocks until exit or cancellation.
ProcessResult run_process_streaming(
    const std::vector<std::string>& argv,
    const std::string& working_dir,
    const std::atomic<bool>& cancel_flag,
    const std::function<void(const std::string& chunk)>& on_output);

std::string format_command(const std::vector<std::string>& argv);

} // namespace podman_appimage_builder
