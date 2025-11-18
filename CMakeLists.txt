cmake_minimum_required(VERSION 3.14)
project(ChangeLog)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(FetchContent)

# Fetch GLFW
set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
set(GLFW_INSTALL OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
    glfw
    GIT_REPOSITORY https://github.com/glfw/glfw
    GIT_TAG 3.3.8
)
FetchContent_MakeAvailable(glfw)

# Fetch ImGui
FetchContent_Declare(
    imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui
    GIT_TAG v1.90.4-docking
)
FetchContent_MakeAvailable(imgui)

# Make executable
add_executable(ChangeLog
    src/main.cpp
    src/GitDiffParser.cpp
    src/GitDiffParser.h
    src/FileTree.cpp
    src/FileTree.h
    src/UploadService.cpp
    src/UploadService.h
)

# Redirect ImGui include directories
target_include_directories(ChangeLog PRIVATE 
    ${imgui_SOURCE_DIR} 
    ${imgui_SOURCE_DIR}/backends
)

# Link libraries
if(WIN32)
    target_link_libraries(ChangeLog PRIVATE glfw opengl32 winhttp)
else()
    target_link_libraries(ChangeLog PRIVATE glfw)
endif()

# Add ImGui sources
target_sources(ChangeLog PRIVATE
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_demo.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_glfw.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_opengl3.cpp
)

