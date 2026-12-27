cmake_minimum_required(VERSION 3.21)

project(Clipper2 LANGUAGES CXX)

# Third-party code, unmodified: see README.md.
add_library(Clipper2 STATIC
    src/clipper.engine.cpp
    src/clipper.offset.cpp
)
set_target_properties(Clipper2 PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON
    POSITION_INDEPENDENT_CODE ON
    AUTOMOC OFF
)
target_include_directories(Clipper2 SYSTEM PUBLIC $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
# Points carry a z, and crossings are reported: PcbCam counts them to bound an operation.
target_compile_definitions(Clipper2 PUBLIC USINGZ)
target_compile_options(Clipper2 PRIVATE $<IF:$<CXX_COMPILER_ID:MSVC>,/w,-w>)
