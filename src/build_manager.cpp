#include "podman_appimage_builder/build_manager.hpp"
#include "podman_appimage_builder/process_runner.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <unistd.h>

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace podman_appimage_builder {

BuildManager::BuildManager(const std::string& asset_base_dir,
                           const std::string& workspace_dir_override) {
    std::string ws = workspace_dir_override.empty() ? default_workspace_dir() : workspace_dir_override;
    fs::path ws_assets = fs::path(ws) / "assets";
    std::error_code ec;
    fs::create_directories(ws_assets, ec);
    if (!asset_base_dir.empty() && fs::exists(asset_base_dir, ec)) {
        fs::path src_assets = fs::weakly_canonical(asset_base_dir, ec);
        fs::path dst_assets = fs::weakly_canonical(ws_assets, ec);
        if (src_assets != dst_assets) {
            fs::copy(src_assets, dst_assets,
                     fs::copy_options::recursive | fs::copy_options::skip_existing, ec);
        }
    }
    asset_base_dir_ = ws_assets.string();

    std::string cfg = default_config_path(ws);
    config_ = load_config(cfg, asset_base_dir_);

    // Migrate any relative "assets/..." paths to the workspace assets directory.
    auto migrate_asset_path = [&](std::string& p) -> bool {
        if (p.rfind("assets/", 0) == 0) {
            std::string rel = p.substr(7);
            fs::path candidate = ws_assets / rel;
            if (fs::exists(candidate, ec)) {
                p = candidate.string();
                return true;
            }
        }
        return false;
    };
    bool migrated = false;
    for (auto& r : config_.repos) {
        if (migrate_asset_path(r.container_file)) migrated = true;
        if (migrate_asset_path(r.build_script)) migrated = true;
    }
    if (migrated) {
        save_config(config_);
    }

    fs::create_directories(fs::path(config_.workspace_dir) / "repos");
    fs::create_directories(fs::path(config_.workspace_dir) / "builds");
    fs::create_directories(fs::path(config_.workspace_dir) / "appimages");
    fs::create_directories(fs::path(config_.workspace_dir) / "logs");

    logs_.append(LogLevel::Info, "Podman AppImage Builder initialized.");
    logs_.append(LogLevel::Info, "Workspace: " + config_.workspace_dir);
    logs_.append(LogLevel::Info, "Assets: " + asset_base_dir_);
    logs_.append(LogLevel::Info, "Config: " + config_.config_path);
}

BuildManager::~BuildManager() {
    cancel_active_job();
    if (worker_.joinable()) {
        worker_.join();
    }
    if (container_worker_.joinable()) {
        container_worker_.join();
    }
}

std::vector<RepoEntry> BuildManager::repos_snapshot() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return config_.repos;
}

ThemeMode BuildManager::theme() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return config_.theme;
}

void BuildManager::set_theme(ThemeMode mode) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (config_.theme != mode) {
        config_.theme = mode;
        persist_locked();
    }
}

std::string BuildManager::font_path() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return config_.font_path;
}

float BuildManager::font_size() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return config_.font_size;
}

void BuildManager::set_font(const std::string& path, float size) {
    std::lock_guard<std::mutex> lock(mutex_);
    config_.font_path = path;
    config_.font_size = size;
    persist_locked();
}

WindowState BuildManager::window_state() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return config_.window;
}

void BuildManager::set_window_state(const WindowState& state) {
    std::lock_guard<std::mutex> lock(mutex_);
    config_.window = state;
    persist_locked();
}

std::string BuildManager::workspace_dir() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return config_.workspace_dir;
}

std::string BuildManager::appimages_dir() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return (fs::path(config_.workspace_dir) / "appimages").string();
}

std::string BuildManager::logs_dir() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return (fs::path(config_.workspace_dir) / "logs").string();
}

std::string BuildManager::repo_logs_dir(const std::string& repo_id) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return (fs::path(config_.workspace_dir) / "logs" / repo_id).string();
}

std::shared_ptr<LogBuffer> BuildManager::repo_log(const std::string& repo_id) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = repo_logs_.find(repo_id);
    if (it != repo_logs_.end()) {
        return it->second;
    }
    auto buf = std::make_shared<LogBuffer>();
    repo_logs_.emplace(repo_id, buf);
    return buf;
}

std::string BuildManager::start_repo_log_file(const std::string& repo_id, const std::string& action) {
    std::string dir = repo_logs_dir(repo_id);
    try {
        fs::create_directories(dir);
    } catch (...) {
        return "";
    }
    std::time_t now = std::time(nullptr);
    std::tm utc_tm{};
    gmtime_r(&now, &utc_tm);
    std::ostringstream fname;
    fname << action << "-" << std::put_time(&utc_tm, "%Y%m%d-%H%M%S") << ".log";
    fs::path full = fs::path(dir) / fname.str();
    std::ofstream out(full, std::ios::out | std::ios::app);
    if (out.is_open()) {
        out << "=== Podman AppImage Builder " << action << " log for '" << repo_id << "' started "
            << current_timestamp_utc() << " ===\n";
    }
    set_repo_last_log_file(repo_id, full.string());
    return full.string();
}

void BuildManager::set_repo_last_log_file(const std::string& repo_id, const std::string& path) {
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto& r : config_.repos) {
        if (r.id == repo_id) {
            r.last_log_file = path;
            persist_locked();
            break;
        }
    }
}

void BuildManager::append_repo_log(const std::string& repo_id, LogLevel level, const std::string& text,
                                   const std::string& log_file_path) {
    logs_.append(level, text);
    auto rlog = repo_log(repo_id);
    rlog->append(level, text);
    if (!log_file_path.empty()) {
        std::ofstream out(log_file_path, std::ios::out | std::ios::app);
        if (out.is_open()) {
            out << "[" << current_timestamp_utc() << "] " << text << "\n";
        }
    }
}

void BuildManager::append_repo_log_multiline(const std::string& repo_id, LogLevel level, const std::string& chunk,
                                             const std::string& log_file_path) {
    logs_.append_multiline(level, chunk);
    auto rlog = repo_log(repo_id);
    rlog->append_multiline(level, chunk);
    if (!log_file_path.empty()) {
        std::ofstream out(log_file_path, std::ios::out | std::ios::app);
        if (out.is_open()) {
            out << chunk;
        }
    }
}

