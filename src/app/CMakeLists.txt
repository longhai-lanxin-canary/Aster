# L5 应用外壳：仅在 Qt6 Widgets 可用时构建
# 核心库、格式引擎与 asterc 均不依赖 Qt，保证「离线是构建产物」与嵌入能力。

if(NOT ASTER_UI_ENABLED)
    message(STATUS "  -> 跳过 Qt6 桌面外壳（可用 -DASTER_BUILD_UI=ON 强制启用）")
    return()
endif()

find_package(Qt6 REQUIRED COMPONENTS Widgets)
qt_standard_project_setup()

qt_add_executable(aster_shell
    src/shell/main.cpp
    src/shell/writer_view.cpp
    src/shell/writer_window.cpp)

qt_add_resources(aster_shell "aster_shell_resources"
    PREFIX "/"
    FILES blank.docx)

target_link_libraries(aster_shell
    PRIVATE
        aster_base
        aster_font
        aster_layout
        aster_render
        aster_format
        aster_model
        aster_edit
        aster_platform
        Qt6::Widgets)

target_include_directories(aster_shell
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include)

set_target_properties(aster_shell PROPERTIES
    WIN32_EXECUTABLE ON
    MACOSX_BUNDLE ON)

aster_assert_offline(aster_shell)

if(ASTER_BUILD_TESTS)
    enable_testing()
    add_executable(aster_gui_writer_test
        ${CMAKE_SOURCE_DIR}/tests/gui/gui_writer_test.cpp
        src/shell/writer_view.cpp
        src/shell/writer_window.cpp)
    target_link_libraries(aster_gui_writer_test
        PRIVATE
            aster_base
            aster_font
            aster_layout
            aster_render
            aster_format
            aster_model
            aster_edit
            aster_platform
            Qt6::Widgets)
    qt_add_resources(aster_gui_writer_test "aster_test_resources"
        PREFIX "/"
        FILES blank.docx)
    target_include_directories(aster_gui_writer_test
        PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/shell)
    if(ASTER_FONT_HAS_FREETYPE)
        target_compile_definitions(aster_gui_writer_test PRIVATE ASTER_HAS_FREETYPE=1)
    endif()
    add_test(NAME aster_gui_writer_test
        COMMAND aster_gui_writer_test ${CMAKE_BINARY_DIR}/aster-gui-writer.docx)
    set_tests_properties(aster_gui_writer_test PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()
