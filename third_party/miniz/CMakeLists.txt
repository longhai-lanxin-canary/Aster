# Vendored miniz 2.2.0 (MIT) — 零外部依赖、跨平台、纯内存 ZIP 读写
# 第三方代码不套用 Aster 的严格警告与 -Werror

add_library(aster_miniz STATIC
    miniz.c
    miniz_tdef.c
    miniz_tinfl.c
    miniz_zip.c)

target_include_directories(aster_miniz
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}>
        $<INSTALL_INTERFACE:include>)

target_compile_definitions(aster_miniz PRIVATE MINIZ_NO_STDIO)
set_target_properties(aster_miniz PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED ON)
