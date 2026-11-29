cmake_minimum_required(VERSION 3.20)
project(Backrooms LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_C_STANDARD 11)

# Resolve GLFW source dir: prefer value from build.py, else auto-detect near project.
if(NOT DEFINED GLFW_SRC_DIR OR GLFW_SRC_DIR STREQUAL "")
    file(GLOB _glfw_cmake
        "${CMAKE_CURRENT_SOURCE_DIR}/../glfw-3.4/glfw-3.4/CMakeLists.txt"
        "${CMAKE_CURRENT_SOURCE_DIR}/../prepare/glfw-3.4/glfw-3.4/CMakeLists.txt"
        "${CMAKE_CURRENT_SOURCE_DIR}/../上机准备/glfw-3.4/glfw-3.4/CMakeLists.txt")
    if(_glfw_cmake)
        list(GET _glfw_cmake 0 _first)
        get_filename_component(GLFW_SRC_DIR "${_first}" DIRECTORY)
    endif()
endif()
if(NOT GLFW_SRC_DIR OR NOT EXISTS "${GLFW_SRC_DIR}/CMakeLists.txt")
    message(FATAL_ERROR "GLFW source not found. Pass -DGLFW_SRC_DIR=<path>")
endif()
message(STATUS "GLFW_SRC_DIR = ${GLFW_SRC_DIR}")

set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(GLFW_INSTALL OFF CACHE BOOL "" FORCE)
add_subdirectory("${GLFW_SRC_DIR}" "${CMAKE_BINARY_DIR}/glfw")

add_executable(Backrooms
    main.cpp
    "${CMAKE_CURRENT_SOURCE_DIR}/src/glad.c"
)

target_include_directories(Backrooms PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
)

target_link_libraries(Backrooms PRIVATE glfw)

# Copy shaders next to the exe so runtime disk loading always works.
add_custom_command(TARGET Backrooms POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:Backrooms>/shaders"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "$<TARGET_FILE_DIR:Backrooms>/shaders"
)
