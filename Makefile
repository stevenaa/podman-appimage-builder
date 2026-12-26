CXX := g++
STD := -std=c++20
WARN := -Wall -Wextra -Wpedantic
INCLUDES := -Iinclude -Ithird_party/imgui -Ithird_party/imgui/backends

PKG_CFLAGS := $(shell pkg-config --cflags glfw3 gl libpng 2>/dev/null)
PKG_LIBS := $(shell pkg-config --libs glfw3 gl libpng 2>/dev/null) -ldl -lpthread

DEP_FLAGS := -MMD -MP
RELEASE_FLAGS := -O2 -DNDEBUG
DEBUG_FLAGS := -O0 -g3 -DDEBUG

OBJ_REL := build/obj/release
OBJ_DBG := build/obj/debug
BIN_DIR := build/bin

APP_REL := $(BIN_DIR)/podman-appimage-builder
APP_DBG := $(BIN_DIR)/podman-appimage-builder-debug
TEST_BIN := $(BIN_DIR)/test_core

CORE_SRCS := \
	src/repo_config.cpp \
	src/log_buffer.cpp \
	src/process_runner.cpp \
	src/build_manager.cpp

GUI_SRCS := \
	src/app_ui.cpp \
	src/main.cpp

IMGUI_SRCS := \
	third_party/imgui/imgui.cpp \
	third_party/imgui/imgui_draw.cpp \
	third_party/imgui/imgui_tables.cpp \
	third_party/imgui/imgui_widgets.cpp \
	third_party/imgui/backends/imgui_impl_glfw.cpp \
	third_party/imgui/backends/imgui_impl_opengl3.cpp

CORE_OBJS_REL := $(patsubst src/%.cpp,$(OBJ_REL)/%.o,$(CORE_SRCS))
GUI_OBJS_REL := $(patsubst src/%.cpp,$(OBJ_REL)/%.o,$(GUI_SRCS))
IMGUI_OBJS_REL := $(patsubst third_party/imgui/%.cpp,$(OBJ_REL)/imgui/%.o,$(IMGUI_SRCS))

CORE_OBJS_DBG := $(patsubst src/%.cpp,$(OBJ_DBG)/%.o,$(CORE_SRCS))
GUI_OBJS_DBG := $(patsubst src/%.cpp,$(OBJ_DBG)/%.o,$(GUI_SRCS))
IMGUI_OBJS_DBG := $(patsubst third_party/imgui/%.cpp,$(OBJ_DBG)/imgui/%.o,$(IMGUI_SRCS))

PREFIX ?= $(HOME)/.local
DESTDIR ?=
INSTALL_BIN := $(DESTDIR)$(PREFIX)/bin
INSTALL_SHARE := $(DESTDIR)$(PREFIX)/share
INSTALL_ASSETS := $(INSTALL_SHARE)/podman-appimage-builder/assets
INSTALL_APPS := $(INSTALL_SHARE)/applications
INSTALL_ICONS := $(INSTALL_SHARE)/icons/hicolor/512x512/apps

.PHONY: all build debug test install uninstall clean

all: build

build: $(APP_REL)

debug: $(APP_DBG)

$(APP_REL): $(CORE_OBJS_REL) $(GUI_OBJS_REL) $(IMGUI_OBJS_REL)
	@mkdir -p $(BIN_DIR)
	$(CXX) $(STD) $(RELEASE_FLAGS) $^ -o $@ $(PKG_LIBS)

$(APP_DBG): $(CORE_OBJS_DBG) $(GUI_OBJS_DBG) $(IMGUI_OBJS_DBG)
	@mkdir -p $(BIN_DIR)
	$(CXX) $(STD) $(DEBUG_FLAGS) $^ -o $@ $(PKG_LIBS)

$(OBJ_REL)/%.o: src/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(STD) $(WARN) $(DEP_FLAGS) $(RELEASE_FLAGS) $(INCLUDES) $(PKG_CFLAGS) -c $< -o $@

$(OBJ_DBG)/%.o: src/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(STD) $(WARN) $(DEP_FLAGS) $(DEBUG_FLAGS) $(INCLUDES) $(PKG_CFLAGS) -c $< -o $@

$(OBJ_REL)/imgui/%.o: third_party/imgui/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(STD) $(DEP_FLAGS) $(RELEASE_FLAGS) $(INCLUDES) $(PKG_CFLAGS) -c $< -o $@

$(OBJ_DBG)/imgui/%.o: third_party/imgui/%.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(STD) $(DEP_FLAGS) $(DEBUG_FLAGS) $(INCLUDES) $(PKG_CFLAGS) -c $< -o $@

-include $(CORE_OBJS_REL:.o=.d) $(GUI_OBJS_REL:.o=.d) $(IMGUI_OBJS_REL:.o=.d) \
         $(CORE_OBJS_DBG:.o=.d) $(GUI_OBJS_DBG:.o=.d) $(IMGUI_OBJS_DBG:.o=.d)

test: $(TEST_BIN)
	./$(TEST_BIN)

$(TEST_BIN): tests/test_core.cpp $(CORE_OBJS_DBG)
	@mkdir -p $(BIN_DIR)
	$(CXX) $(STD) $(WARN) $(DEBUG_FLAGS) $(INCLUDES) $^ -o $@ -lpthread

install: build
	@mkdir -p "$(INSTALL_BIN)" "$(INSTALL_ASSETS)" "$(INSTALL_APPS)" "$(INSTALL_ICONS)"
	install -m 755 $(APP_REL) "$(INSTALL_BIN)/podman-appimage-builder"
	cp -a assets/. "$(INSTALL_ASSETS)/"
	install -m 644 assets/icon.png "$(INSTALL_ICONS)/podman-appimage-builder.png"
	sed -e 's|^Exec=.*|Exec=$(PREFIX)/bin/podman-appimage-builder|' \
	    -e 's|^Icon=.*|Icon=podman-appimage-builder|' \
	    assets/podman-appimage-builder.desktop > "$(INSTALL_APPS)/podman-appimage-builder.desktop"
	chmod 644 "$(INSTALL_APPS)/podman-appimage-builder.desktop"
	@if command -v update-desktop-database >/dev/null 2>&1; then \
	    update-desktop-database "$(INSTALL_APPS)" 2>/dev/null || true; \
	fi
	@echo "Installed podman-appimage-builder to $(INSTALL_BIN)/podman-appimage-builder"

uninstall:
	rm -f "$(INSTALL_BIN)/podman-appimage-builder"
	rm -f "$(INSTALL_APPS)/podman-appimage-builder.desktop"
	rm -f "$(INSTALL_ICONS)/podman-appimage-builder.png"
	rm -rf "$(INSTALL_SHARE)/podman-appimage-builder"
	@if command -v update-desktop-database >/dev/null 2>&1; then \
	    update-desktop-database "$(INSTALL_APPS)" 2>/dev/null || true; \
	fi
	@echo "Uninstalled podman-appimage-builder from $(PREFIX)"

clean:
	rm -rf build/
