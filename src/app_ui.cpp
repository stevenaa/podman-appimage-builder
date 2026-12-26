#include "podman_appimage_builder/app_ui.hpp"
#include "podman_appimage_builder/process_runner.hpp"

#include "imgui.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <unordered_map>

namespace fs = std::filesystem;

namespace podman_appimage_builder {

namespace {

bool contains_ci(const std::string& haystack, const std::string& needle) {
    if (needle.empty()) return true;
    std::string h = haystack;
    std::string n = needle;
    std::transform(h.begin(), h.end(), h.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    std::transform(n.begin(), n.end(), n.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return h.find(n) != std::string::npos;
}

std::string read_base_image_from_containerfile(const std::string& path) {
    if (path.empty()) return "(none)";
    static std::unordered_map<std::string, std::pair<fs::file_time_type, std::string>> cache;
    std::error_code ec;
    auto mtime = fs::last_write_time(path, ec);
    if (ec) return "(missing)";

    auto it = cache.find(path);
    if (it != cache.end() && it->second.first == mtime) {
        return it->second.second;
    }

    std::string result = "(unknown)";
    std::ifstream f(path);
    std::string line;
    while (std::getline(f, line)) {
        std::istringstream iss(line);
        std::string keyword;
        if (!(iss >> keyword)) continue;
        std::string kw_lower = keyword;
        std::transform(kw_lower.begin(), kw_lower.end(), kw_lower.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (kw_lower == "from") {
            std::string tok;
            while (iss >> tok) {
                if (tok.rfind("--", 0) == 0) continue; // skip flags like --platform=...
                result = tok;
                break;
            }
            break;
        }
    }
    cache[path] = {mtime, result};
    return result;
}

bool detect_system_dark_mode() {
    std::atomic<bool> never{false};
    std::string out;
    auto res = run_process_streaming(
        {"gsettings", "get", "org.gnome.desktop.interface", "color-scheme"},
        "", never, [&](const std::string& chunk) { out += chunk; });
    if (res.exit_code == 0) {
        if (contains_ci(out, "prefer-dark")) return true;
        if (contains_ci(out, "prefer-light") || contains_ci(out, "default")) return false;
    }

    out.clear();
    res = run_process_streaming(
        {"gsettings", "get", "org.gnome.desktop.interface", "gtk-theme"},
        "", never, [&](const std::string& chunk) { out += chunk; });
    if (res.exit_code == 0 && !out.empty()) {
        return contains_ci(out, "dark");
    }

    const char* gtk_theme = std::getenv("GTK_THEME");
    if (gtk_theme && *gtk_theme != '\0') {
        return contains_ci(gtk_theme, "dark");
    }

    return true;
}

ImVec4 status_color(BuildStatus s, bool dark) {
    switch (s) {
        case BuildStatus::Idle:
            return dark ? ImVec4(0.68f, 0.72f, 0.78f, 1.0f) : ImVec4(0.36f, 0.40f, 0.46f, 1.0f);
        case BuildStatus::Cloning:
        case BuildStatus::Updating:
            return dark ? ImVec4(0.35f, 0.70f, 1.0f, 1.0f) : ImVec4(0.08f, 0.40f, 0.76f, 1.0f);
        case BuildStatus::BuildingImage:
        case BuildStatus::BuildingAppImage:
            return dark ? ImVec4(0.95f, 0.75f, 0.25f, 1.0f) : ImVec4(0.72f, 0.46f, 0.02f, 1.0f);
        case BuildStatus::Succeeded:
            return dark ? ImVec4(0.35f, 0.85f, 0.45f, 1.0f) : ImVec4(0.10f, 0.54f, 0.20f, 1.0f);
        case BuildStatus::Failed:
            return dark ? ImVec4(0.95f, 0.35f, 0.35f, 1.0f) : ImVec4(0.76f, 0.14f, 0.14f, 1.0f);
        case BuildStatus::Cancelled:
            return dark ? ImVec4(0.90f, 0.55f, 0.25f, 1.0f) : ImVec4(0.74f, 0.34f, 0.05f, 1.0f);
    }
    return dark ? ImVec4(0.8f, 0.8f, 0.8f, 1.0f) : ImVec4(0.2f, 0.2f, 0.2f, 1.0f);
}

ImVec4 log_color(LogLevel lvl, bool dark) {
    switch (lvl) {
        case LogLevel::Info:
            return dark ? ImVec4(0.60f, 0.80f, 1.0f, 1.0f) : ImVec4(0.08f, 0.38f, 0.72f, 1.0f);
        case LogLevel::Command:
            return dark ? ImVec4(0.95f, 0.85f, 0.40f, 1.0f) : ImVec4(0.55f, 0.38f, 0.02f, 1.0f);
        case LogLevel::Output:
            return dark ? ImVec4(0.86f, 0.88f, 0.90f, 1.0f) : ImVec4(0.16f, 0.18f, 0.22f, 1.0f);
        case LogLevel::Warning:
            return dark ? ImVec4(0.95f, 0.65f, 0.25f, 1.0f) : ImVec4(0.74f, 0.36f, 0.04f, 1.0f);
        case LogLevel::Error:
            return dark ? ImVec4(0.98f, 0.38f, 0.38f, 1.0f) : ImVec4(0.76f, 0.12f, 0.12f, 1.0f);
        case LogLevel::Success:
            return dark ? ImVec4(0.38f, 0.90f, 0.50f, 1.0f) : ImVec4(0.09f, 0.52f, 0.18f, 1.0f);
    }
    return dark ? ImVec4(0.86f, 0.88f, 0.90f, 1.0f) : ImVec4(0.16f, 0.18f, 0.22f, 1.0f);
}

ImVec4 log_line_color(const LogEntry& e, bool dark) {
    if (e.level != LogLevel::Output) {
        return log_color(e.level, dark);
    }
    const std::string& t = e.text;
    if (contains_ci(t, "error:") || contains_ci(t, "fatal:") || contains_ci(t, "cmake error") ||
        contains_ci(t, "failed") || contains_ci(t, "exited with code")) {
        return dark ? ImVec4(0.98f, 0.38f, 0.38f, 1.0f) : ImVec4(0.76f, 0.12f, 0.12f, 1.0f);
    }
    if (contains_ci(t, "warning:") || contains_ci(t, "warn:") || contains_ci(t, "could not find")) {
        return dark ? ImVec4(0.95f, 0.68f, 0.25f, 1.0f) : ImVec4(0.74f, 0.38f, 0.04f, 1.0f);
    }
    if (contains_ci(t, "successfully") || contains_ci(t, "done:") || contains_ci(t, "already up to date") ||
        contains_ci(t, "set up to compile") || contains_ci(t, "-- found ")) {
        return dark ? ImVec4(0.38f, 0.90f, 0.50f, 1.0f) : ImVec4(0.09f, 0.52f, 0.18f, 1.0f);
    }
    if (t.rfind("[", 0) == 0 || t.rfind("STEP ", 0) == 0 || t.rfind("-->", 0) == 0 ||
        t.rfind("-- ", 0) == 0 || contains_ci(t, "linking ") || contains_ci(t, "building ")) {
        return dark ? ImVec4(0.55f, 0.80f, 1.0f, 1.0f) : ImVec4(0.08f, 0.38f, 0.72f, 1.0f);
    }
    if (t.rfind("$ ", 0) == 0) {
        return dark ? ImVec4(0.95f, 0.85f, 0.40f, 1.0f) : ImVec4(0.55f, 0.38f, 0.02f, 1.0f);
    }
    return log_color(LogLevel::Output, dark);
}

bool contains_case_insensitive(const std::string& haystack, const char* needle) {
    if (!needle || needle[0] == '\0') return true;
    return contains_ci(haystack, needle);
}

void copy_to_buf(char* dst, std::size_t dst_size, const std::string& src) {
    if (dst_size == 0) return;
    std::strncpy(dst, src.c_str(), dst_size - 1);
    dst[dst_size - 1] = '\0';
}

// Places the next small button on the same line only if it fits within the current cell width.
void wrap_small_button_width(float cell_right_x, float btn_w) {
    const ImGuiStyle& style = ImGui::GetStyle();
    float next_x = ImGui::GetItemRectMax().x + style.ItemSpacing.x + btn_w;
    if (next_x < cell_right_x) {
        ImGui::SameLine();
    }
}

void wrap_small_button(float cell_right_x, const char* next_label) {
    const ImGuiStyle& style = ImGui::GetStyle();
    float btn_w = ImGui::CalcTextSize(next_label).x + style.FramePadding.x * 2.0f;
    wrap_small_button_width(cell_right_x, btn_w);
}

bool small_trash_button(const char* id, float size, const char* tooltip) {
    ImVec2 pos = ImGui::GetCursorScreenPos();
    bool clicked = ImGui::InvisibleButton(id, ImVec2(size, size));
    bool hovered = ImGui::IsItemHovered();
    bool held = ImGui::IsItemActive();

    const ImGuiStyle& style = ImGui::GetStyle();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    ImU32 bg_col = ImGui::GetColorU32(held ? ImGuiCol_ButtonActive
                                           : (hovered ? ImGuiCol_ButtonHovered : ImGuiCol_Button));
    dl->AddRectFilled(pos, ImVec2(pos.x + size, pos.y + size), bg_col, style.FrameRounding);
    if (style.FrameBorderSize > 0.0f) {
        dl->AddRect(pos, ImVec2(pos.x + size, pos.y + size),
                    ImGui::GetColorU32(ImGuiCol_Border), style.FrameRounding, 0, style.FrameBorderSize);
    }

    ImU32 fg_col = hovered
        ? IM_COL32(235, 85, 85, 255)
        : ImGui::GetColorU32(ImGuiCol_Text);

    // Draw crisp vector trashcan icon centered in button
    float cx = pos.x + size * 0.5f;
    float top = pos.y + size * 0.22f;
    float bot = pos.y + size * 0.80f;
    float thick = std::max(1.0f, size * 0.075f);

    // Handle on lid
    float handle_w = size * 0.16f;
    float handle_h = size * 0.07f;
    dl->AddLine(ImVec2(cx - handle_w * 0.5f, top), ImVec2(cx + handle_w * 0.5f, top), fg_col, thick);
    dl->AddLine(ImVec2(cx - handle_w * 0.5f, top), ImVec2(cx - handle_w * 0.5f, top + handle_h), fg_col, thick);
    dl->AddLine(ImVec2(cx + handle_w * 0.5f, top), ImVec2(cx + handle_w * 0.5f, top + handle_h), fg_col, thick);

    // Lid
    float lid_y = top + handle_h;
    float lid_w = size * 0.52f;
    dl->AddLine(ImVec2(cx - lid_w * 0.5f, lid_y), ImVec2(cx + lid_w * 0.5f, lid_y), fg_col, thick);

    // Body (slightly tapered)
    float body_top = lid_y + size * 0.08f;
    float body_top_half = size * 0.20f;
    float body_bot_half = size * 0.16f;
    dl->AddLine(ImVec2(cx - body_top_half, body_top), ImVec2(cx - body_bot_half, bot), fg_col, thick);
    dl->AddLine(ImVec2(cx + body_top_half, body_top), ImVec2(cx + body_bot_half, bot), fg_col, thick);
    dl->AddLine(ImVec2(cx - body_bot_half, bot), ImVec2(cx + body_bot_half, bot), fg_col, thick);

    // Inner ribs
    float rib_top = body_top + size * 0.06f;
    float rib_bot = bot - size * 0.07f;
    float rib_off = size * 0.065f;
    dl->AddLine(ImVec2(cx - rib_off, rib_top), ImVec2(cx - rib_off * 0.85f, rib_bot), fg_col, std::max(1.0f, thick * 0.8f));
    dl->AddLine(ImVec2(cx + rib_off, rib_top), ImVec2(cx + rib_off * 0.85f, rib_bot), fg_col, std::max(1.0f, thick * 0.8f));

    if (hovered && tooltip && tooltip[0] != '\0') {
        ImGui::SetTooltip("%s", tooltip);
    }
    return clicked;
}

std::string soft_wrap_text(const std::string& input, std::size_t max_cols) {
    if (max_cols < 20) max_cols = 20;
    std::string out;
    out.reserve(input.size() + 32);
    std::size_t line_len = 0;
    std::size_t i = 0;
    while (i < input.size()) {
        if (input[i] == '\n') {
            out.push_back('\n');
            line_len = 0;
            ++i;
            continue;
        }
        // Find next whitespace boundary
        std::size_t j = i;
        while (j < input.size() && input[j] != ' ' && input[j] != '\t' && input[j] != '\n') {
            ++j;
        }
        std::size_t word_len = j - i;
        if (line_len > 0 && line_len + 1 + word_len > max_cols) {
            out.push_back('\n');
            line_len = 0;
        }
        if (line_len > 0) {
            out.push_back(' ');
            ++line_len;
        }
        out.append(input, i, word_len);
        line_len += word_len;
        i = j;
        while (i < input.size() && (input[i] == ' ' || input[i] == '\t')) {
            ++i;
        }
    }
    return out;
}

std::string unwrap_command_text(const std::string& input) {
    std::string out;
    out.reserve(input.size());
    bool prev_space = false;
    for (char ch : input) {
        if (ch == '\r') continue;
        if (ch == '\n' || ch == ' ' || ch == '\t') {
            if (!out.empty() && !prev_space) {
                out.push_back(' ');
                prev_space = true;
            }
        } else {
            out.push_back(ch);
            prev_space = false;
        }
    }
    if (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

} // namespace

AppUI::AppUI(BuildManager& manager)
    : manager_(manager),
      theme_mode_(manager.theme()) {
    auto repos = manager_.repos_snapshot();
    if (!repos.empty()) {
        selected_repo_id_ = repos.front().id;
    }
}

void AppUI::apply_theme() {
    bool dark = (theme_mode_ == ThemeMode::Dark) ||
                (theme_mode_ == ThemeMode::System && detect_system_dark_mode());
    apply_theme_palette(dark);
    last_theme_check_time_ = ImGui::GetTime();
}

void AppUI::set_theme_mode(ThemeMode mode) {
    theme_mode_ = mode;
    manager_.set_theme(mode);
    apply_theme();
}

void AppUI::refresh_system_theme_if_needed() {
    if (theme_mode_ != ThemeMode::System) return;
    double now = ImGui::GetTime();
    if (now - last_theme_check_time_ < 3.0) return;
    last_theme_check_time_ = now;
    bool sys_dark = detect_system_dark_mode();
    if (sys_dark != active_dark_) {
        apply_theme_palette(sys_dark);
    }
}

void AppUI::update_system_stats_if_needed() {
    double now = ImGui::GetTime();
    if (now - last_stats_time_ < 1.0) return;
    last_stats_time_ = now;

    // Read CPU usage from /proc/stat
    {
        std::ifstream f("/proc/stat");
        std::string line;
        if (std::getline(f, line)) {
            std::istringstream iss(line);
            std::string label;
            unsigned long long user = 0, nice = 0, sys = 0, idle = 0;
            unsigned long long iowait = 0, irq = 0, softirq = 0, steal = 0;
            if ((iss >> label >> user >> nice >> sys >> idle >> iowait >> irq >> softirq >> steal) &&
                label == "cpu") {
                unsigned long long idle_all = idle + iowait;
                unsigned long long total = user + nice + sys + idle_all + irq + softirq + steal;
                if (prev_cpu_total_ > 0 && total > prev_cpu_total_) {
                    unsigned long long dt = total - prev_cpu_total_;
                    unsigned long long di = (idle_all >= prev_cpu_idle_) ? (idle_all - prev_cpu_idle_) : 0;
                    float pct = 100.0f * static_cast<float>(dt - di) / static_cast<float>(dt);
                    cpu_usage_pct_ = std::clamp(pct, 0.0f, 100.0f);
                }
                prev_cpu_total_ = total;
                prev_cpu_idle_ = idle_all;
            }
        }
    }

    // Read memory usage from /proc/meminfo
    {
        std::ifstream f("/proc/meminfo");
        std::string key;
        unsigned long long val_kb = 0;
        std::string unit;
        unsigned long long mem_total_kb = 0;
        unsigned long long mem_avail_kb = 0;
        bool has_total = false;
        bool has_avail = false;
        while (f >> key >> val_kb >> unit) {
            if (key == "MemTotal:") {
                mem_total_kb = val_kb;
                has_total = true;
            } else if (key == "MemAvailable:") {
                mem_avail_kb = val_kb;
                has_avail = true;
            }
            if (has_total && has_avail) break;
        }
        if (has_total && mem_total_kb > 0) {
            unsigned long long used_kb = (mem_total_kb >= mem_avail_kb) ? (mem_total_kb - mem_avail_kb) : 0;
            mem_total_gb_ = static_cast<float>(mem_total_kb) / (1024.0f * 1024.0f);
            mem_used_gb_ = static_cast<float>(used_kb) / (1024.0f * 1024.0f);
            mem_usage_pct_ = std::clamp(100.0f * static_cast<float>(used_kb) / static_cast<float>(mem_total_kb),
                                        0.0f, 100.0f);
        }
    }
}

void AppUI::apply_theme_palette(bool dark) {
    active_dark_ = dark;
    if (dark) {
        ImGui::StyleColorsDark();
    } else {
        ImGui::StyleColorsLight();
    }

    ImGuiStyle& style = ImGui::GetStyle();
    style.WindowRounding = 0.0f;
    style.ChildRounding = 6.0f;
    style.FrameRounding = 5.0f;
    style.PopupRounding = 6.0f;
    style.GrabRounding = 4.0f;
    style.ScrollbarRounding = 6.0f;
    style.WindowPadding = ImVec2(12.0f, 10.0f);
    style.FramePadding = ImVec2(10.0f, 6.0f);
    style.ItemSpacing = ImVec2(8.0f, 6.0f);
    style.CellPadding = ImVec2(8.0f, 6.0f);

    ImVec4* c = style.Colors;
    if (dark) {
        c[ImGuiCol_WindowBg] = ImVec4(0.10f, 0.11f, 0.13f, 1.00f);
        c[ImGuiCol_ChildBg] = ImVec4(0.13f, 0.14f, 0.17f, 1.00f);
        c[ImGuiCol_PopupBg] = ImVec4(0.14f, 0.15f, 0.18f, 0.98f);
        c[ImGuiCol_Border] = ImVec4(0.24f, 0.27f, 0.32f, 1.00f);
        c[ImGuiCol_FrameBg] = ImVec4(0.17f, 0.19f, 0.23f, 1.00f);
        c[ImGuiCol_FrameBgHovered] = ImVec4(0.22f, 0.25f, 0.30f, 1.00f);
        c[ImGuiCol_FrameBgActive] = ImVec4(0.26f, 0.30f, 0.36f, 1.00f);
        c[ImGuiCol_Button] = ImVec4(0.21f, 0.26f, 0.33f, 1.00f);
        c[ImGuiCol_ButtonHovered] = ImVec4(0.28f, 0.35f, 0.45f, 1.00f);
        c[ImGuiCol_ButtonActive] = ImVec4(0.18f, 0.44f, 0.72f, 1.00f);
        c[ImGuiCol_Header] = ImVec4(0.18f, 0.36f, 0.56f, 0.85f);
        c[ImGuiCol_HeaderHovered] = ImVec4(0.22f, 0.44f, 0.68f, 0.90f);
        c[ImGuiCol_HeaderActive] = ImVec4(0.20f, 0.48f, 0.76f, 1.00f);
        c[ImGuiCol_TableHeaderBg] = ImVec4(0.16f, 0.18f, 0.22f, 1.00f);
        c[ImGuiCol_TableRowBg] = ImVec4(0.13f, 0.14f, 0.17f, 1.00f);
        c[ImGuiCol_TableRowBgAlt] = ImVec4(0.15f, 0.16f, 0.20f, 1.00f);
    } else {
        c[ImGuiCol_Text] = ImVec4(0.12f, 0.14f, 0.18f, 1.00f);
        c[ImGuiCol_TextDisabled] = ImVec4(0.42f, 0.46f, 0.52f, 1.00f);
        c[ImGuiCol_WindowBg] = ImVec4(0.93f, 0.94f, 0.96f, 1.00f);
        c[ImGuiCol_ChildBg] = ImVec4(0.99f, 0.99f, 1.00f, 1.00f);
        c[ImGuiCol_PopupBg] = ImVec4(0.98f, 0.98f, 0.99f, 0.99f);
        c[ImGuiCol_Border] = ImVec4(0.78f, 0.81f, 0.86f, 1.00f);
        c[ImGuiCol_FrameBg] = ImVec4(0.92f, 0.94f, 0.96f, 1.00f);
        c[ImGuiCol_FrameBgHovered] = ImVec4(0.86f, 0.89f, 0.93f, 1.00f);
        c[ImGuiCol_FrameBgActive] = ImVec4(0.80f, 0.85f, 0.92f, 1.00f);
        c[ImGuiCol_Button] = ImVec4(0.86f, 0.89f, 0.94f, 1.00f);
        c[ImGuiCol_ButtonHovered] = ImVec4(0.77f, 0.83f, 0.91f, 1.00f);
        c[ImGuiCol_ButtonActive] = ImVec4(0.66f, 0.76f, 0.89f, 1.00f);
        c[ImGuiCol_Header] = ImVec4(0.76f, 0.85f, 0.96f, 0.95f);
        c[ImGuiCol_HeaderHovered] = ImVec4(0.68f, 0.80f, 0.94f, 0.95f);
        c[ImGuiCol_HeaderActive] = ImVec4(0.58f, 0.74f, 0.92f, 1.00f);
        c[ImGuiCol_TableHeaderBg] = ImVec4(0.90f, 0.92f, 0.95f, 1.00f);
        c[ImGuiCol_TableRowBg] = ImVec4(0.99f, 0.99f, 1.00f, 1.00f);
        c[ImGuiCol_TableRowBgAlt] = ImVec4(0.95f, 0.96f, 0.98f, 1.00f);
    }
}

bool AppUI::consume_font_reload_request() {
    bool req = pending_font_reload_;
    pending_font_reload_ = false;
    return req;
}

bool AppUI::consume_exit_request() {
    bool req = exit_requested_;
    exit_requested_ = false;
    return req;
}

std::string AppUI::active_font_path() const {
    return manager_.font_path();
}

float AppUI::active_font_size() const {
    return manager_.font_size();
}

void AppUI::scan_system_fonts() {
    if (fonts_scanned_) return;
    fonts_scanned_ = true;
    system_fonts_.clear();
    system_fonts_.emplace_back("Default (Built-in)", "");

    std::vector<fs::path> roots = {
        "/usr/share/fonts",
        "/usr/local/share/fonts",
    };
    const char* home = std::getenv("HOME");
    if (home && *home != '\0') {
        roots.emplace_back(fs::path(home) / ".local" / "share" / "fonts");
        roots.emplace_back(fs::path(home) / ".fonts");
    }

    std::vector<std::pair<std::string, std::string>> found;
    std::error_code ec;
    for (const auto& root : roots) {
        if (!fs::exists(root, ec) || !fs::is_directory(root, ec)) continue;
        for (const auto& entry : fs::recursive_directory_iterator(
                 root, fs::directory_options::skip_permission_denied, ec)) {
            if (ec) break;
            if (!entry.is_regular_file(ec)) continue;
            std::string ext = entry.path().extension().string();
            std::transform(ext.begin(), ext.end(), ext.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (ext == ".ttf" || ext == ".otf") {
                std::string label = entry.path().stem().string();
                found.emplace_back(label, entry.path().string());
            }
        }
    }

    std::sort(found.begin(), found.end(),
              [](const auto& a, const auto& b) {
                  std::string la = a.first, lb = b.first;
                  std::transform(la.begin(), la.end(), la.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                  std::transform(lb.begin(), lb.end(), lb.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                  return la < lb;
              });
    // Deduplicate by display label to keep dropdown tidy
    found.erase(std::unique(found.begin(), found.end(),
                            [](const auto& a, const auto& b) { return a.first == b.first; }),
                found.end());

    for (auto& item : found) {
        system_fonts_.push_back(std::move(item));
    }
}

void AppUI::open_settings_modal() {
    scan_system_fonts();
    copy_to_buf(settings_font_path_, sizeof(settings_font_path_), manager_.font_path());
    settings_font_size_ = manager_.font_size();
    settings_error_.clear();
    show_settings_modal_ = true;
}

void AppUI::render() {
    refresh_system_theme_if_needed();
    update_system_stats_if_needed();
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->WorkPos);
    ImGui::SetNextWindowSize(vp->WorkSize);

    ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoTitleBar |
        ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoCollapse |
        ImGuiWindowFlags_NoBringToFrontOnFocus |
        ImGuiWindowFlags_NoNavFocus;

    ImGui::Begin("PodmanAppImageBuilderRoot", nullptr, flags);

    render_toolbar();
    ImGui::Separator();

    constexpr float kSplitterSize = 7.0f;
    constexpr float kMinTopHeight = 160.0f;
    constexpr float kMinOutputHeight = 120.0f;
    constexpr float kMinTableWidth = 320.0f;
    constexpr float kMinDetailsWidth = 220.0f;

    float avail_h = ImGui::GetContentRegionAvail().y;
    float max_top_h = std::max(kMinTopHeight, avail_h - kMinOutputHeight - kSplitterSize);
    float top_h = std::clamp(avail_h * top_split_ratio_, kMinTopHeight, max_top_h);

    // Top tabbed section: Repositories | Running Containers
    ImGui::BeginChild("TopSplit", ImVec2(0.0f, top_h), ImGuiChildFlags_None);
    if (ImGui::BeginTabBar("MainTabs")) {
        char repos_tab_label[64];
        std::snprintf(repos_tab_label, sizeof(repos_tab_label),
                      "Repositories (%zu)###RepositoriesTab", manager_.repos_snapshot().size());
        if (ImGui::BeginTabItem(repos_tab_label)) {
            float avail_w = ImGui::GetContentRegionAvail().x;
            float max_details_w = std::max(kMinDetailsWidth, avail_w - kMinTableWidth - kSplitterSize);
            details_width_ = std::clamp(details_width_, kMinDetailsWidth, max_details_w);
            float table_w = std::max(kMinTableWidth, avail_w - details_width_ - kSplitterSize);

            ImGui::BeginChild("RepoTablePane", ImVec2(table_w, 0.0f), ImGuiChildFlags_Borders);
            render_repo_table();
            ImGui::EndChild();

            ImGui::SameLine(0.0f, 0.0f);

            // Draggable vertical splitter between table and details
            ImVec2 v_pos = ImGui::GetCursorScreenPos();
            float v_h = ImGui::GetContentRegionAvail().y;
            ImGui::InvisibleButton("VSplitter", ImVec2(kSplitterSize, v_h));
            bool v_hovered = ImGui::IsItemHovered();
            bool v_active = ImGui::IsItemActive();
            if (v_hovered || v_active) {
                ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
            }
            if (v_active) {
                float delta_x = ImGui::GetIO().MouseDelta.x;
                details_width_ = std::clamp(details_width_ - delta_x, kMinDetailsWidth, max_details_w);
            }
            {
                ImDrawList* dl = ImGui::GetWindowDrawList();
                ImU32 line_col = v_active
                    ? ImGui::GetColorU32(ImGuiCol_ButtonActive)
                    : (v_hovered ? ImGui::GetColorU32(ImGuiCol_ButtonHovered)
                                 : ImGui::GetColorU32(ImGuiCol_Border));
                float mid_x = v_pos.x + kSplitterSize * 0.5f;
                dl->AddLine(ImVec2(mid_x, v_pos.y + 4.0f), ImVec2(mid_x, v_pos.y + v_h - 4.0f), line_col,
                            (v_hovered || v_active) ? 3.0f : 1.5f);
            }

            ImGui::SameLine(0.0f, 0.0f);

            ImGui::BeginChild("RepoDetailsPane", ImVec2(0.0f, 0.0f), ImGuiChildFlags_Borders);
            render_repo_details();
            ImGui::EndChild();

            ImGui::EndTabItem();
        }

        double now = ImGui::GetTime();
        if (now - last_container_refresh_time_ >= 3.0) {
            last_container_refresh_time_ = now;
            manager_.refresh_containers_async(show_all_containers_);
        }
        int running_count = 0;
        for (const auto& c : manager_.containers_snapshot()) {
            if (contains_ci(c.state, "running")) {
                ++running_count;
            }
        }
        char containers_tab_label[64];
        std::snprintf(containers_tab_label, sizeof(containers_tab_label),
                      "Running Containers (%d)###RunningContainersTab", running_count);
        if (ImGui::BeginTabItem(containers_tab_label)) {
            render_containers_tab();
            ImGui::EndTabItem();
        }

        ImGui::EndTabBar();
    }
    ImGui::EndChild();

    // Draggable horizontal splitter between top tabs and output window
    ImVec2 h_pos = ImGui::GetCursorScreenPos();
    float h_w = ImGui::GetContentRegionAvail().x;
    ImGui::InvisibleButton("HSplitter", ImVec2(h_w, kSplitterSize));
    bool h_hovered = ImGui::IsItemHovered();
    bool h_active = ImGui::IsItemActive();
    if (h_hovered || h_active) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
    }
    if (h_active && avail_h > 1.0f) {
        float new_top_h = std::clamp(top_h + ImGui::GetIO().MouseDelta.y, kMinTopHeight, max_top_h);
        top_split_ratio_ = new_top_h / avail_h;
    }
    {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImU32 line_col = h_active
            ? ImGui::GetColorU32(ImGuiCol_ButtonActive)
            : (h_hovered ? ImGui::GetColorU32(ImGuiCol_ButtonHovered)
                         : ImGui::GetColorU32(ImGuiCol_Border));
        float mid_y = h_pos.y + kSplitterSize * 0.5f;
        dl->AddLine(ImVec2(h_pos.x + 4.0f, mid_y), ImVec2(h_pos.x + h_w - 4.0f, mid_y), line_col,
                    (h_hovered || h_active) ? 3.0f : 1.5f);
    }

    // Bottom section: live output window
    ImGui::BeginChild("OutputPane", ImVec2(0.0f, 0.0f), ImGuiChildFlags_Borders);
    render_output_window();
    ImGui::EndChild();

    render_repo_modal();
    render_settings_modal();

    ImGui::End();
}

void AppUI::render_toolbar() {
    bool busy = manager_.is_busy();

    ImVec4 brand_col = active_dark_ ? ImVec4(0.45f, 0.78f, 1.0f, 1.0f) : ImVec4(0.08f, 0.36f, 0.72f, 1.0f);
    ImGui::TextColored(brand_col, "Podman AppImage Builder");
    ImGui::SameLine(0.0f, 20.0f);

    if (ImGui::Button("+ Add Repo")) {
        open_add_modal();
    }
    ImGui::SameLine();

    ImGui::BeginDisabled(busy);
    if (ImGui::Button("Update All Repos")) {
        active_log_repo_id_.clear();
        log_load_notice_.clear();
        manager_.start_update_all();
    }
    ImGui::EndDisabled();

    ImGui::SameLine();
    ImGui::BeginDisabled(!busy);
    if (ImGui::Button("Cancel")) {
        manager_.cancel_active_job();
    }
    ImGui::EndDisabled();

    ImGui::SameLine();
    if (ImGui::Button("Open AppImages")) {
        manager_.open_appimages_dir();
    }

    char cpu_buf[32];
    char mem_buf[48];
    std::snprintf(cpu_buf, sizeof(cpu_buf), "CPU %.0f%%", cpu_usage_pct_);
    std::snprintf(mem_buf, sizeof(mem_buf), "RAM %.1f/%.1f GB (%.0f%%)",
                  mem_used_gb_, mem_total_gb_, mem_usage_pct_);

    auto usage_color = [&](float pct) {
        if (pct >= 90.0f) {
            return active_dark_ ? ImVec4(0.98f, 0.38f, 0.38f, 1.0f) : ImVec4(0.76f, 0.12f, 0.12f, 1.0f);
        }
        if (pct >= 70.0f) {
            return active_dark_ ? ImVec4(0.95f, 0.78f, 0.28f, 1.0f) : ImVec4(0.72f, 0.46f, 0.02f, 1.0f);
        }
        return active_dark_ ? ImVec4(0.74f, 0.80f, 0.88f, 1.0f) : ImVec4(0.28f, 0.33f, 0.40f, 1.0f);
    };

    const float combo_w = 104.0f;
    const float settings_w = 78.0f;
    const float exit_w = 56.0f;
    float stats_w = ImGui::CalcTextSize(cpu_buf).x + ImGui::CalcTextSize(mem_buf).x + 10.0f;
    float right_x = ImGui::GetWindowWidth() - stats_w - combo_w - settings_w - exit_w - 72.0f;
    if (right_x > ImGui::GetCursorPosX() + 10.0f) {
        ImGui::SameLine(right_x);
    } else {
        ImGui::SameLine();
    }
    ImGui::TextColored(usage_color(cpu_usage_pct_), "%s", cpu_buf);
    ImGui::SameLine(0.0f, 10.0f);
    ImGui::TextColored(usage_color(mem_usage_pct_), "%s", mem_buf);

    ImGui::SameLine(0.0f, 12.0f);
    ImGui::SetNextItemWidth(combo_w);
    const char* theme_items[] = {"System", "Dark", "Light"};
    int current_theme = static_cast<int>(theme_mode_);
    if (ImGui::Combo("##ThemeMode", &current_theme, theme_items, 3)) {
        set_theme_mode(static_cast<ThemeMode>(current_theme));
    }

    ImGui::SameLine(0.0f, 8.0f);
    if (ImGui::Button("Settings")) {
        open_settings_modal();
    }

    ImGui::SameLine(0.0f, 8.0f);
    if (ImGui::Button("Exit")) {
        exit_requested_ = true;
    }
}

void AppUI::render_repo_table() {
    auto repos = manager_.repos_snapshot();
    bool busy = manager_.is_busy();

    ImGui::Text("Repositories (%zu)", repos.size());
    ImGui::Separator();

    if (repos.empty()) {
        ImGui::TextDisabled("No repositories configured. Click '+ Add Repo' to get started.");
        return;
    }

    ImGuiTableFlags table_flags =
        ImGuiTableFlags_RowBg |
        ImGuiTableFlags_BordersInnerV |
        ImGuiTableFlags_NoSavedSettings |
        ImGuiTableFlags_ScrollY |
        ImGuiTableFlags_ScrollX |
        ImGuiTableFlags_SizingFixedFit;

    if (ImGui::BeginTable("ReposTable", 7, table_flags)) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_NoHide);
        ImGui::TableSetupColumn("Branch");
        ImGui::TableSetupColumn("Status");
        ImGui::TableSetupColumn("Last Built");
        ImGui::TableSetupColumn("Build Time");
        ImGui::TableSetupColumn("Last Updated");
        ImGui::TableSetupColumn("Actions", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableHeadersRow();

        for (const auto& repo : repos) {
            ImGui::TableNextRow();
            ImGui::PushID(repo.id.c_str());

            ImGui::TableSetColumnIndex(0);
            bool selected = (selected_repo_id_ == repo.id);
            if (ImGui::Selectable(repo.name.c_str(), selected,
                                  ImGuiSelectableFlags_AllowOverlap)) {
                selected_repo_id_ = repo.id;
            }

            ImGui::TableSetColumnIndex(1);
            ImGui::TextDisabled("%s", repo.branch.c_str());

            ImGui::TableSetColumnIndex(2);
            ImGui::TextColored(status_color(repo.status, active_dark_), "%s", to_string(repo.status));

            ImGui::TableSetColumnIndex(3);
            ImGui::TextUnformatted(repo.last_built.c_str());

            ImGui::TableSetColumnIndex(4);
            std::string elapsed = manager_.active_build_elapsed(repo.id);
            if (!elapsed.empty()) {
                ImVec4 live_col = active_dark_ ? ImVec4(0.95f, 0.78f, 0.28f, 1.0f) : ImVec4(0.72f, 0.46f, 0.02f, 1.0f);
                ImGui::TextColored(live_col, "%s", elapsed.c_str());
            } else {
                ImGui::TextUnformatted(repo.last_build_duration.c_str());
            }

            ImGui::TableSetColumnIndex(5);
            ImGui::TextDisabled("%s", repo.last_updated.c_str());

            ImGui::TableSetColumnIndex(6);
            float cell_right_x = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
            ImGui::BeginDisabled(busy);
            if (ImGui::SmallButton("Update")) {
                selected_repo_id_ = repo.id;
                active_log_repo_id_ = repo.id;
                manager_.start_update_repo(repo.id);
            }
            wrap_small_button(cell_right_x, "Rebuild Image");
            if (ImGui::SmallButton("Rebuild Image")) {
                selected_repo_id_ = repo.id;
                active_log_repo_id_ = repo.id;
                manager_.start_rebuild_image(repo.id);
            }
            wrap_small_button(cell_right_x, "Build");
            if (ImGui::SmallButton("Build")) {
                selected_repo_id_ = repo.id;
                active_log_repo_id_ = repo.id;
                manager_.start_build_repo(repo.id, false);
            }
            ImGui::EndDisabled();
            wrap_small_button(cell_right_x, "Log");
            if (ImGui::SmallButton("Log")) {
                selected_repo_id_ = repo.id;
                active_log_repo_id_ = repo.id;
                log_load_notice_.clear();
                auto rlog = manager_.repo_log(repo.id);
                if (rlog->size() == 0 && !repo.last_log_file.empty()) {
                    log_load_notice_ = manager_.load_repo_log_from_disk(repo.id);
                }
            }
            wrap_small_button(cell_right_x, "Edit");
            if (ImGui::SmallButton("Edit")) {
                selected_repo_id_ = repo.id;
                open_edit_modal(repo);
            }
            ImGui::BeginDisabled(busy);
            float trash_size = ImGui::GetTextLineHeight() + ImGui::GetStyle().FramePadding.y * 0.5f;
            wrap_small_button_width(cell_right_x, trash_size);
            if (small_trash_button("##remove_repo", trash_size, "Remove Repository")) {
                std::string remove_id = repo.id;
                manager_.remove_repo(remove_id);
                auto remaining = manager_.repos_snapshot();
                if (selected_repo_id_ == remove_id) {
                    selected_repo_id_ = remaining.empty() ? "" : remaining.front().id;
                }
                if (active_log_repo_id_ == remove_id) {
                    active_log_repo_id_.clear();
                }
            }
            ImGui::EndDisabled();

            ImGui::PopID();
        }
        ImGui::EndTable();
    }
}

void AppUI::render_repo_details() {
    ImGui::Text("Repository Details");
    ImGui::Separator();

    auto repos = manager_.repos_snapshot();
    auto it = std::find_if(repos.begin(), repos.end(),
                           [&](const RepoEntry& r) { return r.id == selected_repo_id_; });
    if (it == repos.end()) {
        ImGui::TextDisabled("Select a repository to inspect its Podman & AppImage settings.");
        return;
    }

    const RepoEntry& r = *it;
    bool busy = manager_.is_busy();

    ImGui::PushTextWrapPos(0.0f);

    ImVec4 title_col = active_dark_ ? ImVec4(0.95f, 0.96f, 0.98f, 1.0f) : ImVec4(0.10f, 0.12f, 0.16f, 1.0f);
    ImGui::TextColored(title_col, "%s", r.name.c_str());
    ImGui::SameLine();
    ImGui::TextColored(status_color(r.status, active_dark_), "[%s]", to_string(r.status));

    ImGui::Spacing();
    ImGui::TextDisabled("URL:");
    ImGui::TextWrapped("%s", r.url.c_str());

    ImGui::TextDisabled("Podman Container:");
    ImGui::TextWrapped("%s", manager_.repo_container_name(r).c_str());

    ImGui::TextDisabled("Podman Image:");
    ImGui::TextWrapped("%s", r.container_image.c_str());

    ImGui::TextDisabled("Base Image:");
    if (!r.base_image.empty()) {
        ImGui::TextWrapped("%s (override)", r.base_image.c_str());
    } else {
        ImGui::TextWrapped("%s", read_base_image_from_containerfile(r.container_file).c_str());
    }

    ImGui::TextDisabled("Containerfile:");
    ImGui::TextWrapped("%s", r.container_file.empty() ? "(none)" : r.container_file.c_str());

    ImGui::TextDisabled("Build Script:");
    ImGui::TextWrapped("%s", r.build_script.empty() ? "(inline custom command)" : r.build_script.c_str());

    ImGui::TextDisabled("Last Built:");
    ImGui::TextWrapped("%s", r.last_built.c_str());

    ImGui::TextDisabled("Build Time:");
    {
        std::string elapsed = manager_.active_build_elapsed(r.id);
        ImGui::TextWrapped("%s", elapsed.empty() ? r.last_build_duration.c_str() : elapsed.c_str());
    }

    ImGui::TextDisabled("Output Dir:");
    ImGui::TextWrapped("%s", manager_.appimages_dir().c_str());

    if (!r.last_artifact.empty()) {
        ImGui::TextDisabled("Latest AppImage:");
        ImGui::TextColored(active_dark_ ? ImVec4(0.45f, 0.88f, 0.55f, 1.0f) : ImVec4(0.09f, 0.52f, 0.18f, 1.0f), "%s", r.last_artifact.c_str());
    }

    if (!r.last_log_file.empty()) {
        ImGui::TextDisabled("Last Build Log:");
        ImGui::TextWrapped("%s", r.last_log_file.c_str());
    }

    if (!r.last_error.empty()) {
        ImGui::Spacing();
        ImGui::TextColored(active_dark_ ? ImVec4(0.96f, 0.40f, 0.40f, 1.0f) : ImVec4(0.76f, 0.12f, 0.12f, 1.0f), "Last Error: %s", r.last_error.c_str());
    }

    ImGui::PopTextWrapPos();
    (void)busy;
}

void AppUI::render_containers_tab() {
    double now = ImGui::GetTime();
    ImGui::BeginChild("ContainersPane", ImVec2(0.0f, 0.0f), ImGuiChildFlags_Borders);

    bool refreshing = manager_.is_refreshing_containers();
    bool busy = manager_.is_busy();

    if (ImGui::Button("Refresh")) {
        last_container_refresh_time_ = now;
        manager_.refresh_containers_async(show_all_containers_);
    }
    ImGui::SameLine();
    if (ImGui::Checkbox("Show stopped (-a)", &show_all_containers_)) {
        last_container_refresh_time_ = now;
        manager_.refresh_containers_async(show_all_containers_);
    }
    if (refreshing) {
        ImGui::SameLine();
        ImGui::TextDisabled("Refreshing...");
    }

    std::string err = manager_.containers_error();
    if (!err.empty()) {
        ImGui::TextColored(active_dark_ ? ImVec4(0.96f, 0.40f, 0.40f, 1.0f) : ImVec4(0.76f, 0.12f, 0.12f, 1.0f),
                           "%s", err.c_str());
    }

    auto containers = manager_.containers_snapshot();
    ImGui::Separator();

    if (containers.empty()) {
        ImGui::TextDisabled(show_all_containers_ ? "No Podman containers found." : "No running Podman containers.");
        ImGui::EndChild();
        return;
    }

    ImGuiTableFlags table_flags =
        ImGuiTableFlags_RowBg |
        ImGuiTableFlags_BordersInnerV |
        ImGuiTableFlags_NoSavedSettings |
        ImGuiTableFlags_ScrollY |
        ImGuiTableFlags_ScrollX |
        ImGuiTableFlags_SizingFixedFit;

    if (ImGui::BeginTable("ContainersTable", 6, table_flags)) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("ID", ImGuiTableColumnFlags_NoHide);
        ImGui::TableSetupColumn("Name");
        ImGui::TableSetupColumn("Image");
        ImGui::TableSetupColumn("State");
        ImGui::TableSetupColumn("Status");
        ImGui::TableSetupColumn("Actions", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableHeadersRow();

        for (const auto& c : containers) {
            ImGui::TableNextRow();
            ImGui::PushID(c.id.c_str());

            ImGui::TableSetColumnIndex(0);
            ImGui::TextDisabled("%s", c.id.c_str());

            ImGui::TableSetColumnIndex(1);
            ImGui::TextUnformatted(c.name.empty() ? "-" : c.name.c_str());

            ImGui::TableSetColumnIndex(2);
            ImGui::TextUnformatted(c.image.c_str());

            ImGui::TableSetColumnIndex(3);
            bool running = contains_ci(c.state, "running");
            ImVec4 st_col = running
                ? (active_dark_ ? ImVec4(0.35f, 0.85f, 0.45f, 1.0f) : ImVec4(0.10f, 0.54f, 0.20f, 1.0f))
                : (active_dark_ ? ImVec4(0.68f, 0.72f, 0.78f, 1.0f) : ImVec4(0.36f, 0.40f, 0.46f, 1.0f));
            ImGui::TextColored(st_col, "%s", c.state.empty() ? "-" : c.state.c_str());

            ImGui::TableSetColumnIndex(4);
            ImGui::TextDisabled("%s", c.status.c_str());

            ImGui::TableSetColumnIndex(5);
            float cell_right_x = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
            ImGui::BeginDisabled(busy);
            if (ImGui::SmallButton("Logs")) {
                manager_.start_container_logs(c.id, c.name);
            }
            wrap_small_button(cell_right_x, running ? "Stop" : "Start");
            if (!running) {
                if (ImGui::SmallButton("Start")) {
                    manager_.start_start_container(c.id, c.name);
                }
            } else {
                if (ImGui::SmallButton("Stop")) {
                    manager_.start_stop_container(c.id, c.name);
                }
            }
            wrap_small_button(cell_right_x, "Delete");
            if (ImGui::SmallButton("Delete")) {
                manager_.start_delete_container(c.id, c.name);
            }
            ImGui::EndDisabled();
            wrap_small_button(cell_right_x, "Terminal");
            if (ImGui::SmallButton("Terminal")) {
                manager_.open_terminal_for_container(c.id, c.name);
            }

            ImGui::PopID();
        }
        ImGui::EndTable();
    }

    ImGui::EndChild();
}

void AppUI::render_output_window() {
    auto repos = manager_.repos_snapshot();

    std::string active_label = "All Output";
    std::string active_log_file;
    if (!active_log_repo_id_.empty()) {
        auto it = std::find_if(repos.begin(), repos.end(),
                               [&](const RepoEntry& r) { return r.id == active_log_repo_id_; });
        if (it != repos.end()) {
            active_label = it->name;
            active_log_file = it->last_log_file;
        } else {
            active_log_repo_id_.clear();
        }
    }

    LogBuffer* target_buf = &manager_.logs();
    std::shared_ptr<LogBuffer> repo_buf;
    if (!active_log_repo_id_.empty()) {
        repo_buf = manager_.repo_log(active_log_repo_id_);
        target_buf = repo_buf.get();
    }

    auto entries = target_buf->snapshot();

    ImGui::Text("Build Output (%zu)", entries.size());
    ImGui::SameLine(0.0f, 12.0f);
    ImGui::SetNextItemWidth(160.0f);
    if (ImGui::BeginCombo("##LogSource", active_label.c_str())) {
        if (ImGui::Selectable("All Output", active_log_repo_id_.empty())) {
            active_log_repo_id_.clear();
            log_load_notice_.clear();
        }
        for (const auto& r : repos) {
            bool is_sel = (active_log_repo_id_ == r.id);
            if (ImGui::Selectable(r.name.c_str(), is_sel)) {
                active_log_repo_id_ = r.id;
                log_load_notice_.clear();
                auto rlog = manager_.repo_log(r.id);
                if (rlog->size() == 0 && !r.last_log_file.empty()) {
                    log_load_notice_ = manager_.load_repo_log_from_disk(r.id);
                }
            }
        }
        ImGui::EndCombo();
    }

    if (!active_log_repo_id_.empty()) {
        ImGui::SameLine();
        if (ImGui::Button("Load Last Log")) {
            log_load_notice_ = manager_.load_repo_log_from_disk(active_log_repo_id_);
        }
    }

    ImGui::SameLine(0.0f, 12.0f);
    ImGui::SetNextItemWidth(200.0f);
    ImGui::InputTextWithHint("##LogFilter", "Filter output...", log_filter_, sizeof(log_filter_));
    ImGui::SameLine();
    ImGui::Checkbox("Auto-scroll", &auto_scroll_);
    ImGui::SameLine();
    ImGui::Checkbox("Selectable", &selectable_log_);
    ImGui::SameLine();
    if (ImGui::Button("Copy All")) {
        ImGui::SetClipboardText(target_buf->full_text().c_str());
    }
    ImGui::SameLine();
    if (ImGui::Button("Clear")) {
        target_buf->clear();
        log_load_notice_.clear();
        cached_log_text_.clear();
        cached_log_count_ = 0;
    }

    if (!active_log_file.empty()) {
        ImGui::TextDisabled("Log file: %s", active_log_file.c_str());
    }
    if (!log_load_notice_.empty()) {
        ImGui::TextColored(active_dark_ ? ImVec4(0.95f, 0.65f, 0.25f, 1.0f) : ImVec4(0.74f, 0.36f, 0.04f, 1.0f),
                           "%s", log_load_notice_.c_str());
    }

    ImGui::Separator();

    bool dirty = target_buf->consume_dirty();
    if (selectable_log_) {
        std::string filter_str(log_filter_);
        if (dirty ||
            cached_log_repo_id_ != active_log_repo_id_ ||
            cached_log_filter_ != filter_str ||
            cached_log_count_ != entries.size()) {
            cached_log_text_.clear();
            cached_log_text_.reserve(entries.size() * 64);
            bool has_filter = !filter_str.empty();
            for (const auto& e : entries) {
                if (!has_filter || contains_case_insensitive(e.text, log_filter_)) {
                    cached_log_text_.push_back('[');
                    cached_log_text_.append(e.timestamp);
                    cached_log_text_.append("] ");
                    cached_log_text_.append(e.text);
                    cached_log_text_.push_back('\n');
                }
            }
            cached_log_repo_id_ = active_log_repo_id_;
            cached_log_filter_ = filter_str;
            cached_log_count_ = entries.size();
        }

        // Read-only multiline input supports mouse drag highlighting, Ctrl+A, and Ctrl+C
        struct ScrollCallbackState {
            bool scroll_to_end;
        };
        ScrollCallbackState scroll_state{auto_scroll_ && dirty};
        auto scroll_cb = [](ImGuiInputTextCallbackData* data) -> int {
            auto* st = static_cast<ScrollCallbackState*>(data->UserData);
            if (st && st->scroll_to_end) {
                data->CursorPos = data->BufTextLen;
                data->SelectionStart = data->BufTextLen;
                data->SelectionEnd = data->BufTextLen;
            }
            return 0;
        };

        ImVec2 avail = ImGui::GetContentRegionAvail();
        ImGui::PushStyleColor(ImGuiCol_FrameBg, ImGui::GetStyleColorVec4(ImGuiCol_ChildBg));
        if (auto_scroll_ && dirty) {
            ImGui::SetNextWindowScroll(ImVec2(-1.0f, FLT_MAX));
        }
        ImGui::InputTextMultiline(
            "##BuildOutputSelectable",
            cached_log_text_.data(),
            cached_log_text_.size() + 1,
            avail,
            ImGuiInputTextFlags_ReadOnly | ImGuiInputTextFlags_NoUndoRedo | ImGuiInputTextFlags_CallbackAlways,
            scroll_cb,
            &scroll_state);
        ImGui::PopStyleColor();
    } else {
        ImGui::BeginChild("LogScrollRegion", ImVec2(0.0f, 0.0f), ImGuiChildFlags_None,
                          ImGuiWindowFlags_HorizontalScrollbar);

        ImGuiListClipper clipper;
        bool has_filter = (log_filter_[0] != '\0');
        if (!has_filter) {
            clipper.Begin(static_cast<int>(entries.size()));
            while (clipper.Step()) {
                for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
                    const auto& e = entries[static_cast<std::size_t>(i)];
                    ImGui::TextDisabled("[%s]", e.timestamp.c_str());
                    ImGui::SameLine();
                    ImGui::TextColored(log_line_color(e, active_dark_), "%s", e.text.c_str());
                }
            }
        } else {
            for (const auto& e : entries) {
                if (contains_case_insensitive(e.text, log_filter_)) {
                    ImGui::TextDisabled("[%s]", e.timestamp.c_str());
                    ImGui::SameLine();
                    ImGui::TextColored(log_line_color(e, active_dark_), "%s", e.text.c_str());
                }
            }
        }

        if (auto_scroll_ && (dirty || ImGui::GetScrollY() >= ImGui::GetScrollMaxY())) {
            ImGui::SetScrollHereY(1.0f);
        }
        ImGui::EndChild();
    }
}

void AppUI::open_add_modal() {
    modal_is_edit_ = false;
    modal_editing_id_.clear();
    modal_error_.clear();
    copy_to_buf(modal_name_, sizeof(modal_name_), "");
    copy_to_buf(modal_url_, sizeof(modal_url_), "");
    copy_to_buf(modal_branch_, sizeof(modal_branch_), "main");
    copy_to_buf(modal_container_file_, sizeof(modal_container_file_),
                (fs::path(manager_.asset_base_dir()) / "containers" / "generic.Containerfile").string());
    copy_to_buf(modal_container_image_, sizeof(modal_container_image_), "");
    copy_to_buf(modal_base_image_, sizeof(modal_base_image_), "");
    copy_to_buf(modal_build_script_, sizeof(modal_build_script_), "");
    copy_to_buf(modal_custom_cmd_, sizeof(modal_custom_cmd_),
                "cmake -S /src -B /build/cmake -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr && "
                "cmake --build /build/cmake --parallel $(nproc)");
    modal_rebuild_image_ = false;
    show_repo_modal_ = true;
}

void AppUI::open_edit_modal(const RepoEntry& repo) {
    modal_is_edit_ = true;
    modal_editing_id_ = repo.id;
    modal_error_.clear();
    copy_to_buf(modal_name_, sizeof(modal_name_), repo.name);
    copy_to_buf(modal_url_, sizeof(modal_url_), repo.url);
    copy_to_buf(modal_branch_, sizeof(modal_branch_), repo.branch);
    copy_to_buf(modal_container_file_, sizeof(modal_container_file_), repo.container_file);
    copy_to_buf(modal_container_image_, sizeof(modal_container_image_), repo.container_image);
    copy_to_buf(modal_base_image_, sizeof(modal_base_image_), repo.base_image);
    copy_to_buf(modal_build_script_, sizeof(modal_build_script_), repo.build_script);
    copy_to_buf(modal_custom_cmd_, sizeof(modal_custom_cmd_), repo.custom_command);
    modal_rebuild_image_ = repo.rebuild_image;
    show_repo_modal_ = true;
}

void AppUI::render_repo_modal() {
    if (show_repo_modal_) {
        ImGui::OpenPopup(modal_is_edit_ ? "Edit Repository" : "Add Repository");
        show_repo_modal_ = false;
    }

    ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(780.0f, 600.0f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSizeConstraints(ImVec2(520.0f, 420.0f), ImVec2(FLT_MAX, FLT_MAX));

    const char* title = modal_is_edit_ ? "Edit Repository" : "Add Repository";
    if (ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_None)) {
        ImGui::BeginChild("RepoModalFields", ImVec2(0.0f, -44.0f), ImGuiChildFlags_None);
        ImGui::PushItemWidth(-FLT_MIN);

        ImGui::TextUnformatted("Name");
        ImGui::InputText("##ModalName", modal_name_, sizeof(modal_name_));

        ImGui::TextUnformatted("Git URL");
        ImGui::InputTextMultiline("##ModalGitUrl", modal_url_, sizeof(modal_url_),
                                  ImVec2(-FLT_MIN, ImGui::GetTextLineHeight() * 2.4f));

        ImGui::TextUnformatted("Branch");
        ImGui::InputText("##ModalBranch", modal_branch_, sizeof(modal_branch_));

        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();

        ImGui::TextUnformatted("Containerfile");
        ImGui::InputTextMultiline("##ModalContainerfile", modal_container_file_, sizeof(modal_container_file_),
                                  ImVec2(-FLT_MIN, ImGui::GetTextLineHeight() * 2.4f));

        ImGui::TextUnformatted("Container Image");
        ImGui::InputTextWithHint("##ModalContainerImage", "auto (localhost/<id>:latest)",
                                 modal_container_image_, sizeof(modal_container_image_));

        ImGui::TextUnformatted("Base Image (optional override via --from)");
        {
            const float preset_w = 190.0f;
            const float spacing = ImGui::GetStyle().ItemSpacing.x;
            const float input_w = std::max(120.0f, ImGui::GetContentRegionAvail().x - preset_w - spacing);
            std::string default_hint = "default (" + read_base_image_from_containerfile(modal_container_file_) + ")";
            ImGui::PushItemWidth(input_w);
            ImGui::InputTextWithHint("##ModalBaseImage", default_hint.c_str(),
                                     modal_base_image_, sizeof(modal_base_image_));
            ImGui::PopItemWidth();
            ImGui::SameLine();
            ImGui::PushItemWidth(preset_w);
            const char* preset_preview = "Presets...";
            if (ImGui::BeginCombo("##ModalBaseImagePreset", preset_preview)) {
                struct BasePreset { const char* label; const char* value; };
                static constexpr BasePreset kPresets[] = {
                    {"(Containerfile default)", ""},
                    {"debian:trixie-slim",      "debian:trixie-slim"},
                    {"debian:bookworm-slim",    "debian:bookworm-slim"},
                    {"ubuntu:24.04",            "ubuntu:24.04"},
                    {"ubuntu:22.04",            "ubuntu:22.04"},
                    {"fedora:41",               "fedora:41"},
                };
                for (const auto& p : kPresets) {
                    bool selected = (std::string(modal_base_image_) == p.value);
                    if (ImGui::Selectable(p.label, selected)) {
                        copy_to_buf(modal_base_image_, sizeof(modal_base_image_), p.value);
                    }
                    if (selected) {
                        ImGui::SetItemDefaultFocus();
                    }
                }
                ImGui::EndCombo();
            }
            ImGui::PopItemWidth();
        }

        ImGui::TextUnformatted("Build Script (optional path mounted at /build-appimage.sh)");
        ImGui::InputTextMultiline("##ModalBuildScript", modal_build_script_, sizeof(modal_build_script_),
                                  ImVec2(-FLT_MIN, ImGui::GetTextLineHeight() * 2.4f));

        ImGui::TextUnformatted("Custom Command");
        ImGui::TextDisabled("Used if Build Script is empty:");
        float avail_cmd_w = ImGui::GetContentRegionAvail().x;
        float char_w = ImGui::CalcTextSize("n").x;
        std::size_t target_cols = char_w > 1.0f
            ? static_cast<std::size_t>(std::max(28.0f, (avail_cmd_w - 28.0f) / char_w))
            : 72;
        static bool cmd_active_last_frame = false;
        static float last_wrap_width = 0.0f;
        bool has_overlong_line = false;
        {
            std::size_t cur_len = 0;
            for (const char* p = modal_custom_cmd_; *p != '\0'; ++p) {
                if (*p == '\n') {
                    cur_len = 0;
                } else if (++cur_len > target_cols) {
                    has_overlong_line = true;
                    break;
                }
            }
        }
        if (!cmd_active_last_frame && (has_overlong_line || std::abs(avail_cmd_w - last_wrap_width) > 20.0f)) {
            std::string wrapped = soft_wrap_text(unwrap_command_text(modal_custom_cmd_), target_cols);
            copy_to_buf(modal_custom_cmd_, sizeof(modal_custom_cmd_), wrapped);
            last_wrap_width = avail_cmd_w;
        }
        float cmd_h = std::max(110.0f, ImGui::GetContentRegionAvail().y - 68.0f);
        ImGui::InputTextMultiline("##ModalCustomCmd", modal_custom_cmd_, sizeof(modal_custom_cmd_),
                                  ImVec2(-FLT_MIN, cmd_h));
        cmd_active_last_frame = ImGui::IsItemActive();

        ImGui::Spacing();
        ImGui::Checkbox("Always rebuild Podman image before building", &modal_rebuild_image_);

        if (!modal_error_.empty()) {
            ImGui::TextColored(active_dark_ ? ImVec4(0.96f, 0.38f, 0.38f, 1.0f) : ImVec4(0.76f, 0.12f, 0.12f, 1.0f),
                               "%s", modal_error_.c_str());
        }

        ImGui::PopItemWidth();
        ImGui::EndChild();

        ImGui::Separator();
        if (ImGui::Button(modal_is_edit_ ? "Save" : "Add", ImVec2(120.0f, 0.0f))) {
            RepoEntry entry;
            entry.id = modal_is_edit_ ? modal_editing_id_ : sanitize_id(modal_name_);
            entry.name = modal_name_;
            entry.url = modal_url_;
            entry.branch = modal_branch_;
            entry.container_file = modal_container_file_;
            entry.container_image = modal_container_image_;
            entry.base_image = modal_base_image_;
            entry.build_script = modal_build_script_;
            entry.custom_command = unwrap_command_text(modal_custom_cmd_);
            entry.rebuild_image = modal_rebuild_image_;

            std::string err;
            bool ok = modal_is_edit_ ? manager_.update_repo_entry(entry, err)
                                     : manager_.add_repo(entry, err);
            if (ok) {
                selected_repo_id_ = entry.id;
                ImGui::CloseCurrentPopup();
            } else {
                modal_error_ = err;
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(120.0f, 0.0f))) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

void AppUI::render_settings_modal() {
    if (show_settings_modal_) {
        ImGui::OpenPopup("Settings");
        show_settings_modal_ = false;
    }

    ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(540.0f, 0.0f), ImGuiCond_Appearing);

    if (ImGui::BeginPopupModal("Settings", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        const char* theme_items[] = {"System", "Dark", "Light"};
        int current_theme = static_cast<int>(theme_mode_);
        if (ImGui::Combo("Theme", &current_theme, theme_items, 3)) {
            set_theme_mode(static_cast<ThemeMode>(current_theme));
        }

        ImGui::Separator();

        // Font dropdown populated from system fonts
        std::string current_label = "Default (Built-in)";
        std::string cur_path(settings_font_path_);
        if (!cur_path.empty()) {
            bool matched = false;
            for (const auto& item : system_fonts_) {
                if (item.second == cur_path) {
                    current_label = item.first;
                    matched = true;
                    break;
                }
            }
            if (!matched) {
                current_label = fs::path(cur_path).filename().string();
            }
        }

        if (ImGui::BeginCombo("Font", current_label.c_str())) {
            for (const auto& item : system_fonts_) {
                bool is_sel = (item.second == cur_path);
                if (ImGui::Selectable(item.first.c_str(), is_sel)) {
                    copy_to_buf(settings_font_path_, sizeof(settings_font_path_), item.second);
                    settings_error_.clear();
                }
                if (is_sel) {
                    ImGui::SetItemDefaultFocus();
                }
            }
            ImGui::EndCombo();
        }

        ImGui::InputTextWithHint("Font Path", "Optional path to .ttf or .otf file (blank = built-in)",
                                 settings_font_path_, sizeof(settings_font_path_));
        ImGui::SliderFloat("Font Size", &settings_font_size_, 10.0f, 32.0f, "%.0f px");
        settings_font_size_ = std::clamp(settings_font_size_, 10.0f, 32.0f);

        if (!settings_error_.empty()) {
            ImGui::TextColored(active_dark_ ? ImVec4(0.96f, 0.38f, 0.38f, 1.0f) : ImVec4(0.76f, 0.12f, 0.12f, 1.0f),
                               "%s", settings_error_.c_str());
        }

        ImGui::Spacing();
        if (ImGui::Button("Apply", ImVec2(110.0f, 0.0f))) {
            std::string chosen_path(settings_font_path_);
            if (!chosen_path.empty() && !fs::exists(chosen_path)) {
                settings_error_ = "Font file not found: " + chosen_path;
            } else {
                manager_.set_font(chosen_path, settings_font_size_);
                pending_font_reload_ = true;
                settings_error_.clear();
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Reset Default", ImVec2(120.0f, 0.0f))) {
            settings_font_path_[0] = '\0';
            settings_font_size_ = 15.0f;
            manager_.set_font("", 15.0f);
            pending_font_reload_ = true;
            settings_error_.clear();
        }
        ImGui::SameLine();
        if (ImGui::Button("Close", ImVec2(110.0f, 0.0f))) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

} // namespace podman_appimage_builder
