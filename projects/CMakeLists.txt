add_subdirectory( engine )
add_subdirectory( import )
add_subdirectory( editing )
# The desktop's alone: a browser runs what the editor makes.
if( NOT EMSCRIPTEN )
    add_subdirectory( editor )
endif()
add_subdirectory( demo )
add_subdirectory( game )
add_subdirectory( runner )

if( BUBBLE_BUILD_TESTS )
    add_subdirectory( tests )
endif()
