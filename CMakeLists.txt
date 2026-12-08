cmake_minimum_required(VERSION 3.22)
project(coldlyrics LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

include(FetchContent)
FetchContent_Declare(
  preloader
  GIT_REPOSITORY https://github.com/LiteLDev/preloader-android.git
  # Upstream release tag is "0.2.2" (without a leading "v").
  GIT_TAG 0.2.2
  GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(preloader)

add_library(coldlyrics SHARED src/main.cpp)
# main.cpp uses __android_log_print from Android's system log library.
find_library(ANDROID_LOG_LIBRARY log REQUIRED)
target_link_libraries(coldlyrics PRIVATE preloader ${ANDROID_LOG_LIBRARY})
target_compile_options(coldlyrics PRIVATE -Wall -Wextra -Wpedantic -fvisibility=hidden)
set_target_properties(coldlyrics PROPERTIES OUTPUT_NAME "coldlyrics")
