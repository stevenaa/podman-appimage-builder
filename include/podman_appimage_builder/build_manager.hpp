#pragma once

#include "podman_appimage_builder/log_buffer.hpp"
#include "podman_appimage_builder/repo_config.hpp"

#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace podman_appimage_builder {

struct ContainerInfo {
    std::string id;
    std::string name;
    std::string image;
    std::string status;
    std::string state;
    std::string created;
    std::string ports;
};

class BuildManager {
public:
    explicit BuildManager(const std::string& asset_base_dir,
                          const std::string& workspace_dir_override = "");
    ~BuildManager();

    BuildManager(const BuildManager&) = delete;
    BuildManager& operator=(const BuildManager&) = delete;

    // Config access (thread-safe copies)
    std::vector<RepoEntry> repos_snapshot() const;
    ThemeMode theme() const;
    void set_theme(ThemeMode mode);
    std::string font_path() const;
    float font_size() const;
    void set_font(const std::string& path, float size);
    WindowState window_state() const;
    void set_window_state(const WindowState& state);
    std::string workspace_dir() const;
    const std::string& asset_base_dir() const { return asset_base_dir_; }
    std::string appimages_dir() const;
    std::string logs_dir() const;
    std::string repo_logs_dir(const std::string& repo_id) const;
    std::string repo_source_dir(const RepoEntry& repo) const;
    std::string repo_build_dir(const RepoEntry& repo) const;

    bool add_repo(const RepoEntry& repo, std::string& out_error);
    bool update_repo_entry(const RepoEntry& repo, std::string& out_error);
    bool remove_repo(const std::string& repo_id);

    // Async operations
    bool is_busy() const;
    std::string active_job_label() const;
    std::string active_build_elapsed(const std::string& repo_id) const;

    bool start_update_repo(const std::string& repo_id);
    bool start_reset_repo(const std::string& repo_id);
    bool start_update_all();
    bool start_build_repo(const std::string& repo_id, bool force_rebuild_image);
    bool start_rebuild_image(const std::string& repo_id);
    void cancel_active_job();

    // Podman container inspection
    std::vector<ContainerInfo> containers_snapshot() const;
    bool is_refreshing_containers() const;
    std::string containers_error() const;
    void refresh_containers_async(bool include_all);
    bool start_start_container(const std::string& container_id, const std::string& name);
    bool start_stop_container(const std::string& container_id, const std::string& name);
    bool start_delete_container(const std::string& container_id, const std::string& name);
    bool start_container_logs(const std::string& container_id, const std::string& name);
    bool open_terminal_for_container(const std::string& container_id, const std::string& name);
    bool open_appimages_dir();
    void stop_all_running_containers();

    // Persistent container helpers
    std::string repo_container_name(const RepoEntry& repo) const;
    bool start_container_for_repo(const std::string& repo_id);
    bool stop_container_for_repo(const std::string& repo_id);
    bool delete_container_for_repo(const std::string& repo_id);
    bool open_terminal_for_repo(const std::string& repo_id);

    // Command previews for testing / UI display
    std::vector<std::string> build_podman_image_cmd(const RepoEntry& repo) const;
    std::vector<std::string> build_podman_create_cmd(const RepoEntry& repo) const;
    std::vector<std::string> build_podman_run_cmd(const RepoEntry& repo) const;

    LogBuffer& logs() { return logs_; }
    const LogBuffer& logs() const { return logs_; }
    std::shared_ptr<LogBuffer> repo_log(const std::string& repo_id);
    std::string load_repo_log_from_disk(const std::string& repo_id);

private:
    void append_repo_log(const std::string& repo_id, LogLevel level, const std::string& text,
                         const std::string& log_file_path = "");
    void append_repo_log_multiline(const std::string& repo_id, LogLevel level, const std::string& chunk,
                                   const std::string& log_file_path = "");
    std::string start_repo_log_file(const std::string& repo_id, const std::string& action);
    void set_repo_last_log_file(const std::string& repo_id, const std::string& path);
    void run_worker(const std::string& label, std::function<void()> task);
    bool do_git_sync(const std::string& repo_id);
    bool do_git_reset(const std::string& repo_id);
    bool do_podman_image_build(const RepoEntry& repo, const std::string& log_file);
    bool do_podman_build(const std::string& repo_id, bool force_rebuild_image);
    bool find_latest_appimage(const std::string& repo_name, std::string& out_path) const;
    void set_repo_status(const std::string& repo_id, BuildStatus status, const std::string& error = "");
    void mark_repo_updated(const std::string& repo_id);
    void mark_repo_built(const std::string& repo_id, const std::string& artifact_path,
                         const std::string& duration_str);
    void persist_locked() const;
    bool podman_image_exists(const std::string& image) const;
    bool podman_container_exists(const std::string& name) const;
    bool podman_container_running(const std::string& name) const;
    bool ensure_repo_container_running(const RepoEntry& repo, const std::string& log_file);
    std::optional<RepoEntry> find_repo_locked(const std::string& repo_id) const;

    std::string asset_base_dir_;
    mutable std::mutex mutex_;
    AppConfig config_;
    LogBuffer logs_;
    std::unordered_map<std::string, std::shared_ptr<LogBuffer>> repo_logs_;

    std::atomic<bool> busy_{false};
    std::atomic<bool> cancel_requested_{false};
    std::string active_label_;
    std::string active_build_repo_id_;
    std::chrono::steady_clock::time_point active_build_start_{};
    std::thread worker_;

    std::atomic<bool> refreshing_containers_{false};
    std::vector<ContainerInfo> containers_;
    std::string containers_error_;
    std::thread container_worker_;
};

} // namespace podman_appimage_builder
