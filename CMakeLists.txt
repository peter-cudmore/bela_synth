cmake_minimum_required(VERSION 3.7)
project(bass_synth)

file(GLOB SOURCES
        src/kernel/*
)

add_executable(bass_synth
        ${SOURCES}
        src/main.cpp
        src/config.cpp
        src/server.cpp
        src/patch.cpp
        src/patch_bank.cpp
        src/patch_json.cpp
        src/midi_io.cpp
        src/message_dispatch.cpp
        external/cjson/cJSON.c
)

target_include_directories(bass_synth
        PUBLIC
        include
        external/include
        external/cjson
)


set_target_properties(bass_synth
    PROPERTIES POSITION_INDEPENDENT_CODE ON
)

target_compile_definitions(bass_synth PRIVATE CPPHTTPLIB_NO_EXCEPTIONS)

target_link_libraries(bass_synth
        bela
        belaextra
        rt
        pthread
)


