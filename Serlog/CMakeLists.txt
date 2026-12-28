cmake_minimum_required(VERSION 3.27)
project(Serlog LANGUAGES CXX)
find_package(UnDOS CONFIG REQUIRED)

add_executable(serlog main.cpp)
target_compile_features(serlog PRIVATE cxx_std_20)
target_link_libraries(serlog PRIVATE UnDOS::Application)
