cmake_minimum_required(VERSION 3.27)
project(Init LANGUAGES CXX)
find_package(UnDOS CONFIG REQUIRED)
set(UNDOS_FONTLOADER_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../Fontloader" CACHE PATH
    "Local Fontloader headers; downloaded when absent")
if(NOT EXISTS "${UNDOS_FONTLOADER_SOURCE_DIR}/font_load_result.hpp")
    include(FetchContent)
    include(cmake/DependenciesLock.cmake)
    FetchContent_Declare(undos_fontloader
        URL "https://github.com/${UNDOS_APPS_REPOSITORY}/archive/${UNDOS_APPS_REVISION}.tar.gz"
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE TLS_VERIFY TRUE SOURCE_SUBDIR _download_only)
    FetchContent_MakeAvailable(undos_fontloader)
    set(UNDOS_FONTLOADER_SOURCE_DIR "${undos_fontloader_SOURCE_DIR}/Fontloader")
endif()

add_library(initlib SHARED shared_message.cpp)
target_link_libraries(initlib PRIVATE UnDOS::Shared)

add_executable(init main.cpp)
target_compile_features(init PRIVATE cxx_std_20)
target_include_directories(init PRIVATE "${UNDOS_FONTLOADER_SOURCE_DIR}")
target_link_libraries(init PRIVATE initlib UnDOS::Application)