std::string BuildManager::load_repo_log_from_disk(const std::string& repo_id) {
    std::string path;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        for (const auto& r : config_.repos) {
            if (r.id == repo_id) {
                path = r.last_log_file;
                break;
            }
        }
    }
    if (path.empty() || !fs::exists(path)) {
        return "No saved build log found for this repository.";
    }
    std::ifstream in(path);
    if (!in.is_open()) {
        return "Failed to open log file: " + path;
    }
    auto rlog = repo_log(repo_id);
    rlog->clear();
    std::ostringstream oss;
    oss << in.rdbuf();
    rlog->append_multiline(LogLevel::Output, oss.str());
    return "";
}

std::string BuildManager::repo_source_dir(const RepoEntry& repo) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return (fs::path(config_.workspace_dir) / "repos" / repo.id).string();
}

std::string BuildManager::repo_build_dir(const RepoEntry& repo) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return (fs::path(config_.workspace_dir) / "builds" / repo.id).string();
}

bool BuildManager::add_repo(const RepoEntry& repo_in, std::string& out_error) {
    if (repo_in.name.empty()) {
        out_error = "Repository name is required.";
        return false;
    }
    if (repo_in.url.empty()) {
        out_error = "Repository URL is required.";
        return false;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    RepoEntry repo = repo_in;
    if (repo.id.empty()) {
        repo.id = sanitize_id(repo.name);
    }
    for (const auto& existing : config_.repos) {
        if (existing.id == repo.id) {
            out_error = "A repository with ID '" + repo.id + "' already exists.";
            return false;
        }
    }
    if (repo.branch.empty()) repo.branch = "main";
    if (repo.container_image.empty()) {
        repo.container_image = "localhost/" + repo.id + ":latest";
    }
    if (repo.last_built.empty()) repo.last_built = "Never";
    if (repo.last_updated.empty()) repo.last_updated = "Never";

    config_.repos.push_back(repo);
    persist_locked();
    logs_.append(LogLevel::Info, "Added repo: " + repo.name + " (" + repo.url + ")");
    return true;
}

bool BuildManager::update_repo_entry(const RepoEntry& repo_in, std::string& out_error) {
    if (repo_in.name.empty()) {
        out_error = "Repository name is required.";
        return false;
    }
    if (repo_in.url.empty()) {
        out_error = "Repository URL is required.";
        return false;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    for (auto& existing : config_.repos) {
        if (existing.id == repo_in.id) {
            existing.name = repo_in.name;
            existing.url = repo_in.url;
            existing.branch = repo_in.branch.empty() ? "main" : repo_in.branch;
            existing.container_file = repo_in.container_file;
            existing.container_image = repo_in.container_image;
            existing.base_image = repo_in.base_image;
            existing.build_script = repo_in.build_script;
            existing.custom_command = repo_in.custom_command;
            existing.rebuild_image = repo_in.rebuild_image;
            persist_locked();
            logs_.append(LogLevel::Info, "Updated config for repo: " + existing.name);
            return true;
        }
    }
    out_error = "Repository not found.";
    return false;
}

bool BuildManager::remove_repo(const std::string& repo_id) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = std::find_if(config_.repos.begin(), config_.repos.end(),
                           [&](const RepoEntry& r) { return r.id == repo_id; });
    if (it == config_.repos.end()) {
        return false;
    }
    std::string removed_name = it->name;
    config_.repos.erase(it);
    persist_locked();
    logs_.append(LogLevel::Info, "Removed repo from list: " + removed_name);
    return true;
}

bool BuildManager::is_busy() const {
    return busy_.load();
}

std::string BuildManager::active_job_label() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return active_label_;
}

void BuildManager::cancel_active_job() {
    if (busy_.load()) {
        cancel_requested_.store(true);
        logs_.append(LogLevel::Warning, "Cancellation requested...");
    }
}

void BuildManager::run_worker(const std::string& label, std::function<void()> task) {
    if (worker_.joinable()) {
        worker_.join();
    }
    {
        std::lock_guard<std::mutex> lock(mutex_);
        active_label_ = label;
    }
    cancel_requested_.store(false);
    busy_.store(true);

    worker_ = std::thread([this, task = std::move(task)]() {
        task();
        {
            std::lock_guard<std::mutex> lock(mutex_);
            active_label_.clear();
        }
        busy_.store(false);
    });
}

bool BuildManager::start_update_repo(const std::string& repo_id) {
    if (busy_.load()) return false;
    run_worker("Updating repo...", [this, repo_id]() {
        do_git_sync(repo_id);
    });
    return true;
}

bool BuildManager::start_reset_repo(const std::string& repo_id) {
    if (busy_.load()) return false;
    run_worker("Resetting repo...", [this, repo_id]() {
        do_git_reset(repo_id);
    });
    return true;
}

bool BuildManager::start_update_all() {
    if (busy_.load()) return false;
    std::vector<std::string> ids;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        for (const auto& r : config_.repos) {
            ids.push_back(r.id);
        }
    }
    if (ids.empty()) {
        logs_.append(LogLevel::Warning, "No repositories configured to update.");
        return false;
    }

    run_worker("Updating all repos...", [this, ids]() {
        logs_.append(LogLevel::Info, "=== Updating all repositories (" + std::to_string(ids.size()) + ") ===");
        int ok = 0;
        for (const auto& id : ids) {
            if (cancel_requested_.load()) {
                logs_.append(LogLevel::Warning, "Update all cancelled.");
                break;
            }
            if (do_git_sync(id)) {
                ++ok;
            }
        }
        logs_.append(LogLevel::Info, "=== Update all complete: " + std::to_string(ok) + "/" + std::to_string(ids.size()) + " succeeded ===");
    });
    return true;
}

bool BuildManager::start_build_repo(const std::string& repo_id, bool force_rebuild_image) {
    if (busy_.load()) return false;
    run_worker("Building AppImage...", [this, repo_id, force_rebuild_image]() {
        if (!do_git_sync(repo_id)) {
            return;
        }
        if (cancel_requested_.load()) {
            set_repo_status(repo_id, BuildStatus::Cancelled, "Cancelled by user");
            return;
        }
        do_podman_build(repo_id, force_rebuild_image);
    });
    return true;
}

bool BuildManager::start_rebuild_image(const std::string& repo_id) {
    if (busy_.load()) return false;
    run_worker("Rebuilding Podman image...", [this, repo_id]() {
        std::optional<RepoEntry> repo_opt;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            repo_opt = find_repo_locked(repo_id);
        }
        if (!repo_opt) return;
        const RepoEntry& repo = *repo_opt;
        std::string log_file = start_repo_log_file(repo.id, "image");
        if (!do_podman_image_build(repo, log_file)) {
            return;
        }
        std::string cname = repo_container_name(repo);
        if (podman_container_exists(cname)) {
            append_repo_log(repo.id, LogLevel::Info, "[" + repo.name + "] Removing old container " + cname + " so next build uses the updated image...", log_file);
            run_process_streaming({"podman", "rm", "-f", cname}, "", cancel_requested_, [this, &repo, &log_file](const std::string& chunk) {
                append_repo_log_multiline(repo.id, LogLevel::Output, chunk, log_file);
            });
            refresh_containers_async(true);
        }
        set_repo_status(repo.id, BuildStatus::Idle);
    });
    return true;
}

