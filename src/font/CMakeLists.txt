add_library(aster_font STATIC
    src/font_stack.cpp)

target_include_directories(aster_font
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>)

target_link_libraries(aster_font PUBLIC aster_base aster_compile_options)

# 统一字体栈真实后端：FreeType + HarfBuzz + ICU（零网络、三平台同源）。
# 依赖缺失时回退 StubFontStack，保证核心库在任何平台都能构建。
include(FindPkgConfig)
pkg_check_modules(ASTER_FONT_LIBS QUIET freetype2 harfbuzz icu-uc)
if(ASTER_FONT_LIBS_FOUND)
    set(ASTER_FONT_HAS_FREETYPE TRUE CACHE INTERNAL "True FreeType/HarfBuzz/ICU font stack available")
    target_sources(aster_font PRIVATE src/font_stack_freetype.cpp)
    target_compile_definitions(aster_font PRIVATE ASTER_HAS_FREETYPE=1)
    target_include_directories(aster_font PRIVATE ${ASTER_FONT_LIBS_INCLUDE_DIRS})
    target_link_libraries(aster_font PRIVATE ${ASTER_FONT_LIBS_LIBRARIES})
    target_link_directories(aster_font PRIVATE ${ASTER_FONT_LIBS_LIBRARY_DIRS})
    message(STATUS "  -> 统一字体栈: FreeType + HarfBuzz + ICU (${ASTER_FONT_LIBS_VERSION})")
else()
    message(STATUS "  -> 统一字体栈: stub (FreeType/HarfBuzz/ICU 未安装)")
endif()

aster_assert_offline(aster_font)
