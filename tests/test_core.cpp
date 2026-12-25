#include "podman_appimage_builder/build_manager.hpp"
#include "podman_appimage_builder/log_buffer.hpp"
#include "podman_appimage_builder/process_runner.hpp"
#include "podman_appimage_builder/repo_config.hpp"

#include <atomic>
#include <cassert>
#include <filesystem>
#include <iostream>

namespace fs = std::filesystem;

using namespace podman_appimage_builder;

static void test_sanitize_id() {
    assert(sanitize_id("FreeCAD") == "freecad");
    assert(sanitize_id("My Cool App!") == "my-cool-app");
    assert(sanitize_id("  ---Blender 4.3---  ") == "blender-4-3");
    assert(sanitize_id("!!!") == "repo");
    std::cout << "[PASS] test_sanitize_id\n";
}

static void test_config_roundtrip() {
    fs::path tmp_dir = fs::temp_directory_path() / "podman_appimage_builder_test_cfg";
    fs::remove_all(tmp_dir);
    std::string cfg_path = (tmp_dir / "repos.json").string();

    AppConfig cfg = load_config(cfg_path, "/tmp/assets");
    assert(cfg.repos.size() == 1);
    assert(cfg.theme == ThemeMode::System);
    assert(cfg.repos[0].id == "freecad");
    assert(cfg.repos[0].name == "FreeCAD");
    assert(cfg.repos[0].url == "https://github.com/FreeCAD/FreeCAD.git");
    assert(cfg.repos[0].last_built == "Never");

    RepoEntry extra = make_template_repo("DemoApp", "https://example.com/demo.git", "develop", "/tmp/assets");
    extra.last_built = "2026-12-24 19:00:00 UTC";
    extra.base_image = "ubuntu:22.04";
    cfg.theme = ThemeMode::Light;
    cfg.font_path = "/usr/share/fonts/dejavu/DejaVuSans.ttf";
    cfg.font_size = 18.0f;
    cfg.repos.push_back(extra);
    assert(save_config(cfg));

    AppConfig reloaded = load_config(cfg_path, "/tmp/assets");
    assert(reloaded.theme == ThemeMode::Light);
    assert(reloaded.font_path == "/usr/share/fonts/dejavu/DejaVuSans.ttf");
    assert(reloaded.font_size == 18.0f);
    assert(reloaded.repos.size() == 2);
    assert(reloaded.repos[1].id == "demoapp");
    assert(reloaded.repos[1].branch == "develop");
    assert(reloaded.repos[1].base_image == "ubuntu:22.04");
    assert(reloaded.repos[1].last_built == "2026-12-24 19:00:00 UTC");

    fs::remove_all(tmp_dir);
    std::cout << "[PASS] test_config_roundtrip\n";
}

static void test_log_buffer() {
    LogBuffer buf(3);
    buf.append_multiline(LogLevel::Output, "line1\nline2\nline3\nline4\n");
    assert(buf.size() == 3);
    auto snap = buf.snapshot();
    assert(snap[0].text == "line2");
    assert(snap[1].text == "line3");
    assert(snap[2].text == "line4");
    assert(buf.consume_dirty() == true);
    assert(buf.consume_dirty() == false);

    buf.append_multiline(LogLevel::Output, "part");
    buf.append_multiline(LogLevel::Output, "ial\n");
    snap = buf.snapshot();
    assert(snap.back().text == "partial");

    buf.clear();
    assert(buf.size() == 0);
    std::cout << "[PASS] test_log_buffer\n";
}

static void test_process_runner_and_format() {
    std::string formatted = format_command({"git", "clone", "--branch", "main", "/tmp/my repo"});
    assert(formatted == "git clone --branch main \"/tmp/my repo\"");

    std::atomic<bool> cancel{false};
    std::string captured;
    auto res = run_process_streaming({"echo", "hello-podman-appimage-builder"}, "", cancel,
                                     [&](const std::string& chunk) { captured += chunk; });
    assert(!res.cancelled);
    assert(res.exit_code == 0);
    assert(captured.find("hello-podman-appimage-builder") != std::string::npos);
    std::cout << "[PASS] test_process_runner_and_format\n";
}

static void test_podman_command_generation() {
    fs::path tmp_ws = fs::temp_directory_path() / "podman_appimage_builder_test_ws";
    fs::remove_all(tmp_ws);

    BuildManager mgr("assets", tmp_ws.string());
    auto repos = mgr.repos_snapshot();
    assert(!repos.empty());
    const auto& freecad = repos[0];
    auto img_cmd = mgr.build_podman_image_cmd(freecad);
    assert(img_cmd[0] == "podman" && img_cmd[1] == "build");
    assert(format_command(img_cmd).find("--from") == std::string::npos);

    RepoEntry custom_base = freecad;
    custom_base.base_image = "debian:bookworm-slim";
    auto img_override_cmd = mgr.build_podman_image_cmd(custom_base);
    assert(format_command(img_override_cmd).find("--from debian:bookworm-slim") != std::string::npos);

    auto create_cmd = mgr.build_podman_create_cmd(freecad);
    assert(create_cmd[0] == "podman" && create_cmd[1] == "run");
    std::string create_str = format_command(create_cmd);
    assert(create_str.find("--rm") == std::string::npos);
    assert(create_str.find("--name freecad") != std::string::npos);
    assert(create_str.find(":/src:Z") != std::string::npos);
    assert(create_str.find(":/out:Z") != std::string::npos);

    auto run_cmd = mgr.build_podman_run_cmd(freecad);
    assert(run_cmd[0] == "podman" && run_cmd[1] == "exec");
    assert(run_cmd[2] == "freecad");
    fs::remove_all(tmp_ws);
    std::cout << "[PASS] test_podman_command_generation\n";
}

int main() {
    test_sanitize_id();
    test_config_roundtrip();
    test_log_buffer();
    test_process_runner_and_format();
    test_podman_command_generation();
    std::cout << "All tests passed.\n";
    return 0;
}
