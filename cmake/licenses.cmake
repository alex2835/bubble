# Writes OUTPUT: the licenses of what a game built with bubble has inside,
# which it ships beside its executable: THIRD_PARTY_NOTICES.md's list, then
# each library's own text. What only the editor and the importers have is not
# in a game and not here. Run by the build of bubble_game.
file( READ "${SOURCE_DIR}/THIRD_PARTY_NOTICES.md" text )
foreach( license
         SDL/LICENSE.txt SDL/src/hidapi/LICENSE-bsd.txt SDL/src/video/yuv2rgb/LICENSE enkiTS/License.txt entt/LICENSE
         bc7/LICENSE glm/copying.txt jolt/LICENSE luau/LICENSE.txt luau/lua_LICENSE.txt miniaudio/LICENSE ozz/LICENSE.md
         recast/License.txt utf8proc/LICENSE.md yoga/LICENSE )
    file( READ "${SOURCE_DIR}/deps/${license}" one )
    string( APPEND text "\n\n==== ${license} ====\n\n${one}" )
endforeach()
file( WRITE "${OUTPUT}" "${text}" )
