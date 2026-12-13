cmake_minimum_required(VERSION 3.22)
project(coldlyrics LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

include(FetchContent)
FetchContent_Declare(
  preloader
  GIT_REPOSITORY https://github.com/LiteLDev/preloader-android.git
  # MUST match the preloader that LeviLauncher bundles (its submodule pin for
  # v1.7.2 and v1.7.3). ModuleInfo changed layout after tag 0.2.2; building
  # against a different commit makes registerModule() crash in the launcher.
  GIT_TAG cc08b40a31471d3e2dedb267f5f17b28da2b0604
)
FetchContent_MakeAvailable(preloader)

# The preloader already pulls in nlohmann_json (privately). Reuse that target if
# it is visible, otherwise fetch our own copy.
if(NOT TARGET nlohmann_json)
  FetchContent_Declare(
    nlohmann_json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG v3.11.3
    GIT_SHALLOW TRUE
  )
  FetchContent_MakeAvailable(nlohmann_json)
endif()

add_library(coldlyrics SHARED
  src/main.cpp
  src/Common.cpp
  src/Lrc.cpp
  src/Net.cpp
  src/Audio.cpp
  src/Store.cpp
  src/Provider.cpp
  src/Engine.cpp
  src/Render.cpp
)
target_include_directories(coldlyrics PRIVATE src)

find_library(ANDROID_LOG_LIBRARY log REQUIRED)
target_link_libraries(coldlyrics PRIVATE preloader nlohmann_json ${ANDROID_LOG_LIBRARY})

# Small and fast: optimise for size, drop unused code.
target_compile_options(coldlyrics PRIVATE
  -Wall -Wextra -Wpedantic
  -fvisibility=hidden -fvisibility-inlines-hidden
  -ffunction-sections -fdata-sections
  $<$<CONFIG:Release>:-Os>
)
target_link_options(coldlyrics PRIVATE -Wl,--gc-sections -Wl,--exclude-libs,ALL)
set_target_properties(coldlyrics PROPERTIES OUTPUT_NAME "coldlyrics")