std::string BuildManager::repo_container_name(const RepoEntry& repo) const {
    return repo.id;
}

std::optional<RepoEntry> BuildManager::find_repo_locked(const std::string& repo_id) const {
    auto it = std::find_if(config_.repos.begin(), config_.repos.end(),
                           [&](const RepoEntry& r) { return r.id == repo_id; });
    if (it == config_.repos.end()) return std::nullopt;
    return *it;
}

std::vector<std::string> BuildManager::build_podman_image_cmd(const RepoEntry& repo) const {
    fs::path cf(repo.container_file);
    std::string context = cf.has_parent_path() ? cf.parent_path().string() : ".";
    std::vector<std::string> cmd = {
        "podman", "build",
        "-t", repo.container_image,
        "-f", repo.container_file,
    };
    if (!repo.base_image.empty()) {
        cmd.push_back("--from");
        cmd.push_back(repo.base_image);
    }
    cmd.push_back(context);
    return cmd;
}

std::vector<std::string> BuildManager::build_podman_create_cmd(const RepoEntry& repo) const {
    std::string src_dir;
    std::string bld_dir;
    std::string out_dir;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        src_dir = (fs::path(config_.workspace_dir) / "repos" / repo.id).string();
        bld_dir = (fs::path(config_.workspace_dir) / "builds" / repo.id).string();
        out_dir = (fs::path(config_.workspace_dir) / "appimages").string();
    }

    std::vector<std::string> cmd = {
        "podman", "run", "-d", "--init",
        "--name", repo_container_name(repo),
        "-v", src_dir + ":/src:Z",
        "-v", bld_dir + ":/build:Z",
        "-v", out_dir + ":/out:Z",
    };

    if (!repo.build_script.empty()) {
        std::error_code ec;
        fs::path script_path = fs::weakly_canonical(fs::path(repo.build_script), ec);
        std::string resolved_script = ec ? fs::absolute(repo.build_script).string() : script_path.string();
        cmd.push_back("-v");
        cmd.push_back(resolved_script + ":/build-appimage.sh:ro,Z");
    }

    cmd.push_back(repo.container_image);
    cmd.push_back("sleep");
    cmd.push_back("infinity");
    return cmd;
}

std::vector<std::string> BuildManager::build_podman_run_cmd(const RepoEntry& repo) const {
    std::string cname = repo_container_name(repo);
    std::vector<std::string> cmd = {"podman", "exec", cname, "bash"};
    if (!repo.build_script.empty()) {
        cmd.push_back("/build-appimage.sh");
    } else {
        cmd.push_back("-lc");
        cmd.push_back(repo.custom_command.empty() ? "echo 'No build script or command configured'; exit 1" : repo.custom_command);
    }
    return cmd;
}

bool BuildManager::podman_image_exists(const std::string& image) const {
    std::atomic<bool> never{false};
    auto res = run_process_streaming({"podman", "image", "exists", image}, "", never, nullptr);
    return res.exit_code == 0;
}

bool BuildManager::podman_container_exists(const std::string& name) const {
    std::atomic<bool> never{false};
    auto res = run_process_streaming({"podman", "container", "exists", name}, "", never, nullptr);
    return res.exit_code == 0;
}

bool BuildManager::podman_container_running(const std::string& name) const {
    std::atomic<bool> never{false};
    std::string out;
    auto res = run_process_streaming(
        {"podman", "inspect", "-f", "{{.State.Running}}", name},
        "", never, [&](const std::string& chunk) { out += chunk; });
    return res.exit_code == 0 && out.find("true") != std::string::npos;
}

bool BuildManager::ensure_repo_container_running(const RepoEntry& repo, const std::string& log_file) {
    std::string cname = repo_container_name(repo);
    if (!podman_container_exists(cname)) {
        fs::create_directories(repo_source_dir(repo));
        fs::create_directories(repo_build_dir(repo));
        fs::create_directories(appimages_dir());
        auto create_cmd = build_podman_create_cmd(repo);
        append_repo_log(repo.id, LogLevel::Info, "[" + repo.name + "] Creating persistent container " + cname + "...", log_file);
        append_repo_log(repo.id, LogLevel::Command, "$ " + format_command(create_cmd), log_file);
        auto res = run_process_streaming(create_cmd, "", cancel_requested_, [this, &repo, &log_file](const std::string& chunk) {
            append_repo_log_multiline(repo.id, LogLevel::Output, chunk, log_file);
        });
        if (res.cancelled) {
            set_repo_status(repo.id, BuildStatus::Cancelled, "Cancelled by user");
            return false;
        }
        if (res.exit_code != 0) {
            std::string err = "Failed to create container " + cname + " (exit " + std::to_string(res.exit_code) + ")";
            set_repo_status(repo.id, BuildStatus::Failed, err);
            append_repo_log(repo.id, LogLevel::Error, "[" + repo.name + "] " + err, log_file);
            return false;
        }
        append_repo_log(repo.id, LogLevel::Success, "[" + repo.name + "] Container created: " + cname, log_file);
        return true;
    }

    if (!podman_container_running(cname)) {
        std::vector<std::string> start_cmd = {"podman", "start", cname};
        append_repo_log(repo.id, LogLevel::Info, "[" + repo.name + "] Starting container " + cname + "...", log_file);
        append_repo_log(repo.id, LogLevel::Command, "$ " + format_command(start_cmd), log_file);
        auto res = run_process_streaming(start_cmd, "", cancel_requested_, [this, &repo, &log_file](const std::string& chunk) {
            append_repo_log_multiline(repo.id, LogLevel::Output, chunk, log_file);
        });
        if (res.exit_code != 0) {
            std::string err = "Failed to start container " + cname + " (exit " + std::to_string(res.exit_code) + ")";
            set_repo_status(repo.id, BuildStatus::Failed, err);
            append_repo_log(repo.id, LogLevel::Error, "[" + repo.name + "] " + err, log_file);
            return false;
        }
        append_repo_log(repo.id, LogLevel::Success, "[" + repo.name + "] Container started: " + cname, log_file);
    }
    return true;
}

