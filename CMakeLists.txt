cmake_minimum_required(VERSION 3.16)
project(Elfstead LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

# The Kestrel engine source is in kestrel/; build it as part of this project (without its demo/tests).
set(KESTREL_DIR "${CMAKE_CURRENT_SOURCE_DIR}/kestrel" CACHE PATH "Path to the Kestrel engine")
set(KESTREL_BUILD_DEMO OFF CACHE BOOL "" FORCE)
set(KESTREL_BUILD_TESTS OFF CACHE BOOL "" FORCE)
add_subdirectory(${KESTREL_DIR} kestrel)

add_executable(elfstead
  src/main.cpp
  src/World.cpp
  src/Atlas.cpp
  src/Items.cpp
  src/Sound.cpp
  src/Animals.cpp)
target_link_libraries(elfstead PRIVATE kestrel)
if(MSVC)
  target_compile_options(elfstead PRIVATE /W4 /wd4244 /wd4267)
  target_compile_definitions(elfstead PRIVATE NOMINMAX _CRT_SECURE_NO_WARNINGS)
  set_property(DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR} PROPERTY VS_STARTUP_PROJECT elfstead)
else()
  target_compile_options(elfstead PRIVATE -Wall -Wextra)
endif()
# Put the exe in build/ so it finds ../assets.
set_target_properties(elfstead PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
