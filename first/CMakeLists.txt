# first 项目 CMake 构建配置 (x64 长模式内核, 与 build-mingw.ps1 参数链路一致)
# 用法:
#   CLion / 命令行使用 MinGW 工具链 (gcc/g++/nasm):
#     cmake -B build -G "MinGW Makefiles"
#   build-mingw.ps1 / tools/fsos.py 是官方完整构建 (含模块/镜像/ISO), CMake 仅用于 IDE 索引/编译/调试。

cmake_minimum_required(VERSION 3.20)
project(first_kernel C CXX ASM_NASM)

# 宿主平台注入: NASM 格式 / LD 模拟按平台切换 (Windows COFF/PE, macOS/Linux ELF)
include(${CMAKE_CURRENT_SOURCE_DIR}/detect_host.cmake)

# ============================================================
# 汇编器配置 (NASM, 格式随平台注入)
# ============================================================
set(CMAKE_ASM_NASM_OBJECT_FORMAT ${HOST_NASM_FMT})
set(CMAKE_ASM_NASM_FLAGS "-f ${HOST_NASM_FMT} ${HOST_NASM_DBG} ${HOST_ASM_DEFS}")
set(CMAKE_ASM_NASM_SOURCE_FILE_EXTENSIONS asm)

include_directories(
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/kernel/core
    ${CMAKE_CURRENT_SOURCE_DIR}/kernel/drivers
    ${CMAKE_CURRENT_SOURCE_DIR}/user
    ${CMAKE_CURRENT_SOURCE_DIR}/platform
    ${CMAKE_CURRENT_SOURCE_DIR}/mp_port
)

# ============================================================
# 编译器配置 (裸机 64 位内核, freestanding; 参数对齐 build-mingw.ps1)
# ============================================================
# 注意: 必须用单行字符串 (不能用多参数 set, 否则 CMake 存成 LIST,
# 拼接进 CMAKE_C_FLAGS 后分号会被原样传给 gcc 导致编译失败)。
set(KERNEL_COMMON_FLAGS "${HOST_MFLAG} -Os -ffreestanding -nostdlib -nostartfiles -fno-pie -fno-stack-protector -mgeneral-regs-only -mno-red-zone -fno-asynchronous-unwind-tables -ffunction-sections -fdata-sections -finput-charset=UTF-8 -fexec-charset=UTF-8 -Wall -Wextra")
set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} ${KERNEL_COMMON_FLAGS}")
set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} ${KERNEL_COMMON_FLAGS} -fno-rtti -fno-exceptions")

# ============================================================
# 链接器配置 (g++ 驱动带 libgcc, PE x86_64, 内核链接脚本; ld 模拟随平台注入)
# ============================================================
# 对齐正式构建的链接脚本和节回收; libgcc 在对象/运行时库之后链接。
set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -Wl,-m${HOST_LD_EMU} -T ${CMAKE_CURRENT_SOURCE_DIR}/linker.ld -nostdlib -Wl,--gc-sections -Wl,--allow-multiple-definition")

# ============================================================
# 源文件: 按真实目录扫描, 与 tools/kernel_build.py 的目录白名单保持一致
# (kernel/core + kernel/drivers + user + platform 各层 *.c/*.cpp + 三个 asm + mp 桩)
#
# 注意: platform/ 必须包含。user/sandbox_*.c 引用了只在 platform/ 中定义的符号
# (permission_check / platform_save_file / host_get_platform 等), 而 user/*.c 的
# glob 带 CONFIGURE_DEPENDS 会自动纳入新增的沙盒文件; 一旦 platform/ 缺席,
# IDE 构建就会以 undefined reference 失败 (kernel_build.py 侧一直包含该目录)。
# ============================================================
file(GLOB KERNEL_C_SRCS CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/kernel/core/*.c
    ${CMAKE_CURRENT_SOURCE_DIR}/kernel/drivers/*.c
    ${CMAKE_CURRENT_SOURCE_DIR}/user/*.c
    ${CMAKE_CURRENT_SOURCE_DIR}/platform/*.c)
file(GLOB KERNEL_CPP_SRCS CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/user/*.cpp)

# IDE 构建选项: 默认交付构建接入 MicroPython 运行时; 仅显式开启 FSOS_NO_PYTHON 时才链接桩。
# 注意: CMake 仅用于 IDE 索引/调试, 实际交付构建以 fsos.py / build-mingw.ps1 为准。
option(FSOS_NO_PYTHON "轻量桩构建: 不链接 MicroPython, 使用 mp_port/mp_stub.c" OFF)
if(FSOS_NO_PYTHON)
    list(APPEND KERNEL_C_SRCS ${CMAKE_CURRENT_SOURCE_DIR}/mp_port/mp_stub.c)
endif()

# 沙盒安全机制编译开关 (默认开启)
option(FSOS_SANDBOX_ENABLED "Enable sandbox security mechanism" ON)
if(FSOS_SANDBOX_ENABLED)
    add_compile_definitions(FSOS_SANDBOX_ENABLED=1)
else()
    add_compile_definitions(FSOS_SANDBOX_ENABLED=0)
endif()

add_executable(kernel
    ${CMAKE_CURRENT_SOURCE_DIR}/kernel/core/start.asm
    ${CMAKE_CURRENT_SOURCE_DIR}/kernel/core/idt_asm.asm
    ${CMAKE_CURRENT_SOURCE_DIR}/kernel/core/syscall_asm.asm
    ${KERNEL_C_SRCS}
    ${KERNEL_CPP_SRCS}
)

# IDE 产物放在自己的构建目录, 避免覆盖已打包镜像对应的 kernel.exe
set_target_properties(kernel PROPERTIES
    OUTPUT_NAME kernel
    SUFFIX ".exe"
    LINKER_LANGUAGE CXX
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/output"
)

# Reuse the authoritative MicroPython build, with a separate IDE build directory.
if(NOT FSOS_NO_PYTHON)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    set(FSOS_MP_BUILD "${CMAKE_CURRENT_BINARY_DIR}/micropython")
    add_custom_target(fsos_micropython
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/build_micropython.py"
                --build-dir "${FSOS_MP_BUILD}"
                --cc "${CMAKE_C_COMPILER}" --ar "${CMAKE_AR}"
        BYPRODUCTS "${FSOS_MP_BUILD}/libfsos.a"
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
        VERBATIM)
    add_dependencies(kernel fsos_micropython)
    target_link_libraries(kernel PRIVATE "${FSOS_MP_BUILD}/libfsos.a")
endif()
target_link_libraries(kernel PRIVATE gcc)
if(WIN32)
    target_link_options(kernel PRIVATE "-Wl,--image-base,0")
else()
    target_link_options(kernel PRIVATE -static -no-pie)
endif()