static bool command_in_path(const std::string& bin) {
    const char* path_env = std::getenv("PATH");
    if (!path_env) return false;
    std::string path_str(path_env);
    std::size_t start = 0;
    while (start <= path_str.size()) {
        std::size_t sep = path_str.find(':', start);
        std::string dir = (sep == std::string::npos) ? path_str.substr(start) : path_str.substr(start, sep - start);
        if (!dir.empty() && fs::exists(fs::path(dir) / bin)) {
            return true;
        }
        if (sep == std::string::npos) break;
        start = sep + 1;
    }
    return false;
}

bool BuildManager::start_container_for_repo(const std::string& repo_id) {
    if (busy_.load()) return false;
    run_worker("Starting container...", [this, repo_id]() {
        std::optional<RepoEntry> repo_opt;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            repo_opt = find_repo_locked(repo_id);
        }
        if (!repo_opt) return;
        const RepoEntry& repo = *repo_opt;
        std::string log_file = start_repo_log_file(repo.id, "container");
        if (!podman_container_exists(repo_container_name(repo)) && !podman_image_exists(repo.container_image)) {
            append_repo_log(repo.id, LogLevel::Error,
                            "[" + repo.name + "] Container image does not exist yet. Run Build first to create the image.",
                            log_file);
            return;
        }
        ensure_repo_container_running(repo, log_file);
        refresh_containers_async(true);
    });
    return true;
}

bool BuildManager::stop_container_for_repo(const std::string& repo_id) {
    if (busy_.load()) return false;
    run_worker("Stopping container...", [this, repo_id]() {
        std::optional<RepoEntry> repo_opt;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            repo_opt = find_repo_locked(repo_id);
        }
        if (!repo_opt) return;
        const RepoEntry& repo = *repo_opt;
        std::string cname = repo_container_name(repo);
        std::string log_file = start_repo_log_file(repo.id, "container");
        if (!podman_container_exists(cname)) {
            append_repo_log(repo.id, LogLevel::Warning, "[" + repo.name + "] Container " + cname + " does not exist.", log_file);
            return;
        }
        std::vector<std::string> cmd = {"podman", "stop", cname};
        append_repo_log(repo.id, LogLevel::Info, "[" + repo.name + "] Stopping container " + cname + "...", log_file);
        append_repo_log(repo.id, LogLevel::Command, "$ " + format_command(cmd), log_file);
        auto res = run_process_streaming(cmd, "", cancel_requested_, [this, &repo, &log_file](const std::string& chunk) {
            append_repo_log_multiline(repo.id, LogLevel::Output, chunk, log_file);
        });
        if (res.exit_code == 0) {
            append_repo_log(repo.id, LogLevel::Success, "[" + repo.name + "] Stopped container " + cname, log_file);
        } else {
            append_repo_log(repo.id, LogLevel::Error, "[" + repo.name + "] Failed to stop " + cname, log_file);
        }
        refresh_containers_async(true);
    });
    return true;
}

bool BuildManager::delete_container_for_repo(const std::string& repo_id) {
    if (busy_.load()) return false;
    run_worker("Deleting container...", [this, repo_id]() {
        std::optional<RepoEntry> repo_opt;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            repo_opt = find_repo_locked(repo_id);
        }
        if (!repo_opt) return;
        const RepoEntry& repo = *repo_opt;
        std::string cname = repo_container_name(repo);
        std::string log_file = start_repo_log_file(repo.id, "container");
        if (!podman_container_exists(cname)) {
            append_repo_log(repo.id, LogLevel::Warning, "[" + repo.name + "] Container " + cname + " does not exist.", log_file);
            return;
        }
        std::vector<std::string> cmd = {"podman", "rm", "-f", cname};
        append_repo_log(repo.id, LogLevel::Info, "[" + repo.name + "] Deleting container " + cname + "...", log_file);
        append_repo_log(repo.id, LogLevel::Command, "$ " + format_command(cmd), log_file);
        auto res = run_process_streaming(cmd, "", cancel_requested_, [this, &repo, &log_file](const std::string& chunk) {
            append_repo_log_multiline(repo.id, LogLevel::Output, chunk, log_file);
        });
        if (res.exit_code == 0) {
            append_repo_log(repo.id, LogLevel::Success, "[" + repo.name + "] Deleted container " + cname, log_file);
        } else {
            append_repo_log(repo.id, LogLevel::Error, "[" + repo.name + "] Failed to delete " + cname, log_file);
        }
        refresh_containers_async(true);
    });
    return true;
}

bool BuildManager::open_terminal_for_repo(const std::string& repo_id) {
    std::optional<RepoEntry> repo_opt;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        repo_opt = find_repo_locked(repo_id);
    }
    if (!repo_opt) return false;
    const RepoEntry& repo = *repo_opt;
    std::string cname = repo_container_name(repo);

    if (!podman_container_exists(cname)) {
        append_repo_log(repo.id, LogLevel::Warning,
                        "[" + repo.name + "] Container " + cname + " does not exist yet. Click Build or Start first.");
        return false;
    }
    if (!podman_container_running(cname)) {
        std::atomic<bool> never{false};
        run_process_streaming({"podman", "start", cname}, "", never, nullptr);
    }

    std::vector<std::string> term_cmd;
    if (command_in_path("ptyxis")) {
        term_cmd = {"ptyxis", "--", "podman", "exec", "-it", cname, "bash"};
    } else if (command_in_path("gnome-terminal")) {
        term_cmd = {"gnome-terminal", "--", "podman", "exec", "-it", cname, "bash"};
    } else if (command_in_path("konsole")) {
        term_cmd = {"konsole", "-e", "podman", "exec", "-it", cname, "bash"};
    } else if (command_in_path("xfce4-terminal")) {
        term_cmd = {"xfce4-terminal", "-x", "podman", "exec", "-it", cname, "bash"};
    } else if (command_in_path("alacritty")) {
        term_cmd = {"alacritty", "-e", "podman", "exec", "-it", cname, "bash"};
    } else if (command_in_path("kitty")) {
        term_cmd = {"kitty", "podman", "exec", "-it", cname, "bash"};
    } else if (command_in_path("xterm")) {
        term_cmd = {"xterm", "-e", "podman", "exec", "-it", cname, "bash"};
    } else {
        append_repo_log(repo.id, LogLevel::Error,
                        "[" + repo.name + "] No supported terminal emulator found (tried ptyxis, gnome-terminal, konsole, xfce4-terminal, alacritty, kitty, xterm).");
        return false;
    }

    append_repo_log(repo.id, LogLevel::Command, "$ " + format_command(term_cmd));

    pid_t pid = fork();
    if (pid == 0) {
        setsid();
        std::vector<char*> argv;
        argv.reserve(term_cmd.size() + 1);
        for (const auto& s : term_cmd) {
            argv.push_back(const_cast<char*>(s.c_str()));
        }
        argv.push_back(nullptr);
        execvp(argv[0], argv.data());
        _exit(127);
    }
    return pid > 0;
}

