include( CheckCXXCompilerFlag )

file( GLOB_RECURSE BUBBLE_TEST_SOURCES CONFIGURE_DEPENDS *.cpp )
# The web has no editor and no network to test, nor the guides' files.
if( EMSCRIPTEN )
    list( FILTER BUBBLE_TEST_SOURCES EXCLUDE REGEX "/tests/(editor/|network/|import/docs_test)" )
endif()

add_executable( bubble_tests ${BUBBLE_TEST_SOURCES} )
target_link_libraries( bubble_tests PRIVATE bubble_engine bubble_import bubble_editing doctest luau luau_analysis
                                           wgsl_reflect )
if( NOT EMSCRIPTEN )
    target_link_libraries( bubble_tests PRIVATE bubble_editor imguizmo )
endif()
# The platform's tests push SDL's own events.
target_link_libraries( bubble_tests PRIVATE SDL3::SDL3-static )
# Folders follow the engine's: core/, scripts/, scripts/lua/; deps/ checks
# the vendored libraries. Shared helpers are included from the tests' root.
target_include_directories( bubble_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} )
# The pictures the renderer's tests are checked against, and where one that
# fails is written: render/reference_image.hpp.
target_compile_definitions( bubble_tests PRIVATE BUBBLE_TEST_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
                                                 BUBBLE_TEST_BINARY_DIR="${CMAKE_CURRENT_BINARY_DIR}" )
target_link_libraries( bubble_tests PRIVATE stb_image )
bubble_executable( bubble_tests )

# doctest's TEST_CASE names its functions with __COUNTER__, which clang 22
# calls a C2y extension under -Wpedantic. Older clang has no such warning.
check_cxx_compiler_flag( -Wno-c2y-extensions BUBBLE_HAS_C2Y_WARNING )
if( BUBBLE_HAS_C2Y_WARNING )
    target_compile_options( bubble_tests PRIVATE -Wno-c2y-extensions )
endif()

add_test( NAME bubble_tests COMMAND bubble_tests )
