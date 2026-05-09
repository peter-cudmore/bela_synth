cmake_minimum_required(VERSION 3.10)
project(bass_synth)

enable_testing()
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

#add_compile_definitions(XENOMAI_MAJOR 3)
#add_compile_definitions(XENOMAI_SKIN_posix)


set(BASS_SYNTH_RUNTIME_SOURCE src/runtime.cpp)

file(GLOB SOURCES
        src/kernel/*
)

add_executable(bass_synth
        ${SOURCES}
        src/main.cpp
        src/config.cpp
        ${BASS_SYNTH_RUNTIME_SOURCE}
        src/patch.cpp
        src/patch_bank.cpp
        src/patch_json.cpp
        src/posix_ipc.cpp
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

link_directories(
    ${CMAKE_SOURCE_DIR}/tools/shm_writer/link_shims
    ${SYSROOT}/usr/xenomai/lib
    ${BELA_ROOT}/lib
)



set_target_properties(bass_synth
    PROPERTIES POSITION_INDEPENDENT_CODE ON
)

target_compile_definitions(bass_synth
        PRIVATE
)

target_link_libraries(bass_synth
        bela
        belaextra
        mathneon
        rt
        ${CMAKE_SOURCE_DIR}/tools/shm_writer/link_shims/libdl.so
)



add_executable(mono_glide_test
        tests/mono_glide_test.cpp
        src/kernel/glide.cpp
)

target_include_directories(mono_glide_test
        PUBLIC
        include
        src
        src/kernel
)

add_test(NAME mono_glide_test COMMAND mono_glide_test)


add_executable(patch_json_test
        tests/patch_json_test.cpp
        src/patch_json.cpp
        external/cjson/cJSON.c
        )

target_include_directories(patch_json_test
        PUBLIC
        include
        src
        src/kernel
        external/cjson
        x86_mock
        reference/Bela
        )

add_test(NAME patch_json_test COMMAND patch_json_test)

add_executable(mod_matrix_test
        tests/mod_matrix_test.cpp
        src/kernel/synth.cpp
        src/kernel/osc.cpp
        src/kernel/adsr.cpp
        src/kernel/glide.cpp
        src/kernel/lfo.cpp
        src/kernel/svf.cpp
        src/kernel/fx.cpp
        )

target_include_directories(mod_matrix_test
        PUBLIC
        include
        src
        src/kernel
        x86_mock
        reference/Bela
        )

target_compile_definitions(mod_matrix_test PRIVATE _USE_MATH_DEFINES)

add_test(NAME mod_matrix_test COMMAND mod_matrix_test)

add_executable(shm_abi_test
        tests/shm_abi_test.cpp
        )

target_include_directories(shm_abi_test
        PUBLIC
        include
        )

add_test(NAME shm_abi_test COMMAND shm_abi_test)

add_executable(shared_state_test
        tests/shared_state_test.cpp
        src/patch_bank.cpp
        src/config.cpp
        src/posix_ipc.cpp
        external/cjson/cJSON.c
        )

target_include_directories(shared_state_test
        PUBLIC
        include
        src
        external/cjson
        )

target_link_libraries(shared_state_test
        rt
        ${CMAKE_SOURCE_DIR}/tools/shm_writer/link_shims/libdl.so
        )

add_test(NAME shared_state_test COMMAND shared_state_test)