#pragma once

#include <string>
#include <vector>

namespace podman_appimage_builder {

enum class BuildStatus {
    Idle,
    Cloning,
    Updating,
    BuildingImage,
    BuildingAppImage,
    Succeeded,
    Failed,
    Cancelled
};

const char* to_string(BuildStatus status);

struct RepoEntry {
    std::string id;
    std::string name;
    std::string url;
    std::string branch = "main";
    std::string container_file;
    std::string container_image;
    std::string base_image;      // Optional override passed to `podman build --from`
    std::string build_script;
    std::string custom_command;
    std::string last_built = "Never";
    std::string last_build_duration = "-";
    std::string last_updated = "Never";
    std::string last_artifact;
    std::string last_log_file;
    std::string last_error;
    BuildStatus status = BuildStatus::Idle;
    bool rebuild_image = false;
};

enum class ThemeMode {
    System,
    Dark,
    Light
};

const char* to_string(ThemeMode mode);
ThemeMode parse_theme_mode(const std::string& s);

struct WindowState {
    int width = 1280;
    int height = 780;
    int x = 0;
    int y = 0;
    bool has_position = false;
    bool maximized = false;
};

struct AppConfig {
    std::string workspace_dir;   // Root dir holding repos/, builds/, appimages/
    std::string config_path;     // JSON file storing repos & settings
    ThemeMode theme = ThemeMode::System;
    std::string font_path;       // Empty = ImGui built-in default font
    float font_size = 15.0f;
    WindowState window;
    std::vector<RepoEntry> repos;
};

std::string sanitize_id(const std::string& name);
std::string current_timestamp_utc();
std::string format_duration_seconds(long long total_seconds);
std::string default_workspace_dir();
std::string default_config_path(const std::string& workspace_dir);

AppConfig load_config(const std::string& config_path, const std::string& asset_base_dir);
bool save_config(const AppConfig& config);
RepoEntry make_freecad_default(const std::string& asset_base_dir);
RepoEntry make_template_repo(const std::string& name,
                             const std::string& url,
                             const std::string& branch,
                             const std::string& asset_base_dir);

} // namespace podman_appimage_builder