bool BuildManager::do_git_sync(const std::string& repo_id) {
    RepoEntry repo;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = std::find_if(config_.repos.begin(), config_.repos.end(),
                               [&](const RepoEntry& r) { return r.id == repo_id; });
        if (it == config_.repos.end()) return false;
        repo = *it;
    }

    std::string src_dir = repo_source_dir(repo);
    std::string repos_root = fs::path(src_dir).parent_path().string();
    fs::create_directories(repos_root);

    std::string log_file = start_repo_log_file(repo.id, "update");

    std::vector<std::string> cmd;
    if (!fs::exists(fs::path(src_dir) / ".git")) {
        set_repo_status(repo.id, BuildStatus::Cloning);
        append_repo_log(repo.id, LogLevel::Info, "[" + repo.name + "] Cloning repository...", log_file);
        cmd = {"git", "clone", "--depth", "1", "--branch", repo.branch, repo.url, src_dir};
    } else {
        set_repo_status(repo.id, BuildStatus::Updating);
        append_repo_log(repo.id, LogLevel::Info, "[" + repo.name + "] Pulling latest updates...", log_file);
        cmd = {"git", "-C", src_dir, "pull", "--ff-only", "origin", repo.branch};
    }

    append_repo_log(repo.id, LogLevel::Command, "$ " + format_command(cmd), log_file);
    auto res = run_process_streaming(cmd, "", cancel_requested_, [this, &repo, &log_file](const std::string& chunk) {
        append_repo_log_multiline(repo.id, LogLevel::Output, chunk, log_file);
    });

    if (res.cancelled) {
        set_repo_status(repo.id, BuildStatus::Cancelled, "Cancelled by user");
        append_repo_log(repo.id, LogLevel::Warning, "[" + repo.name + "] Git sync cancelled.", log_file);
        return false;
    }
    if (res.exit_code != 0) {
        std::string err = res.error_message.empty()
                              ? "git exited with code " + std::to_string(res.exit_code)
                              : res.error_message;
        set_repo_status(repo.id, BuildStatus::Failed, err);
        append_repo_log(repo.id, LogLevel::Error, "[" + repo.name + "] Git sync failed: " + err, log_file);
        return false;
    }

    mark_repo_updated(repo.id);
    append_repo_log(repo.id, LogLevel::Success, "[" + repo.name + "] Repository is up to date.", log_file);
    return true;
}

bool BuildManager::do_git_reset(const std::string& repo_id) {
    RepoEntry repo;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = std::find_if(config_.repos.begin(), config_.repos.end(),
                               [&](const RepoEntry& r) { return r.id == repo_id; });
        if (it == config_.repos.end()) return false;
        repo = *it;
    }

    std::string src_dir = repo_source_dir(repo);
    std::string log_file = start_repo_log_file(repo.id, "reset");

    if (!fs::exists(fs::path(src_dir) / ".git")) {
        append_repo_log(repo.id, LogLevel::Warning,
                        "[" + repo.name + "] Repository is not cloned yet. Click Update or Build to clone it.",
                        log_file);
        return false;
    }

    set_repo_status(repo.id, BuildStatus::Updating);
    append_repo_log(repo.id, LogLevel::Info, "[" + repo.name + "] Resetting repository to origin/" + repo.branch + "...", log_file);

    const std::vector<std::vector<std::string>> steps = {
        {"git", "-C", src_dir, "fetch", "origin", repo.branch},
        {"git", "-C", src_dir, "reset", "--hard", "origin/" + repo.branch},
        {"git", "-C", src_dir, "clean", "-fd"},
    };

    for (const auto& cmd : steps) {
        append_repo_log(repo.id, LogLevel::Command, "$ " + format_command(cmd), log_file);
        auto res = run_process_streaming(cmd, "", cancel_requested_, [this, &repo, &log_file](const std::string& chunk) {
            append_repo_log_multiline(repo.id, LogLevel::Output, chunk, log_file);
        });
        if (res.cancelled) {
            set_repo_status(repo.id, BuildStatus::Cancelled, "Cancelled by user");
            append_repo_log(repo.id, LogLevel::Warning, "[" + repo.name + "] Git reset cancelled.", log_file);
            return false;
        }
        if (res.exit_code != 0) {
            std::string err = res.error_message.empty()
                                  ? "git exited with code " + std::to_string(res.exit_code)
                                  : res.error_message;
            set_repo_status(repo.id, BuildStatus::Failed, err);
            append_repo_log(repo.id, LogLevel::Error, "[" + repo.name + "] Git reset failed: " + err, log_file);
            return false;
        }
    }

    mark_repo_updated(repo.id);
    append_repo_log(repo.id, LogLevel::Success, "[" + repo.name + "] Repository reset to clean origin/" + repo.branch + ".", log_file);
    return true;
}

bool BuildManager::do_podman_image_build(const RepoEntry& repo, const std::string& log_file) {
    if (repo.container_file.empty() || !fs::exists(repo.container_file)) {
        std::string err = "Containerfile not found: " + repo.container_file;
        set_repo_status(repo.id, BuildStatus::Failed, err);
        append_repo_log(repo.id, LogLevel::Error, "[" + repo.name + "] " + err, log_file);
        return false;
    }
    set_repo_status(repo.id, BuildStatus::BuildingImage);
    append_repo_log(repo.id, LogLevel::Info, "[" + repo.name + "] Building Podman image " + repo.container_image + "...", log_file);
    auto img_cmd = build_podman_image_cmd(repo);
    append_repo_log(repo.id, LogLevel::Command, "$ " + format_command(img_cmd), log_file);

    auto img_res = run_process_streaming(img_cmd, "", cancel_requested_, [this, &repo, &log_file](const std::string& chunk) {
        append_repo_log_multiline(repo.id, LogLevel::Output, chunk, log_file);
    });
    if (img_res.cancelled) {
        set_repo_status(repo.id, BuildStatus::Cancelled, "Cancelled by user");
        append_repo_log(repo.id, LogLevel::Warning, "[" + repo.name + "] Image build cancelled.", log_file);
        return false;
    }
    if (img_res.exit_code != 0) {
        std::string err = "podman build exited with code " + std::to_string(img_res.exit_code);
        set_repo_status(repo.id, BuildStatus::Failed, err);
        append_repo_log(repo.id, LogLevel::Error, "[" + repo.name + "] " + err, log_file);
        return false;
    }
    append_repo_log(repo.id, LogLevel::Success, "[" + repo.name + "] Container image ready.", log_file);
    return true;
}

