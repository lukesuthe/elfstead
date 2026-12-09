cmake_minimum_required(VERSION 3.16)
project(Kestrel VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

option(KESTREL_BUILD_DEMO "Build the playable demo" ON)
option(KESTREL_BUILD_TESTS "Build the headless unit tests" ON)
option(KESTREL_HEADLESS_ONLY "Build only the parts that need no window or GPU (math, ECS, physics, tests)" OFF)

if(MSVC)
  set(KESTREL_WARNINGS /W4)
else()
  set(KESTREL_WARNINGS -Wall -Wextra)
endif()

# ---- Core: math + ECS + physics. No graphics dependencies. -------------------
add_library(kestrel_core STATIC engine/src/Physics.cpp)
target_include_directories(kestrel_core PUBLIC engine/include)
target_compile_options(kestrel_core PRIVATE ${KESTREL_WARNINGS})

if(KESTREL_BUILD_TESTS)
  enable_testing()
  add_executable(kestrel_tests tests/tests.cpp)
  target_link_libraries(kestrel_tests PRIVATE kestrel_core)
  add_test(NAME kestrel_tests COMMAND kestrel_tests)
endif()

if(KESTREL_HEADLESS_ONLY)
  return()
endif()

# ---- GLFW (window/input): use an installed copy, otherwise download and build it.
find_package(glfw3 3.3 QUIET)
if(NOT glfw3_FOUND)
  include(FetchContent)
  set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
  set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
  set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
  set(GLFW_INSTALL OFF CACHE BOOL "" FORCE)
  set(GLFW_BUILD_WAYLAND OFF CACHE BOOL "" FORCE) # X11 only on Linux: fewer packages to install
  FetchContent_Declare(glfw
    GIT_REPOSITORY https://github.com/glfw/glfw.git
    GIT_TAG 3.4
    GIT_SHALLOW TRUE)
  FetchContent_MakeAvailable(glfw)
endif()

# ---- glad (OpenGL 3.3 core function loader), vendored. ------------------------
add_library(glad STATIC vendor/glad/src/glad.c)
target_include_directories(glad PUBLIC vendor/glad/include)
if(UNIX AND NOT APPLE)
  target_link_libraries(glad PUBLIC ${CMAKE_DL_LIBS})
endif()

# ---- The engine. ----------------------------------------------------------------
add_library(kestrel STATIC
  engine/src/Audio.cpp
  engine/src/Synth.cpp
  engine/src/Music.cpp
  engine/src/Mesh.cpp
  engine/src/Renderer.cpp
  engine/src/Shader.cpp
  engine/src/Texture.cpp
  engine/src/Window.cpp)
target_link_libraries(kestrel PUBLIC kestrel_core PRIVATE glad glfw)
target_include_directories(kestrel PRIVATE vendor/miniaudio)
if(UNIX)
  target_link_libraries(kestrel PRIVATE ${CMAKE_DL_LIBS} pthread m)
endif()
# miniaudio is third-party: don't hold it to the engine's warning level.
set_source_files_properties(engine/src/Audio.cpp PROPERTIES COMPILE_OPTIONS "$<IF:$<CXX_COMPILER_ID:MSVC>,/W0,-w>")
target_compile_options(kestrel PRIVATE ${KESTREL_WARNINGS})
if(WIN32)
  target_compile_definitions(kestrel PRIVATE NOMINMAX _CRT_SECURE_NO_WARNINGS)
endif()

if(KESTREL_BUILD_DEMO)
  add_executable(kestrel_demo demo/main.cpp)
  target_link_libraries(kestrel_demo PRIVATE kestrel)
  target_compile_options(kestrel_demo PRIVATE ${KESTREL_WARNINGS})
  if(MSVC)
    set_property(DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR} PROPERTY VS_STARTUP_PROJECT kestrel_demo)
  endif()
endif()
