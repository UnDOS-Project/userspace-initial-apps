cmake_minimum_required(VERSION 3.27)
project(Shell LANGUAGES CXX)
find_package(UnDOS CONFIG REQUIRED)

add_executable(sh main.cpp)
target_compile_features(sh PRIVATE cxx_std_20)
target_link_libraries(sh PRIVATE UnDOS::Application)
