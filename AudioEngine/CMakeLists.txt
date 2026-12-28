cmake_minimum_required(VERSION 3.27)
project(AudioEngine LANGUAGES CXX)
find_package(UnDOS CONFIG REQUIRED)

add_executable(audioen main.cpp sessions.cpp mixer.cpp)
target_compile_features(audioen PRIVATE cxx_std_20)
target_link_libraries(audioen PRIVATE UnDOS::Application)
