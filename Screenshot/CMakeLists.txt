cmake_minimum_required(VERSION 3.27)
project(Screenshot LANGUAGES CXX)
find_package(UnDOS CONFIG REQUIRED)

add_executable(scrnshot main.cpp)
target_compile_features(scrnshot PRIVATE cxx_std_20)
target_compile_options(scrnshot PRIVATE -Os)
target_link_libraries(scrnshot PRIVATE UnDOS::Application)
