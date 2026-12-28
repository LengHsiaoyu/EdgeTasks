# 交叉编译 Windows x64: zig 0.17 (clang + lld + mingw-w64 头/库)
# 用法: cmake -S . -B out/win -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain-zig-x64-windows.cmake
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR x86_64)

set(ZIG $ENV{ZIG} CACHE FILEPATH "zig binary")
if(NOT ZIG)
  set(ZIG zig)
endif()

set(CMAKE_C_COMPILER ${ZIG} cc)
set(CMAKE_CXX_COMPILER ${ZIG} c++)
set(CMAKE_C_COMPILER_TARGET x86_64-windows-gnu)
set(CMAKE_CXX_COMPILER_TARGET x86_64-windows-gnu)

set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)

# zig cc 不接受 -Wl,-subsystem; GUI 子系统由 tools/pe_set_gui.py 在链接后改写 PE 头。
# -municode 只给 GUI 目标使用 (放全局会让 main() 测试链接报 undefined wWinMain)。
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
