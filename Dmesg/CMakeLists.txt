cmake_minimum_required(VERSION 3.27)
project(Dmesg LANGUAGES CXX)
find_package(UnDOS CONFIG REQUIRED)

add_executable(dmesg main.cpp)
target_compile_features(dmesg PRIVATE cxx_std_20)
target_link_libraries(dmesg PRIVATE UnDOS::Application)
