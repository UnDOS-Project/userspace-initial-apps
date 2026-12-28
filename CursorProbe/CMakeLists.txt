cmake_minimum_required(VERSION 3.27)
project(CursorProbe LANGUAGES C)
find_package(UnDOS CONFIG REQUIRED)

add_executable(cursprob main.c)
target_link_libraries(cursprob PRIVATE UnDOS::GUI)
