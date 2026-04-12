cmake_minimum_required(VERSION 3.10)
project(bass_synth)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

#add_compile_definitions(XENOMAI_MAJOR 3)
#add_compile_definitions(XENOMAI_SKIN_posix)


file(GLOB SOURCES
        src/kernel/*
)

add_executable(bass_synth
        ${SOURCES}
        src/main.cpp
        src/config.cpp
        src/coordinator.cpp
        src/server.cpp
        src/patch.cpp
        src/patch_bank.cpp
        src/patch_json.cpp
        src/midi_io.cpp
        external/cjson/cJSON.c
)

target_include_directories(bass_synth
        PUBLIC
        include
        external/cjson
        external/include
)
set(INCLUDE_DIRECTORIES
        ${SYSROOT}/usr/include
        ${SYSROOT}/root/Bela/include
        ${SYSROOT}/root/Bela
)



set_target_properties(bass_synth
    PROPERTIES POSITION_INDEPENDENT_CODE ON
)

target_compile_definitions(bass_synth PRIVATE CPPHTTPLIB_NO_EXCEPTIONS)

target_link_libraries(bass_synth
        bela
        belaextra
        mathneon
)


