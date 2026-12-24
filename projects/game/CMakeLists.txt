# bubble_game: what a built game's executable is, under the game's name - the
# engine alone, playing the game.pak beside it (bubble/import/game_build.hpp).
if( NOT EMSCRIPTEN )
    add_executable( bubble_game main.cpp )
    target_link_libraries( bubble_game PRIVATE bubble_engine )
    bubble_executable( bubble_game )
    # A game opens no console; main stays main.
    if( WIN32 )
        target_link_options( bubble_game PRIVATE /SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup )
        # Microsoft's runtime, which not every player's computer has: beside
        # bubble_game in redist/, for a built game to take along. The debug
        # one is not to be given away, so a debug build has none.
        file( GLOB bubble_redist $ENV{VCToolsRedistDir}/x64/Microsoft.VC*.CRT/msvcp140.dll
              $ENV{VCToolsRedistDir}/x64/Microsoft.VC*.CRT/vcruntime140.dll
              $ENV{VCToolsRedistDir}/x64/Microsoft.VC*.CRT/vcruntime140_1.dll )
        # Kept from the first configure: a build outside vcvars has no
        # VCToolsRedistDir.
        if( bubble_redist )
            set( BUBBLE_REDIST ${bubble_redist} CACHE INTERNAL "Microsoft's runtime for a built game" )
        endif()
        if( BUBBLE_REDIST AND NOT CMAKE_BUILD_TYPE STREQUAL "Debug" )
            add_custom_command( TARGET bubble_game POST_BUILD
                                COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_FILE_DIR:bubble_game>/redist
                                COMMAND ${CMAKE_COMMAND} -E copy_if_different ${BUBBLE_REDIST}
                                        $<TARGET_FILE_DIR:bubble_game>/redist
                                VERBATIM )
        endif()
    endif()
    add_custom_command( TARGET bubble_game POST_BUILD
                        COMMAND ${CMAKE_COMMAND} -DSOURCE_DIR=${PROJECT_SOURCE_DIR}
                                -DOUTPUT=$<TARGET_FILE_DIR:bubble_game>/licenses.txt
                                -P ${PROJECT_SOURCE_DIR}/cmake/licenses.cmake
                        VERBATIM )
endif()