bool BuildManager::do_podman_build(const std::string& repo_id, bool force_rebuild_image) {
    RepoEntry repo;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = std::find_if(config_.repos.begin(), config_.repos.end(),
                               [&](const RepoEntry& r) { return r.id == repo_id; });
        if (it == config_.repos.end()) return false;
        repo = *it;
    }

    fs::create_directories(repo_build_dir(repo));
    fs::create_directories(appimages_dir());
    std::string log_file = start_repo_log_file(repo.id, "build");

    auto build_start = std::chrono::steady_clock::now();
    {
        std::lock_guard<std::mutex> lock(mutex_);
        active_build_repo_id_ = repo.id;
        active_build_start_ = build_start;
    }
    struct ActiveBuildGuard {
        BuildManager* self;
        ~ActiveBuildGuard() {
            std::lock_guard<std::mutex> lock(self->mutex_);
            self->active_build_repo_id_.clear();
        }
    } active_guard{this};
    auto elapsed_str = [&]() {
        auto secs = std::chrono::duration_cast<std::chrono::seconds>(
                        std::chrono::steady_clock::now() - build_start).count();
        return format_duration_seconds(secs);
    };

    bool need_image = force_rebuild_image || repo.rebuild_image || !podman_image_exists(repo.container_image);
    if (need_image) {
        if (!do_podman_image_build(repo, log_file)) {
            return false;
        }
    } else {
        append_repo_log(repo.id, LogLevel::Info, "[" + repo.name + "] Reusing existing Podman image: " + repo.container_image, log_file);
    }

    if (!repo.build_script.empty() && !fs::exists(repo.build_script)) {
        std::string err = "Build script not found: " + repo.build_script;
        set_repo_status(repo.id, BuildStatus::Failed, err);
        append_repo_log(repo.id, LogLevel::Error, "[" + repo.name + "] " + err, log_file);
        return false;
    }

    set_repo_status(repo.id, BuildStatus::BuildingAppImage);
    if (need_image && podman_container_exists(repo_container_name(repo))) {
        std::string cname = repo_container_name(repo);
        append_repo_log(repo.id, LogLevel::Info, "[" + repo.name + "] Recreating container " + cname + " from updated image...", log_file);
        run_process_streaming({"podman", "rm", "-f", cname}, "", cancel_requested_, [this, &repo, &log_file](const std::string& chunk) {
            append_repo_log_multiline(repo.id, LogLevel::Output, chunk, log_file);
        });
    }

    if (!ensure_repo_container_running(repo, log_file)) {
        return false;
    }

    append_repo_log(repo.id, LogLevel::Info, "[" + repo.name + "] Building AppImage inside Podman container " + repo_container_name(repo) + "...", log_file);
    auto run_cmd = build_podman_run_cmd(repo);
    append_repo_log(repo.id, LogLevel::Command, "$ " + format_command(run_cmd), log_file);

    auto run_res = run_process_streaming(run_cmd, "", cancel_requested_, [this, &repo, &log_file](const std::string& chunk) {
        append_repo_log_multiline(repo.id, LogLevel::Output, chunk, log_file);
    });
    if (run_res.cancelled) {
        set_repo_status(repo.id, BuildStatus::Cancelled, "Cancelled by user");
        append_repo_log(repo.id, LogLevel::Warning, "[" + repo.name + "] AppImage build cancelled.", log_file);
        return false;
    }
    if (run_res.exit_code != 0) {
        std::string err = "podman run exited with code " + std::to_string(run_res.exit_code);
        set_repo_status(repo.id, BuildStatus::Failed, err);
        append_repo_log(repo.id, LogLevel::Error, "[" + repo.name + "] " + err, log_file);
        return false;
    }

    std::string artifact;
    find_latest_appimage(repo.name, artifact);
    std::string dur = elapsed_str();
    mark_repo_built(repo.id, artifact, dur);
    if (!artifact.empty()) {
        append_repo_log(repo.id, LogLevel::Success,
                        "[" + repo.name + "] AppImage built in " + dur + ": " + artifact, log_file);
    } else {
        append_repo_log(repo.id, LogLevel::Success,
                        "[" + repo.name + "] Build completed in " + dur + " (check " + appimages_dir() + ").", log_file);
    }

    std::string cname = repo_container_name(repo);
    if (podman_container_exists(cname)) {
        std::vector<std::string> stop_cmd = {"podman", "stop", cname};
        append_repo_log(repo.id, LogLevel::Info, "[" + repo.name + "] Stopping container " + cname + "...", log_file);
        append_repo_log(repo.id, LogLevel::Command, "$ " + format_command(stop_cmd), log_file);
        std::atomic<bool> no_cancel{false};
        auto stop_res = run_process_streaming(stop_cmd, "", no_cancel, [this, &repo, &log_file](const std::string& chunk) {
            append_repo_log_multiline(repo.id, LogLevel::Output, chunk, log_file);
        });
        if (stop_res.exit_code == 0) {
            append_repo_log(repo.id, LogLevel::Success, "[" + repo.name + "] Stopped container " + cname, log_file);
        } else {
            append_repo_log(repo.id, LogLevel::Warning,
                            "[" + repo.name + "] Failed to stop container " + cname +
                                " (exit code " + std::to_string(stop_res.exit_code) + ").",
                            log_file);
        }
        refresh_containers_async(true);
    }
    return true;
}

bool BuildManager::find_latest_appimage(const std::string& repo_name, std::string& out_path) const {
    out_path.clear();
    fs::path out_dir = appimages_dir();
    if (!fs::exists(out_dir)) return false;

    std::string lower_name = repo_name;
    std::transform(lower_name.begin(), lower_name.end(), lower_name.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

    fs::file_time_type newest_time{};
    bool found = false;
    for (const auto& entry : fs::directory_iterator(out_dir)) {
        if (!entry.is_regular_file()) continue;
        std::string fname = entry.path().filename().string();
        std::string lower_fname = fname;
        std::transform(lower_fname.begin(), lower_fname.end(), lower_fname.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (lower_fname.ends_with(".appimage") && lower_fname.find(lower_name) != std::string::npos) {
            auto t = entry.last_write_time();
            if (!found || t > newest_time) {
                found = true;
                newest_time = t;
                out_path = entry.path().string();
            }
        }
    }
    return found;
}

void BuildManager::set_repo_status(const std::string& repo_id, BuildStatus status, const std::string& error) {
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto& r : config_.repos) {
        if (r.id == repo_id) {
            r.status = status;
            r.last_error = error;
            if (status == BuildStatus::Failed || status == BuildStatus::Cancelled) {
                persist_locked();
            }
            break;
        }
    }
}

void BuildManager::mark_repo_updated(const std::string& repo_id) {
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto& r : config_.repos) {
        if (r.id == repo_id) {
            r.last_updated = current_timestamp_utc();
            r.last_error.clear();
            if (r.status == BuildStatus::Cloning || r.status == BuildStatus::Updating) {
                r.status = BuildStatus::Idle;
            }
            persist_locked();
            break;
        }
    }
}

