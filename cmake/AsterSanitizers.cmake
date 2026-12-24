# ASan / UBSan 选项（仅 GCC / Clang Debug 构建）

include_guard(GLOBAL)

if(NOT CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    message(WARNING "AsterSanitizers: 当前编译器不支持 Sanitizer，已忽略")
    return()
endif()

add_library(aster_sanitizers INTERFACE)
target_compile_options(aster_sanitizers INTERFACE
    -fsanitize=address,undefined
    -fno-omit-frame-pointer)
target_link_options(aster_sanitizers INTERFACE
    -fsanitize=address,undefined)
