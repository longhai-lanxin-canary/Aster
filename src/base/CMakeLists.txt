add_library(aster_base STATIC
    src/logging.cpp
    src/sha256.cpp
    src/storage.cpp)

target_include_directories(aster_base
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>)

target_link_libraries(aster_base PUBLIC aster_compile_options)
aster_assert_offline(aster_base)
