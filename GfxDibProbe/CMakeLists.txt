cmake_minimum_required(VERSION 3.27)
project(GfxDibProbe LANGUAGES C)
find_package(UnDOS CONFIG REQUIRED)

add_executable(dibprobe main.c)
target_link_libraries(dibprobe PRIVATE UnDOS::GUI)
