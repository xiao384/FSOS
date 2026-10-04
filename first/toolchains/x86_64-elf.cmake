# Configure before project(): cmake -S . -B build/elf
#   -DCMAKE_TOOLCHAIN_FILE=first/toolchains/x86_64-elf.cmake
set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_SYSTEM_PROCESSOR x86_64)
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
find_program(FSOS_CROSS_CC x86_64-elf-gcc REQUIRED)
find_program(FSOS_CROSS_CXX x86_64-elf-g++ REQUIRED)
find_program(FSOS_CROSS_AR x86_64-elf-ar REQUIRED)
set(CMAKE_C_COMPILER "${FSOS_CROSS_CC}")
set(CMAKE_CXX_COMPILER "${FSOS_CROSS_CXX}")
set(CMAKE_AR "${FSOS_CROSS_AR}")
