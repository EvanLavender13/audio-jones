cmake_minimum_required(VERSION 3.20)
project(AudioJones LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

include(FetchContent)

# Fetch raylib with OpenGL 4.3 for compute shader support
set(OPENGL_VERSION "4.3" CACHE STRING "OpenGL version for raylib")
fetchcontent_declare(
    raylib
    GIT_REPOSITORY https://github.com/raysan5/raylib.git
    GIT_TAG 5.5
)
fetchcontent_makeavailable(raylib)
target_compile_options(raylib PRIVATE -w)

# Fetch Dear ImGui (docking branch for dockable windows)
fetchcontent_declare(
    imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG docking
    EXCLUDE_FROM_ALL
)
fetchcontent_makeavailable(imgui)

# Fetch rlImGui (Dear ImGui + raylib integration)
fetchcontent_declare(
    rlimgui
    GIT_REPOSITORY https://github.com/raylib-extras/rlImGui.git
    GIT_TAG main
    EXCLUDE_FROM_ALL
)
fetchcontent_makeavailable(rlimgui)

# Build rlImGui as a static library (no native CMake support)
add_library(rlImGui STATIC
    ${rlimgui_SOURCE_DIR}/rlImGui.cpp
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_demo.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
)
target_include_directories(rlImGui PUBLIC
    ${imgui_SOURCE_DIR}
    ${rlimgui_SOURCE_DIR}
)
target_link_libraries(rlImGui PUBLIC raylib)
target_compile_options(rlImGui PRIVATE -w)

# Fetch nlohmann/json for preset serialization
fetchcontent_declare(
    nlohmann_json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG v3.11.3
)
fetchcontent_makeavailable(nlohmann_json)

# Fetch miniaudio (header-only)
fetchcontent_declare(
    miniaudio
    GIT_REPOSITORY https://github.com/mackron/miniaudio.git
    GIT_TAG 0.11.21
)
fetchcontent_makeavailable(miniaudio)

# Fetch kiss_fft for beat detection
fetchcontent_declare(
    kissfft
    GIT_REPOSITORY https://github.com/mborgerding/kissfft.git
    GIT_TAG 131.1.0
)
set(KISSFFT_PKGCONFIG OFF CACHE BOOL "" FORCE)
set(KISSFFT_STATIC ON CACHE BOOL "" FORCE)
set(KISSFFT_TEST OFF CACHE BOOL "" FORCE)
set(KISSFFT_TOOLS OFF CACHE BOOL "" FORCE)
fetchcontent_makeavailable(kissfft)

# Source file groups by domain (auto-discovered)
file(GLOB AUDIO_SOURCES      CONFIGURE_DEPENDS "src/audio/*.cpp")
file(GLOB ANALYSIS_SOURCES   CONFIGURE_DEPENDS "src/analysis/*.cpp")
file(GLOB AUTOMATION_SOURCES CONFIGURE_DEPENDS "src/automation/*.cpp")
file(GLOB RENDER_SOURCES     CONFIGURE_DEPENDS "src/render/*.cpp")
file(GLOB CONFIG_SOURCES     CONFIGURE_DEPENDS "src/config/*.cpp")
file(GLOB SIMULATION_SOURCES CONFIGURE_DEPENDS "src/simulation/*.cpp")
file(GLOB IMGUI_UI_SOURCES   CONFIGURE_DEPENDS "src/ui/*.cpp")
file(GLOB EFFECTS_SOURCES    CONFIGURE_DEPENDS "src/effects/*.cpp")
file(GLOB OUTPUT_SOURCES     CONFIGURE_DEPENDS "src/output/*.cpp")

# Main executable
add_executable(AudioJones
    src/main.cpp
    ${AUDIO_SOURCES}
    ${ANALYSIS_SOURCES}
    ${AUTOMATION_SOURCES}
    ${RENDER_SOURCES}
    ${SIMULATION_SOURCES}
    ${CONFIG_SOURCES}
    ${IMGUI_UI_SOURCES}
    ${EFFECTS_SOURCES}
    ${OUTPUT_SOURCES}
)
target_link_libraries(AudioJones PRIVATE raylib rlImGui nlohmann_json::nlohmann_json kissfft ws2_32)

# Include src/ for domain-based includes (e.g., #include "audio/audio.h")
target_include_directories(AudioJones PRIVATE ${CMAKE_SOURCE_DIR}/src)

# Header-only libs (SYSTEM suppresses warnings from external headers)
target_include_directories(AudioJones SYSTEM PRIVATE
    ${miniaudio_SOURCE_DIR}
)
