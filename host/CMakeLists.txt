cmake_minimum_required(VERSION 3.13)
project(msx_vdp_capture_host C)
set(CMAKE_C_STANDARD 11)
set(CORE ${CMAKE_CURRENT_LIST_DIR}/../core)

add_library(capcore STATIC
    ${CORE}/v9968.c ${CORE}/v9968_cmd.c ${CORE}/v9968_render.c ${CORE}/geo3d.c
    ${CORE}/v9990.c ${CORE}/v9990_cmd.c ${CORE}/v9990_render.c
    ${CORE}/snoop.c ${CORE}/capture.c ${CORE}/videnc.c ${CORE}/avi.c ${CORE}/png.c)
target_include_directories(capcore PUBLIC ${CORE})
target_compile_options(capcore PRIVATE -Wall -Wextra -Wno-unused-parameter -O2)

add_executable(replay replay.c)
target_link_libraries(replay capcore)
target_compile_options(replay PRIVATE -Wall -Wextra -O2)

add_executable(test_capture test_capture.c)
target_link_libraries(test_capture capcore m)
target_compile_options(test_capture PRIVATE -Wall -Wextra -O2)
