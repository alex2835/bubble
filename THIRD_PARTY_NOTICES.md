# Third-party notices

bubble includes the following libraries under `deps/`. Each keeps its full
license text beside its sources. A game built with bubble ships this file and
the texts of what is in it next to the executable: `licenses.txt`, made by
`cmake/licenses.cmake`.

wgpu-native is the one library not kept under `deps/`: its prebuilt release
is downloaded at configure time (`deps/CMakeLists.txt`, pinned by version and
SHA-256) and ships as `wgpu_native.dll` / `libwgpu_native.so`.

| library | version | license | file |
| --- | --- | --- | --- |
| [assimp](https://github.com/assimp/assimp) | 6.0.6 | BSD-3-Clause | `deps/assimp/LICENSE`, and its bundled libraries' own under `deps/assimp/contrib` (editor and cook only) |
| [bc7enc_rdo](https://github.com/richgel999/bc7enc_rdo) | b943862 (bc7enc and bc7decomp) | MIT or public domain | `deps/bc7/LICENSE` (the encoder in the editor and cook only) |
| [Dear ImGui](https://github.com/ocornut/imgui) | 1.92.0 (docking) | MIT | `deps/imgui/LICENSE.txt` (editor only) |
| [doctest](https://github.com/doctest/doctest) | 2.4.12 | MIT | `deps/doctest/LICENSE.txt` (tests only) |
| [enkiTS](https://github.com/dougbinks/enkiTS) | 1.12 | Zlib | `deps/enkiTS/License.txt` (not on the web) |
| [EnTT](https://github.com/skypjack/entt) | 3.16.0 | MIT | `deps/entt/LICENSE` |
| [FreeType](https://freetype.org) | 2.15.0 | FreeType License (FTL) | `deps/freetype/docs/FTL.TXT`, `deps/freetype/LICENSE.TXT` (editor and cook only: fonts are imported into atlases) |
| [GLM](https://github.com/g-truc/glm) | 1.0.3 | MIT | `deps/glm/copying.txt` |
| [ImGuizmo](https://github.com/CedricGuillemet/ImGuizmo) | 1.89 WIP | MIT | `deps/imguizmo/LICENSE` (editor only) |
| [imgui-node-editor](https://github.com/thedmd/imgui-node-editor) | 0.9.4 (develop, 021aa0e) | MIT | `deps/imgui_node_editor/LICENSE` (editor only) |
| [Jolt Physics](https://github.com/jrouwe/JoltPhysics) | 5.7.0 | MIT | `deps/jolt/LICENSE` |
| [Luau](https://github.com/luau-lang/luau) | 0.741 | MIT | `deps/luau/LICENSE.txt`, `deps/luau/lua_LICENSE.txt` |
| [Lucide](https://github.com/lucide-icons/lucide) | 1.66.0 (lucide-static's font) | ISC, MIT for the icons from Feather | `deps/lucide/LICENSE` (the editor's icons) |
| [meshoptimizer](https://github.com/zeux/meshoptimizer) | 1.3 | MIT | `deps/meshoptimizer/LICENSE.md` |
| [miniaudio](https://github.com/mackron/miniaudio) | 0.11.26 | public domain (Unlicense) or MIT-0 | `deps/miniaudio/LICENSE` |
| [msdfgen](https://github.com/Chlumsky/msdfgen) | 1.13 | MIT | `deps/msdfgen/LICENSE.txt` (editor and cook only) |
| [ozz-animation](https://github.com/guillaumeblanc/ozz-animation) | 0.17.0 | MIT | `deps/ozz/LICENSE.md` (its runtime in the game; the offline builders in the editor and cook only) |
| [Recast Navigation](https://github.com/recastnavigation/recastnavigation) | 1.6.0 (Recast, Detour, and DetourCrowd's obstacle avoidance) | Zlib | `deps/recast/License.txt` |
| [Roboto](https://github.com/googlefonts/roboto) | Medium, as Dear ImGui 1.92.0 ships it | Apache-2.0 | `deps/roboto/LICENSE.txt` (the editor's font) |
| [SDL](https://github.com/libsdl-org/SDL) | 3.4.20 | Zlib | `deps/SDL/LICENSE.txt`; its hidapi under BSD-3-Clause (`deps/SDL/src/hidapi/LICENSE-bsd.txt`), its yuv2rgb's `deps/SDL/src/video/yuv2rgb/LICENSE` |
| [stb_image](https://github.com/nothings/stb) | 2.32 | MIT or public domain | at the end of `deps/stb/stb_image.h` (editor and cook only) |
| [Tracy](https://github.com/wolfpld/tracy) | 0.14.1 | BSD-3-Clause | `deps/tracy/LICENSE` (profiling builds only) |
| [wgpu-native](https://github.com/gfx-rs/wgpu-native) | v29.0.1.1 | MIT or Apache-2.0 | `LICENSE.MIT` and `LICENSE.APACHE` in its repository (desktop only; the web uses the browser's WebGPU) |
| [utf8proc](https://github.com/JuliaStrings/utf8proc) | 2.12.0 | MIT | `deps/utf8proc/LICENSE.md` |
| [Yoga](https://github.com/facebook/yoga) | 3.2.1 | MIT | `deps/yoga/LICENSE` |

Portions of this software are copyright © 2026 The FreeType Project
(https://freetype.org). All rights reserved.
