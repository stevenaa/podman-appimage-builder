#include "podman_appimage_builder/repo_config.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace podman_appimage_builder {

const char* to_string(BuildStatus status) {
    switch (status) {
        case BuildStatus::Idle: return "Idle";
        case BuildStatus::Cloning: return "Cloning...";
        case BuildStatus::Updating: return "Updating...";
        case BuildStatus::BuildingImage: return "Building Image...";
        case BuildStatus::BuildingAppImage: return "Building AppImage...";
        case BuildStatus::Succeeded: return "Succeeded";
        case BuildStatus::Failed: return "Failed";
        case BuildStatus::Cancelled: return "Cancelled";
    }
    return "Unknown";
}

const char* to_string(ThemeMode mode) {
    switch (mode) {
        case ThemeMode::System: return "System";
        case ThemeMode::Dark: return "Dark";
        case ThemeMode::Light: return "Light";
    }
    return "System";
}

ThemeMode parse_theme_mode(const std::string& s) {
    if (s == "Dark") return ThemeMode::Dark;
    if (s == "Light") return ThemeMode::Light;
    return ThemeMode::System;
}

std::string sanitize_id(const std::string& name) {
    std::string out;
    out.reserve(name.size());
    bool last_dash = false;
    for (unsigned char ch : name) {
        if (std::isalnum(ch)) {
            out.push_back(static_cast<char>(std::tolower(ch)));
            last_dash = false;
        } else if (!last_dash && !out.empty()) {
            out.push_back('-');
            last_dash = true;
        }
    }
    while (!out.empty() && out.back() == '-') {
        out.pop_back();
    }
    return out.empty() ? "repo" : out;
}

std::string current_timestamp_utc() {
    std::time_t now = std::time(nullptr);
    std::tm utc_tm{};
    gmtime_r(&now, &utc_tm);
    std::ostringstream oss;
    oss << std::put_time(&utc_tm, "%Y-%m-%d %H:%M:%S UTC");
    return oss.str();
}

std::string format_duration_seconds(long long total_seconds) {
    if (total_seconds < 0) total_seconds = 0;
    long long hours = total_seconds / 3600;
    long long mins = (total_seconds % 3600) / 60;
    long long secs = total_seconds % 60;
    std::ostringstream oss;
    if (hours > 0) {
        oss << hours << "h "
            << std::setw(2) << std::setfill('0') << mins << "m "
            << std::setw(2) << std::setfill('0') << secs << "s";
    } else if (mins > 0) {
        oss << mins << "m "
            << std::setw(2) << std::setfill('0') << secs << "s";
    } else {
        oss << secs << "s";
    }
    return oss.str();
}

std::string default_workspace_dir() {
    const char* xdg = std::getenv("XDG_DATA_HOME");
    if (xdg && *xdg != '\0') {
        return (fs::path(xdg) / "podman-appimage-builder").string();
    }
    const char* home = std::getenv("HOME");
    if (home && *home != '\0') {
        return (fs::path(home) / ".local" / "share" / "podman-appimage-builder").string();
    }
    return (fs::current_path() / "data").string();
}

std::string default_config_path(const std::string& workspace_dir) {
    return (fs::path(workspace_dir) / "repos.json").string();
}

RepoEntry make_freecad_default(const std::string& asset_base_dir) {
    RepoEntry repo;
    repo.id = "freecad";
    repo.name = "FreeCAD";
    repo.url = "https://github.com/FreeCAD/FreeCAD.git";
    repo.branch = "main";
    repo.container_file = (fs::path(asset_base_dir) / "containers" / "freecad.Containerfile").string();
    repo.container_image = "localhost/freecad:latest";
    repo.build_script = (fs::path(asset_base_dir) / "containers" / "freecad-build.sh").string();
    repo.custom_command = "";
    repo.last_built = "Never";
    repo.last_updated = "Never";
    repo.status = BuildStatus::Idle;
    return repo;
}

RepoEntry make_template_repo(const std::string& name,
                             const std::string& url,
                             const std::string& branch,
                             const std::string& asset_base_dir) {
    RepoEntry repo;
    repo.id = sanitize_id(name);
    repo.name = name;
    repo.url = url;
    repo.branch = branch.empty() ? "main" : branch;
    repo.container_file = (fs::path(asset_base_dir) / "containers" / "generic.Containerfile").string();
    repo.container_image = "localhost/" + repo.id + ":latest";
    repo.build_script = "";
    repo.custom_command =
        "cmake -S /src -B /build/cmake -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr && "
        "cmake --build /build/cmake --parallel $(nproc) && "
        "rm -rf /build/AppDir && DESTDIR=/build/AppDir cmake --install /build/cmake";
    repo.last_built = "Never";
    repo.last_updated = "Never";
    repo.status = BuildStatus::Idle;
    return repo;
}

static BuildStatus parse_status(const std::string& s) {
    if (s == "Succeeded") return BuildStatus::Succeeded;
    if (s == "Failed") return BuildStatus::Failed;
    if (s == "Cancelled") return BuildStatus::Cancelled;
    return BuildStatus::Idle;
}

