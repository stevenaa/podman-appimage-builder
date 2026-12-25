#pragma once

#include "podman_appimage_builder/build_manager.hpp"
#include "podman_appimage_builder/repo_config.hpp"

#include <string>
#include <utility>
#include <vector>

namespace podman_appimage_builder {

class AppUI {
public:
    explicit AppUI(BuildManager& manager);

    void apply_theme();
    void set_theme_mode(ThemeMode mode);
    bool is_dark_active() const { return active_dark_; }
    bool consume_font_reload_request();
    bool consume_exit_request();
    std::string active_font_path() const;
    float active_font_size() const;
    void render();

private:
    void apply_theme_palette(bool dark);
    void refresh_system_theme_if_needed();
    void update_system_stats_if_needed();
    void scan_system_fonts();
    void open_settings_modal();
    void render_toolbar();
    void render_repo_table();
    void render_repo_details();
    void render_containers_tab();
    void render_output_window();
    void render_repo_modal();
    void render_settings_modal();

    void open_add_modal();
    void open_edit_modal(const RepoEntry& repo);

    BuildManager& manager_;
    std::string selected_repo_id_;

    // Layout splitter state
    float top_split_ratio_ = 0.50f;
    float details_width_ = 360.0f;

    // Containers tab state
    bool show_all_containers_ = true;
    double last_container_refresh_time_ = -10.0;

    // Theme state
    ThemeMode theme_mode_ = ThemeMode::System;
    bool active_dark_ = true;
    double last_theme_check_time_ = -10.0;

    // System resource usage state
    double last_stats_time_ = -10.0;
    unsigned long long prev_cpu_total_ = 0;
    unsigned long long prev_cpu_idle_ = 0;
    float cpu_usage_pct_ = 0.0f;
    float mem_used_gb_ = 0.0f;
    float mem_total_gb_ = 0.0f;
    float mem_usage_pct_ = 0.0f;

    // Output window state
    bool auto_scroll_ = true;
    bool selectable_log_ = false;
    char log_filter_[128] = {};
    std::string active_log_repo_id_; // empty = All Output
    std::string log_load_notice_;
    std::string cached_log_text_;
    std::string cached_log_repo_id_;
    std::string cached_log_filter_;
    std::size_t cached_log_count_ = 0;

    // Add / Edit modal state
    bool show_repo_modal_ = false;
    bool modal_is_edit_ = false;
    std::string modal_editing_id_;
    char modal_name_[128] = {};
    char modal_url_[512] = {};
    char modal_branch_[128] = {};
    char modal_container_file_[512] = {};
    char modal_container_image_[256] = {};
    char modal_base_image_[256] = {};
    char modal_build_script_[512] = {};
    char modal_custom_cmd_[1024] = {};
    bool modal_rebuild_image_ = false;
    std::string modal_error_;

    // Settings / font modal state
    bool show_settings_modal_ = false;
    bool pending_font_reload_ = false;
    bool exit_requested_ = false;
    std::vector<std::pair<std::string, std::string>> system_fonts_; // {display_name, full_path}
    bool fonts_scanned_ = false;
    char settings_font_path_[512] = {};
    float settings_font_size_ = 15.0f;
    std::string settings_error_;
};

} // namespace podman_appimage_builder
