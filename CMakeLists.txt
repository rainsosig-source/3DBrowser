cmake_minimum_required(VERSION 3.20)
project(3DBrowser VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# vcpkg toolchain file (auto-detect)
if(DEFINED ENV{VCPKG_ROOT})
    set(CMAKE_TOOLCHAIN_FILE "$ENV{VCPKG_ROOT}/scripts/buildsystems/vcpkg.cmake" CACHE STRING "")
elseif(EXISTS "C:/vcpkg/scripts/buildsystems/vcpkg.cmake")
    set(CMAKE_TOOLCHAIN_FILE "C:/vcpkg/scripts/buildsystems/vcpkg.cmake" CACHE STRING "")
endif()

# CEF Configuration
set(CEF_ROOT "${CMAKE_SOURCE_DIR}/third_party/cef")
set(CEF_LIB_WRAPPER "${CEF_ROOT}/build/libcef_dll_wrapper/libcef_dll_wrapper.lib")

# Find packages
find_package(glfw3 CONFIG REQUIRED)
find_package(glad CONFIG REQUIRED)
find_package(glm CONFIG REQUIRED)
find_package(imgui CONFIG REQUIRED)

# Create executable
add_executable(${PROJECT_NAME}
    src/main.cpp
)

# Header directories
target_include_directories(${PROJECT_NAME} PRIVATE
    ${CMAKE_SOURCE_DIR}/include
    ${CEF_ROOT}
    ${CEF_ROOT}/include
)

# Link libraries
target_link_libraries(${PROJECT_NAME} PRIVATE
    glfw
    glad::glad
    glm::glm
    imgui::imgui
    opengl32
    ${CEF_LIB_WRAPPER}
    ${CEF_ROOT}/Release/libcef.lib
)

# MSVC specific settings
if(MSVC)
    set_property(TARGET ${PROJECT_NAME} PROPERTY
        MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL"
    )
    # Disable specific warnings for CEF
    target_compile_options(${PROJECT_NAME} PRIVATE /wd4100 /wd4127 /wd4996)
    # Add CEF preprocessor definitions
    target_compile_definitions(${PROJECT_NAME} PRIVATE
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        _WIN32
        UNICODE
        _UNICODE
    )
endif()

# Copy CEF binaries to output directory
add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CEF_ROOT}/Release"
        "$<TARGET_FILE_DIR:${PROJECT_NAME}>"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CEF_ROOT}/Resources"
        "$<TARGET_FILE_DIR:${PROJECT_NAME}>"
    COMMENT "Copying CEF binaries and resources..."
)
