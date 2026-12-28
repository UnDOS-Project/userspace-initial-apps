cmake_minimum_required(VERSION 3.27)
project(Agetty LANGUAGES CXX)
find_package(UnDOS CONFIG REQUIRED)

add_executable(agetty main.cpp)
target_compile_features(agetty PRIVATE cxx_std_20)
target_link_libraries(agetty PRIVATE UnDOS::Application)
