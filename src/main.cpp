#include "podman_appimage_builder/app_ui.hpp"
#include "podman_appimage_builder/build_manager.hpp"

#include "imgui.h"
#include "backends/imgui_impl_glfw.h"
#include "backends/imgui_impl_opengl3.h"

#include <GLFW/glfw3.h>
#include <png.h>

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

namespace fs = std::filesystem;

static void reload_imgui_font(ImGuiIO& io, const std::string& font_path, float font_size, bool recreate_gpu_texture) {
    io.Fonts->Clear();
    bool loaded = false;
    if (!font_path.empty() && fs::exists(font_path)) {
        ImFont* f = io.Fonts->AddFontFromFileTTF(font_path.c_str(), font_size);
        if (f != nullptr) {
            loaded = true;
        }
    }
    if (!loaded) {
        ImFontConfig cfg;
        cfg.SizePixels = font_size;
        io.Fonts->AddFontDefault(&cfg);
    }
    io.Fonts->Build();
    if (recreate_gpu_texture) {
        ImGui_ImplOpenGL3_DestroyFontsTexture();
        ImGui_ImplOpenGL3_CreateFontsTexture();
    }
}

static void glfw_error_callback(int error, const char* description) {
    std::fprintf(stderr, "GLFW Error %d: %s\n", error, description);
}

static bool load_png_rgba(const fs::path& path, int& width, int& height, std::vector<unsigned char>& pixels) {
    if (!fs::exists(path)) {
        return false;
    }
    png_image image;
    std::memset(&image, 0, sizeof(image));
    image.version = PNG_IMAGE_VERSION;
    if (!png_image_begin_read_from_file(&image, path.c_str())) {
        return false;
    }
    image.format = PNG_FORMAT_RGBA;
    pixels.resize(PNG_IMAGE_SIZE(image));
    if (!png_image_finish_read(&image, nullptr, pixels.data(), 0, nullptr)) {
        png_image_free(&image);
        return false;
    }
    width = static_cast<int>(image.width);
    height = static_cast<int>(image.height);
    png_image_free(&image);
    return true;
}

static std::string find_assets_dir(const char* argv0) {
    std::vector<fs::path> candidates = {
        fs::current_path() / "assets",
    };
    if (argv0 && *argv0 != '\0') {
        fs::path exe_dir = fs::weakly_canonical(fs::path(argv0)).parent_path();
        candidates.push_back(exe_dir / ".." / ".." / "assets");
        candidates.push_back(exe_dir / ".." / "share" / "podman-appimage-builder" / "assets");
        candidates.push_back(exe_dir / "assets");
    }
    for (const auto& c : candidates) {
        if (fs::exists(c / "containers" / "freecad.Containerfile")) {
            return fs::weakly_canonical(c).string();
        }
    }
    return (fs::current_path() / "assets").string();
}

int main(int argc, char** argv) {
    (void)argc;
    glfwSetErrorCallback(glfw_error_callback);
    if (!glfwInit()) {
        std::fprintf(stderr, "Failed to initialize GLFW.\n");
        return 1;
    }

    const char* glsl_version = "#version 130";
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 0);
#ifdef GLFW_WAYLAND_APP_ID
    glfwWindowHintString(GLFW_WAYLAND_APP_ID, "podman-appimage-builder");
#endif
#ifdef GLFW_X11_CLASS_NAME
    glfwWindowHintString(GLFW_X11_CLASS_NAME, "podman-appimage-builder");
#endif

    std::string assets_dir = find_assets_dir(argv[0]);
    podman_appimage_builder::BuildManager manager(assets_dir);
    podman_appimage_builder::WindowState win_state = manager.window_state();

    GLFWwindow* window = glfwCreateWindow(win_state.width, win_state.height,
                                          "Podman AppImage Builder", nullptr, nullptr);
    if (!window) {
        glfwTerminate();
        return 1;
    }

#ifdef GLFW_PLATFORM_WAYLAND
    const bool is_wayland = (glfwGetPlatform() == GLFW_PLATFORM_WAYLAND);
#else
    const bool is_wayland = false;
#endif
    if (!is_wayland && win_state.has_position) {
        glfwSetWindowPos(window, win_state.x, win_state.y);
    }
    if (win_state.maximized) {
        glfwMaximizeWindow(window);
    }

    glfwMakeContextCurrent(window);
    glfwSwapInterval(1); // Enable vsync

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.IniFilename = nullptr;

    if (!is_wayland) {
        int icon_w = 0, icon_h = 0;
        std::vector<unsigned char> icon_pixels;
        if (load_png_rgba(fs::path(assets_dir) / "icon.png", icon_w, icon_h, icon_pixels)) {
            GLFWimage icon{};
            icon.width = icon_w;
            icon.height = icon_h;
            icon.pixels = icon_pixels.data();
            glfwSetWindowIcon(window, 1, &icon);
        }
    }
    podman_appimage_builder::AppUI ui(manager);
    ui.apply_theme();

    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init(glsl_version);

    reload_imgui_font(io, ui.active_font_path(), ui.active_font_size(), true);

    while (!glfwWindowShouldClose(window)) {
        glfwPollEvents();

        const bool iconified = (glfwGetWindowAttrib(window, GLFW_ICONIFIED) == GLFW_TRUE);
        const bool maximized = (glfwGetWindowAttrib(window, GLFW_MAXIMIZED) == GLFW_TRUE);
        win_state.maximized = maximized;
        if (!iconified && !maximized) {
            int cur_w = 0, cur_h = 0;
            glfwGetWindowSize(window, &cur_w, &cur_h);
            if (cur_w >= 400 && cur_h >= 300) {
                win_state.width = cur_w;
                win_state.height = cur_h;
            }
            if (!is_wayland) {
                int cur_x = 0, cur_y = 0;
                glfwGetWindowPos(window, &cur_x, &cur_y);
                win_state.x = cur_x;
                win_state.y = cur_y;
                win_state.has_position = true;
            }
        }

        if (ui.consume_font_reload_request()) {
            reload_imgui_font(io, ui.active_font_path(), ui.active_font_size(), true);
        }

        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();

        ui.render();

        if (ui.consume_exit_request()) {
            glfwSetWindowShouldClose(window, GLFW_TRUE);
        }

        ImGui::Render();
        int display_w = 0, display_h = 0;
        glfwGetFramebufferSize(window, &display_w, &display_h);
        glViewport(0, 0, display_w, display_h);
        const ImVec4 bg = ui.is_dark_active()
            ? ImVec4(0.08f, 0.09f, 0.11f, 1.0f)
            : ImVec4(0.93f, 0.94f, 0.96f, 1.0f);
        glClearColor(bg.x, bg.y, bg.z, bg.w);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());

        glfwSwapBuffers(window);
    }

    manager.set_window_state(win_state);
    manager.stop_all_running_containers();

    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();

    glfwDestroyWindow(window);
    glfwTerminate();
    return 0;
}
