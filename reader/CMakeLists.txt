cmake_minimum_required(VERSION 3.10)

set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR arm)

set(TOOLCHAIN_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../imx508-toolchain")
set(GCC_BIN_DIR "${TOOLCHAIN_ROOT}/opt/freescale/usr/local/gcc-4.4.4-glibc-2.11.1-multilib-1.0/arm-fsl-linux-gnueabi/bin")
set(SDK_DIR "${TOOLCHAIN_ROOT}/opt/onyx/arm")

set(CMAKE_C_COMPILER "${GCC_BIN_DIR}/arm-fsl-linux-gnueabi-gcc")
set(CMAKE_CXX_COMPILER "${GCC_BIN_DIR}/arm-fsl-linux-gnueabi-g++")

set(CMAKE_FIND_ROOT_PATH "${SDK_DIR}")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)

project(fast_reader CXX)

set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -O3 -Wall -Wextra")

include_directories("${SDK_DIR}/include" "${SDK_DIR}/include/freetype2" "${CMAKE_CURRENT_SOURCE_DIR}/src")
link_directories("${SDK_DIR}/lib")
set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -Wl,-rpath-link,${SDK_DIR}/lib")

add_executable(fast_reader
    src/main.cpp
    src/epd.cpp
    src/font.cpp
    src/fb2.cpp
    src/ui.cpp
    src/power.cpp
)
target_link_libraries(fast_reader freetype expat jpeg png12 z rt)

set(BOOX_IP "192.168.50.22" CACHE STRING "IP address of Onyx Boox")
set(BOOX_REMOTE_DIR "/media/sd/progs/reader")

add_custom_target(push
    DEPENDS fast_reader
    COMMAND python3 -c "import socket, time; s=socket.create_connection(('${BOOX_IP}', 2323), 3); s.sendall(b'killall -9 fast_reader .fast_reader 2>/dev/null; mkdir -p \"${BOOX_REMOTE_DIR}\"; exit\\n'); time.sleep(0.3); s.close()"
    COMMAND python3 -c "import socket; s=socket.create_connection(('${BOOX_IP}', 2324), 5); s.sendall(b'${BOOX_REMOTE_DIR}/.fast_reader\\n' + open('$<TARGET_FILE:fast_reader>', 'rb').read()); s.shutdown(socket.SHUT_WR); s.recv(16); s.close()"
    COMMAND python3 -c "import socket; s=socket.create_connection(('${BOOX_IP}', 2324), 5); s.sendall(b'${BOOX_REMOTE_DIR}/fast_reader.oar\\n' + open('${CMAKE_CURRENT_SOURCE_DIR}/fast_reader.oar', 'rb').read()); s.shutdown(socket.SHUT_WR); s.recv(16); s.close()"
    COMMAND python3 -c "import socket, time; s=socket.create_connection(('${BOOX_IP}', 2323), 3); s.sendall(b'chmod +x \"${BOOX_REMOTE_DIR}/.fast_reader\" \"${BOOX_REMOTE_DIR}/fast_reader.oar\" && sync; exit\\n'); time.sleep(0.3); s.close()"
    COMMAND ${CMAKE_COMMAND} -E echo "Pushed .fast_reader & fast_reader.oar to ${BOOX_IP}:${BOOX_REMOTE_DIR}"
    VERBATIM
)
