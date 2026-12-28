cmake_minimum_required(VERSION 3.27)
project(Krecv LANGUAGES C CXX)
find_package(UnDOS CONFIG REQUIRED)

add_executable(krecv main.cpp kermit.cpp ek18/kermit.c)
set_source_files_properties(ek18/kermit.c PROPERTIES COMPILE_DEFINITIONS "kermit=ek_kermit")
target_compile_definitions(krecv PRIVATE RECVONLY NO_LP NO_AT NO_SSW NO_SCAN NO_CRC NODEBUG STATIC=static FN_MAX=256 OBUFLEN=256)
target_compile_features(krecv PRIVATE cxx_std_20)
target_link_libraries(krecv PRIVATE UnDOS::Application)
add_custom_command(TARGET krecv POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/ek18/COPYING" "$<TARGET_FILE_DIR:krecv>/ek18.txt")