void BuildManager::mark_repo_built(const std::string& repo_id, const std::string& artifact_path,
                                   const std::string& duration_str) {
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto& r : config_.repos) {
        if (r.id == repo_id) {
            r.last_built = current_timestamp_utc();
            r.last_build_duration = duration_str;
            r.last_artifact = artifact_path;
            r.last_error.clear();
            r.status = BuildStatus::Succeeded;
            persist_locked();
            break;
        }
    }
}

std::string BuildManager::active_build_elapsed(const std::string& repo_id) const {
    std::lock_guard<std::mutex> lock(mutex_);
    if (active_build_repo_id_.empty() || active_build_repo_id_ != repo_id) {
        return "";
    }
    auto secs = std::chrono::duration_cast<std::chrono::seconds>(
                    std::chrono::steady_clock::now() - active_build_start_).count();
    return format_duration_seconds(secs);
}

void BuildManager::persist_locked() const {
    save_config(config_);
}

std::vector<ContainerInfo> BuildManager::containers_snapshot() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return containers_;
}

bool BuildManager::is_refreshing_containers() const {
    return refreshing_containers_.load();
}

std::string BuildManager::containers_error() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return containers_error_;
}

static std::string json_string_or_array_first(const json& j, const char* key) {
    if (!j.contains(key)) return "";
    const auto& v = j[key];
    if (v.is_string()) return v.get<std::string>();
    if (v.is_array() && !v.empty() && v[0].is_string()) return v[0].get<std::string>();
    return "";
}

void BuildManager::refresh_containers_async(bool include_all) {
    bool expected = false;
    if (!refreshing_containers_.compare_exchange_strong(expected, true)) {
        return;
    }
    if (container_worker_.joinable()) {
        container_worker_.join();
    }

    container_worker_ = std::thread([this, include_all]() {
        std::vector<std::string> cmd = {"podman", "ps", "--format", "json"};
        if (include_all) {
            cmd.insert(cmd.begin() + 2, "-a");
        }

        std::atomic<bool> never{false};
        std::string output;
        auto res = run_process_streaming(cmd, "", never, [&](const std::string& chunk) {
            output += chunk;
        });

        std::vector<ContainerInfo> parsed;
        std::string err;

        if (res.exit_code != 0) {
            err = res.error_message.empty()
                      ? "podman ps failed (exit " + std::to_string(res.exit_code) + ")"
                      : res.error_message;
            if (!output.empty()) {
                err += ": " + output;
            }
        } else if (!output.empty()) {
            try {
                // Find start of JSON array in case podman emits a warning line before it.
                std::size_t arr_start = output.find('[');
                std::string json_str = (arr_start != std::string::npos) ? output.substr(arr_start) : output;
                json doc = json::parse(json_str);
                if (doc.is_array()) {
                    for (const auto& item : doc) {
                        ContainerInfo info;
                        std::string full_id = item.value("Id", item.value("id", ""));
                        info.id = full_id.size() > 12 ? full_id.substr(0, 12) : full_id;
                        info.name = json_string_or_array_first(item, "Names");
                        if (info.name.empty()) {
                            info.name = item.value("Name", "");
                        }
                        info.image = item.value("Image", "");
                        info.status = item.value("Status", "");
                        info.state = item.value("State", "");
                        info.created = item.value("CreatedAt", "");
                        if (info.created.empty() && item.contains("Created") && item["Created"].is_string()) {
                            info.created = item["Created"].get<std::string>();
                        }
                        if (item.contains("Ports") && item["Ports"].is_array() && !item["Ports"].empty()) {
                            info.ports = std::to_string(item["Ports"].size()) + " port(s)";
                        }
                        parsed.push_back(std::move(info));
                    }
                }
            } catch (const std::exception& e) {
                err = std::string("Failed to parse podman output: ") + e.what();
            }
        }

        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (err.empty()) {
                containers_ = std::move(parsed);
            }
            containers_error_ = err;
        }
        refreshing_containers_.store(false);
    });
}

bool BuildManager::start_start_container(const std::string& container_id, const std::string& name) {
    if (busy_.load()) return false;
    std::string disp = name.empty() ? container_id : name;
    std::string label = "Starting " + disp + "...";
    run_worker(label, [this, container_id, disp]() {
        std::vector<std::string> cmd = {"podman", "start", container_id};
        logs_.append(LogLevel::Info, "[Containers] Starting " + disp + "...");
        logs_.append(LogLevel::Command, "$ " + format_command(cmd));
        auto res = run_process_streaming(cmd, "", cancel_requested_, [this](const std::string& chunk) {
            logs_.append_multiline(LogLevel::Output, chunk);
        });
        if (res.exit_code == 0) {
            logs_.append(LogLevel::Success, "[Containers] Started " + disp);
        } else {
            logs_.append(LogLevel::Error, "[Containers] Failed to start " + container_id);
        }
        refresh_containers_async(true);
    });
    return true;
}

bool BuildManager::start_stop_container(const std::string& container_id, const std::string& name) {
    if (busy_.load()) return false;
    std::string label = "Stopping " + (name.empty() ? container_id : name) + "...";
    run_worker(label, [this, container_id, name]() {
        std::vector<std::string> cmd = {"podman", "stop", container_id};
        logs_.append(LogLevel::Info, "[Containers] Stopping " + (name.empty() ? container_id : name) + "...");
        logs_.append(LogLevel::Command, "$ " + format_command(cmd));
        auto res = run_process_streaming(cmd, "", cancel_requested_, [this](const std::string& chunk) {
            logs_.append_multiline(LogLevel::Output, chunk);
        });
        if (res.exit_code == 0) {
            logs_.append(LogLevel::Success, "[Containers] Stopped " + (name.empty() ? container_id : name));
        } else {
            logs_.append(LogLevel::Error, "[Containers] Failed to stop " + container_id);
        }
        refresh_containers_async(true);
    });
    return true;
}