static json repo_to_json(const RepoEntry& r) {
    return json{
        {"id", r.id},
        {"name", r.name},
        {"url", r.url},
        {"branch", r.branch},
        {"container_file", r.container_file},
        {"container_image", r.container_image},
        {"base_image", r.base_image},
        {"build_script", r.build_script},
        {"custom_command", r.custom_command},
        {"last_built", r.last_built},
        {"last_build_duration", r.last_build_duration},
        {"last_updated", r.last_updated},
        {"last_artifact", r.last_artifact},
        {"last_log_file", r.last_log_file},
        {"last_error", r.last_error},
        {"last_status", to_string(r.status)},
        {"rebuild_image", r.rebuild_image},
    };
}

static RepoEntry repo_from_json(const json& j) {
    RepoEntry r;
    r.id = j.value("id", "");
    r.name = j.value("name", r.id);
    if (r.id.empty()) {
        r.id = sanitize_id(r.name);
    }
    r.url = j.value("url", "");
    r.branch = j.value("branch", "main");
    r.container_file = j.value("container_file", "");
    r.container_image = j.value("container_image", "localhost/" + r.id + ":latest");
    r.base_image = j.value("base_image", "");
    r.build_script = j.value("build_script", "");
    r.custom_command = j.value("custom_command", "");
    r.last_built = j.value("last_built", "Never");
    r.last_build_duration = j.value("last_build_duration", "-");
    r.last_updated = j.value("last_updated", "Never");
    r.last_artifact = j.value("last_artifact", "");
    r.last_log_file = j.value("last_log_file", "");
    r.last_error = j.value("last_error", "");
    r.status = parse_status(j.value("last_status", "Idle"));
    r.rebuild_image = j.value("rebuild_image", false);
    return r;
}

AppConfig load_config(const std::string& config_path, const std::string& asset_base_dir) {
    AppConfig config;
    config.config_path = config_path;
    config.workspace_dir = fs::path(config_path).parent_path().string();
    if (config.workspace_dir.empty()) {
        config.workspace_dir = default_workspace_dir();
    }

    std::ifstream in(config_path);
    if (in.is_open()) {
        try {
            json doc;
            in >> doc;
            if (doc.contains("workspace_dir") && doc["workspace_dir"].is_string()) {
                std::string ws = doc["workspace_dir"].get<std::string>();
                if (!ws.empty()) config.workspace_dir = ws;
            }
            if (doc.contains("theme") && doc["theme"].is_string()) {
                config.theme = parse_theme_mode(doc["theme"].get<std::string>());
            }
            if (doc.contains("font_path") && doc["font_path"].is_string()) {
                config.font_path = doc["font_path"].get<std::string>();
            }
            if (doc.contains("font_size") && doc["font_size"].is_number()) {
                float sz = doc["font_size"].get<float>();
                if (sz >= 8.0f && sz <= 48.0f) {
                    config.font_size = sz;
                }
            }
            if (doc.contains("window") && doc["window"].is_object()) {
                const auto& w = doc["window"];
                int ww = w.value("width", config.window.width);
                int wh = w.value("height", config.window.height);
                if (ww >= 400 && ww <= 16384) config.window.width = ww;
                if (wh >= 300 && wh <= 16384) config.window.height = wh;
                if (w.contains("x") && w["x"].is_number_integer() &&
                    w.contains("y") && w["y"].is_number_integer()) {
                    config.window.x = w["x"].get<int>();
                    config.window.y = w["y"].get<int>();
                    config.window.has_position = w.value("has_position", true);
                }
                config.window.maximized = w.value("maximized", false);
            }
            if (doc.contains("repos") && doc["repos"].is_array()) {
                for (const auto& item : doc["repos"]) {
                    RepoEntry r = repo_from_json(item);
                    if (!r.name.empty() && !r.url.empty()) {
                        config.repos.push_back(std::move(r));
                    }
                }
            }
            return config;
        } catch (...) {
            // Fall through to seed defaults below if config is unreadable
        }
    }

    // Seed with FreeCAD on first launch
    config.repos.push_back(make_freecad_default(asset_base_dir));
    save_config(config);
    return config;
}

bool save_config(const AppConfig& config) {
    try {
        fs::path cfg_path(config.config_path);
        if (cfg_path.has_parent_path()) {
            fs::create_directories(cfg_path.parent_path());
        }

        json doc;
        doc["workspace_dir"] = config.workspace_dir;
        doc["theme"] = to_string(config.theme);
        doc["font_path"] = config.font_path;
        doc["font_size"] = config.font_size;
        doc["window"] = {
            {"width", config.window.width},
            {"height", config.window.height},
            {"x", config.window.x},
            {"y", config.window.y},
            {"has_position", config.window.has_position},
            {"maximized", config.window.maximized},
        };
        doc["repos"] = json::array();
        for (const auto& repo : config.repos) {
            doc["repos"].push_back(repo_to_json(repo));
        }

        std::ofstream out(cfg_path);
        if (!out.is_open()) {
            return false;
        }
        out << doc.dump(2) << "\n";
        return out.good();
    } catch (...) {
        return false;
    }
}

} // namespace podman_appimage_builder
