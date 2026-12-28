cmake_minimum_required(VERSION 3.27)
project(AudioTest LANGUAGES C)
find_package(UnDOS CONFIG REQUIRED)

add_executable(audtest main.c)
target_compile_features(audtest PRIVATE c_std_11)
target_link_libraries(audtest PRIVATE UnDOS::Audio)