bool BuildManager::start_delete_container(const std::string& container_id, const std::string& name) {
    if (busy_.load()) return false;
    std::string disp = name.empty() ? container_id : name;
    std::string label = "Deleting " + disp + "...";
    run_worker(label, [this, container_id, disp]() {
        std::vector<std::string> cmd = {"podman", "rm", "-f", container_id};
        logs_.append(LogLevel::Info, "[Containers] Deleting " + disp + "...");
        logs_.append(LogLevel::Command, "$ " + format_command(cmd));
        auto res = run_process_streaming(cmd, "", cancel_requested_, [this](const std::string& chunk) {
            logs_.append_multiline(LogLevel::Output, chunk);
        });
        if (res.exit_code == 0) {
            logs_.append(LogLevel::Success, "[Containers] Deleted " + disp);
        } else {
            logs_.append(LogLevel::Error, "[Containers] Failed to delete " + container_id);
        }
        refresh_containers_async(true);
    });
    return true;
}

bool BuildManager::open_terminal_for_container(const std::string& container_id, const std::string& name) {
    std::string disp = name.empty() ? container_id : name;
    if (!podman_container_exists(container_id)) {
        logs_.append(LogLevel::Warning, "[Containers] Container " + disp + " does not exist.");
        return false;
    }
    if (!podman_container_running(container_id)) {
        std::atomic<bool> never{false};
        run_process_streaming({"podman", "start", container_id}, "", never, nullptr);
    }

    std::vector<std::string> term_cmd;
    if (command_in_path("ptyxis")) {
        term_cmd = {"ptyxis", "--", "podman", "exec", "-it", container_id, "bash"};
    } else if (command_in_path("gnome-terminal")) {
        term_cmd = {"gnome-terminal", "--", "podman", "exec", "-it", container_id, "bash"};
    } else if (command_in_path("konsole")) {
        term_cmd = {"konsole", "-e", "podman", "exec", "-it", container_id, "bash"};
    } else if (command_in_path("xfce4-terminal")) {
        term_cmd = {"xfce4-terminal", "-x", "podman", "exec", "-it", container_id, "bash"};
    } else if (command_in_path("alacritty")) {
        term_cmd = {"alacritty", "-e", "podman", "exec", "-it", container_id, "bash"};
    } else if (command_in_path("kitty")) {
        term_cmd = {"kitty", "podman", "exec", "-it", container_id, "bash"};
    } else if (command_in_path("xterm")) {
        term_cmd = {"xterm", "-e", "podman", "exec", "-it", container_id, "bash"};
    } else {
        logs_.append(LogLevel::Error,
                     "[Containers] No supported terminal emulator found (tried ptyxis, gnome-terminal, konsole, xfce4-terminal, alacritty, kitty, xterm).");
        return false;
    }

    logs_.append(LogLevel::Command, "$ " + format_command(term_cmd));

    pid_t pid = fork();
    if (pid == 0) {
        setsid();
        std::vector<char*> argv;
        argv.reserve(term_cmd.size() + 1);
        for (const auto& s : term_cmd) {
            argv.push_back(const_cast<char*>(s.c_str()));
        }
        argv.push_back(nullptr);
        execvp(argv[0], argv.data());
        _exit(127);
    }
    return pid > 0;
}

bool BuildManager::open_appimages_dir() {
    std::string dir;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        dir = (fs::path(config_.workspace_dir) / "appimages").string();
    }
    std::error_code ec;
    fs::create_directories(dir, ec);

    std::vector<std::string> cmd = {"xdg-open", dir};
    logs_.append(LogLevel::Command, "$ " + format_command(cmd));

    pid_t pid = fork();
    if (pid == 0) {
        setsid();
        char* argv[] = {
            const_cast<char*>("xdg-open"),
            const_cast<char*>(dir.c_str()),
            nullptr
        };
        execvp(argv[0], argv);
        _exit(127);
    }
    if (pid < 0) {
        logs_.append(LogLevel::Error, "Failed to launch xdg-open for " + dir);
        return false;
    }
    return true;
}

void BuildManager::stop_all_running_containers() {
    cancel_active_job();
    if (worker_.joinable()) {
        worker_.join();
    }
    if (container_worker_.joinable()) {
        container_worker_.join();
    }

    std::atomic<bool> never{false};
    std::string output;
    auto ps_res = run_process_streaming(
        {"podman", "ps", "--format", "json"},
        "", never, [&](const std::string& chunk) { output += chunk; });
    if (ps_res.exit_code != 0 || output.empty()) {
        return;
    }

    std::vector<std::string> running_ids;
    try {
        std::size_t arr_start = output.find('[');
        std::string json_str = (arr_start != std::string::npos) ? output.substr(arr_start) : output;
        json doc = json::parse(json_str);
        if (doc.is_array()) {
            for (const auto& item : doc) {
                std::string full_id = item.value("Id", item.value("id", ""));
                if (!full_id.empty()) {
                    running_ids.push_back(full_id);
                }
            }
        }
    } catch (...) {
        return;
    }

    if (running_ids.empty()) {
        return;
    }

    std::vector<std::string> stop_cmd = {"podman", "stop", "-t", "5"};
    for (const auto& id : running_ids) {
        stop_cmd.push_back(id);
    }
    logs_.append(LogLevel::Info, "[Shutdown] Stopping " + std::to_string(running_ids.size()) + " running container(s)...");
    logs_.append(LogLevel::Command, "$ " + format_command(stop_cmd));
    run_process_streaming(stop_cmd, "", never, nullptr);
}

bool BuildManager::start_container_logs(const std::string& container_id, const std::string& name) {
    if (busy_.load()) return false;
    std::string label = "Fetching logs: " + (name.empty() ? container_id : name);
    run_worker(label, [this, container_id, name]() {
        std::vector<std::string> cmd = {"podman", "logs", "--tail", "200", container_id};
        logs_.append(LogLevel::Info, "[Containers] Last 200 log lines for " + (name.empty() ? container_id : name) + ":");
        logs_.append(LogLevel::Command, "$ " + format_command(cmd));
        auto res = run_process_streaming(cmd, "", cancel_requested_, [this](const std::string& chunk) {
            logs_.append_multiline(LogLevel::Output, chunk);
        });
        if (res.exit_code != 0) {
            logs_.append(LogLevel::Error, "[Containers] Could not read logs for " + container_id);
        }
    });
    return true;
}

} // namespace podman_appimage_builder
