#include "podman_appimage_builder/app_ui.hpp"
#include "podman_appimage_builder/build_manager.hpp"

#include "imgui.h"
#include "backends/imgui_impl_glfw.h"
#include "backends/imgui_impl_opengl3.h"

#include <GLFW/glfw3.h>

#include <cstdio>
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

static std::string find_assets_dir(const char* argv0) {
    std::vector<fs::path> candidates = {
        fs::current_path() / "assets",
    };
    if (argv0 && *argv0 != '\0') {
        fs::path exe_dir = fs::weakly_canonical(fs::path(argv0)).parent_path();
        candidates.push_back(exe_dir / ".." / ".." / "assets");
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

    GLFWwindow* window = glfwCreateWindow(1280, 780, "Podman AppImage Builder", nullptr, nullptr);
    if (!window) {
        glfwTerminate();
        return 1;
    }

    glfwMakeContextCurrent(window);
    glfwSwapInterval(1); // Enable vsync

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.IniFilename = nullptr;

    std::string assets_dir = find_assets_dir(argv[0]);
    podman_appimage_builder::BuildManager manager(assets_dir);
    podman_appimage_builder::AppUI ui(manager);
    ui.apply_theme();

    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init(glsl_version);

    reload_imgui_font(io, ui.active_font_path(), ui.active_font_size(), true);

    while (!glfwWindowShouldClose(window)) {
        glfwPollEvents();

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

    manager.stop_all_running_containers();

    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();

    glfwDestroyWindow(window);
    glfwTerminate();
    return 0;
}
