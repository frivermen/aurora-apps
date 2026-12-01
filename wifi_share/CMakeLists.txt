cmake_minimum_required(VERSION 3.10)

set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR arm)

set(TOOLCHAIN_ROOT "$ENV{HOME}/onyx/imx508-toolchain")
set(GCC_BIN_DIR "${TOOLCHAIN_ROOT}/opt/freescale/usr/local/gcc-4.4.4-glibc-2.11.1-multilib-1.0/arm-fsl-linux-gnueabi/bin")
set(SDK_DIR "${TOOLCHAIN_ROOT}/opt/onyx/arm")

set(CMAKE_C_COMPILER "${GCC_BIN_DIR}/arm-fsl-linux-gnueabi-gcc")
set(CMAKE_CXX_COMPILER "${GCC_BIN_DIR}/arm-fsl-linux-gnueabi-g++")

set(CMAKE_FIND_ROOT_PATH "${SDK_DIR}")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)

project(wifi_share CXX)

set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -O2 -Wall -Wextra")

include_directories("${SDK_DIR}/include" "${SDK_DIR}/include/freetype2" "${CMAKE_CURRENT_SOURCE_DIR}/src")
link_directories("${SDK_DIR}/lib")
set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -Wl,-rpath-link,${SDK_DIR}/lib")

add_executable(wifi_share
    src/main.cpp
    src/epd.cpp
    src/font.cpp
    src/qr.cpp
    src/wifi.cpp
    src/httpd.cpp
)
target_link_libraries(wifi_share freetype z rt)

set(BOOX_IP "192.168.11.137" CACHE STRING "IP address of Onyx Boox")
set(BOOX_REMOTE_DIR "/media/sd/progs/wifi_share")

add_custom_target(push
    DEPENDS wifi_share
    COMMAND sh -c "(echo 'mkdir -p \"${BOOX_REMOTE_DIR}\"; exit'; sleep 0.3) | nc -w 2 ${BOOX_IP} 2323 >/dev/null"
    COMMAND sh -c "(printf '${BOOX_REMOTE_DIR}/.wifi_share.new\\n'; cat $<TARGET_FILE:wifi_share>) | nc -w 2 ${BOOX_IP} 2324"
    COMMAND sh -c "(printf '${BOOX_REMOTE_DIR}/wifi_share.oar\\n'; cat ${CMAKE_CURRENT_SOURCE_DIR}/wifi_share.oar) | nc -w 2 ${BOOX_IP} 2324"
    COMMAND sh -c "(echo 'mv -f \"${BOOX_REMOTE_DIR}/.wifi_share.new\" \"${BOOX_REMOTE_DIR}/.wifi_share\" && chmod +x \"${BOOX_REMOTE_DIR}/.wifi_share\" && sync; exit'; sleep 0.3) | nc -w 2 ${BOOX_IP} 2323 >/dev/null"
    COMMAND ${CMAKE_COMMAND} -E echo "Pushed .wifi_share & wifi_share.oar to ${BOOX_IP}:${BOOX_REMOTE_DIR}"
    VERBATIM
)
