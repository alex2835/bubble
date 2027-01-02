# Bubble

A small 3D engine rebuilt from the old one (`E:\projects\bubble0.7`, kept
until parity) a stage at a time. Decisions live in the architecture doc,
"Bubble: архитектура движка":
https://claude.ai/code/artifact/cfe42e9b-bcd3-4e0b-bed7-338f80567534 -
read the section you touch before changing a design, and update the doc when
a decision changes. It also holds the stage plan: a feature waits for its
stage, however ready it looks in the old code.

The sandbox is outside the engine, `E:\projects\bubble_sand_box2`, in the
new formats, and holds eight projects: `test` - the game stages 7 to 9 are
checked against -, `features` - the showcase, every feature of the engine
at a station of its own along one avenue; a feature that lands gets its
station -, `physics` - a level for each of bodies of parts, joints, a
vehicle, a ragdoll, and triggers with layers, written by `tools/make_physics.py [level]` -,
`ducks` - a small finished game, "Operation Banana": a title, three levels of stealth
among ducks on patrol, records kept; its scripts are its own, the rest `tools/make_ducks.py`
writes, a level there already only when named -,
`survival` - a shooter in a forest: loot by day, a camp to fortify, the dead by night; its
scripts are its own, the rest `tools/make_survival.py` writes, the level only when missing or
with `anew` -, `arena` - a small arcade shooter of waves over an abyss, all of it about the
kick; `tools/make_arena.py`, on make_survival.py's helpers, in the same way -, and `range` - a
hall to tune how a shot feels: surfaces, things and people to shoot, a panel with the strength
of each layer - lib/feel.luau -; `tools/make_range.py`, its second level of rooms that sound each their own way by `make_echo.py`, its third - a yard where they shoot back without an end - by `make_battle.py`, eight guns more than the first four, and those who shoot back with them, by `make_arsenal.py`, its job - guns on their shelves, two to take along, and a motel to clear with two mates, gang against gang - by `make_motel.py`, its course - eleven obstacles over water, posts that turn and sweep off whoever is in the way, those who run beside the player, a cannon to be shot out of - by `make_course.py`, its rooftops for how he moves - a lane for each move, a run on the clock, how heavy he is by the wheel, lib/gait.luau - by `make_moves_range.py`, its bench for blood - samples on a ruler, tools and sliders whose numbers, lib/blood.luau, hold for every level - by `make_blood.py`, the blood itself by `blood_art.py`, pictures and sounds by `range_art.py`, holes and paint worked out by `range_marks.py`, its recorded
sounds by `range_recorded.py` -, and `deathmatch` - the range's guns over the network: a menu, bots, a yard;
`tools/make_deathmatch.py`, on make_range.py's functions, in the same way -. The old one, `E:\projects\bubble_sand_box`, is read only: its
assets and scripts are copied and rewritten, never converted by code.

## Build and test

Windows, from PowerShell (vcvars puts VS 18's clang-cl on the path):

```
cmd /c '"C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1 && cmake --preset windows-debug && cmake --build --preset windows-debug'
out\build\windows-debug\bin\bubble_tests.exe
```

- Presets: `windows-debug`, `windows-release`, `windows-profile` (Tracy),
  `linux` (clang 20 + libc++), `web` (Emscripten). Linux is checked by CI
  only. The web builds here too, with `EMSDK=E:/emsdk` (its `.emscripten` in
  `EM_CONFIG`, a Python 3.12 in `EMSDK_PYTHON`): `cmake --build --preset web
  --target bubble_game`, which `bubble_runner --build-web` then takes.
- Clang everywhere, C++23, warnings are errors. CI's Windows build takes
  Visual Studio's own clang-cl, as here - its STL asks for it -; Linux's
  clang is 20, older than the local 22: a warning flag newer than 20 goes behind
  `check_cxx_compiler_flag`. Clang 20 cannot deduce the arguments of an
  alias template either: `vector<T>{ ... }`, `pair<A, B>{ ... }`, never
  `vector{ ... }` or `pair{ ... }` - our containers are aliases.
- Run release too when touching anything with lifetimes or the Luau stack.
- Format what you change with VS's clang-format before finishing:
  `"C:\Program Files\Microsoft Visual Studio\18\Community\VC\Tools\Llvm\x64\bin\clang-format.exe" -i <files>`
  (only `projects/`, `deps/luaubind/` and `deps/wgsl_reflect/`, never vendored deps).

## Layout

```
deps/                         vendored, each with its license; listed in THIRD_PARTY_NOTICES.md (ozz built by our
                              own CMake: its runtime in the engine, its offline builders in import; Yoga and Recast in the
                              engine; bc7: bc7enc in import, bc7decomp in the engine; FreeType - TrueType and OpenType modules - and msdfgen in import; Dear ImGui's
                              core - docking, no backends -, ImGuizmo, imgui-node-editor, Roboto, the font built
                              into it, and Lucide's icon font merged into that, in the editor).
                              wgpu-native alone is downloaded at configure time into out/downloads, pinned by version
                              and SHA-256
deps/luaubind/                our own small sol-like C++ binding for Luau; depends on Luau only
deps/wgsl_reflect/            our own reflection of WGSL source: structs laid out for uniforms, bindings, functions,
                              the comment on a line; the standard library only
projects/engine/include/bubble/
    types/                    aliases (std, glm; matrix.hpp for mat4/quat), Handle/SlotMap, OptRef
    core/                     log, profile, zone_timings (the profiler's zones added up in the program, a tree by the frame:
                              --timings; a script's by its file), utf8, AssetPath, process, Name, Text, Color, Random (PCG32), Jobs (the
                              process's one pool on enkiTS: ParallelFor, Alongside, Background, RunOnMain; the web and Jobs( 1 ):
                              the main thread alone)
    assets/                   AssetId (random, 32 hex), AssetCatalog (id <-> path), AssetRegistry (entries by id
                              and type - a source imported as several kinds, a model with its skeleton and clips -,
                              paths through the catalog, loaders by kind reading the import cache - ImportedPath,
                              .bubble/imported/<id>.<kind> - on Jobs' pool (Load: Loading until the main queue
                              runs, then OnLoaded) or here and now (LoadNow); reads hand their bytes over at once
                              (AtOnce, FromDirectory) or later (FromFetch on the web), AssetRef<T>, reload events;
                              Set: an asset made in memory under an id of its own, a load of the id finds it);
                              TextureAsset (mip levels in RGBA8 or BC7, its bytes "BTEX", ToRgba8, RegisterTextureLoader), ModelAsset
                              (meshes: vertices, a skin's joints and weights beside them, LOD levels sharing them,
                              the material each has of its own - mMaterialId, from the .import -, the box; the joints - name, rest, inverse bind -; "BMDL", RegisterModelLoader;
                              SkinPose: a skinned model's matrices this frame, and the frame's before - how its joints go -, runtime; RagdollPose: its joints as its
                              ragdoll lies, for the animator); FontAsset (an MSDF atlas -
                              a TextureAsset of data -, metrics, glyphs, kerning; "BFNT", RegisterFontLoader);
                              MakeBox/MakePlane/MakeSphere (models made in code); ShaderAsset (a material's WGSL),
                              MaterialAsset (.mat JSON: shader or base, double_sided, transparent, cutout - an alpha under which
                              there is nothing -, sway and flutter - what the wind does to it -, params by name);
                              PrefabAsset (a .prefab's text, parsed where it is used)
    animation/                on ozz's runtime (src/animation alone): animation_graph (.anim: parameters, states - a
                              clip, a blend along a parameter, nothing; both named in snake_case -, transitions by
                              conditions and exit time, triggers, "return", events at shares of a clip, root motion
                              on a state; parsed, and
                              stepped as plain data), animation_assets (the skeleton and clips a model's importer
                              writes beside it under its id; RegisterAnimationLoaders), AnimationModule: animator
                              (graph, speed) - the graph stepped each fixed step in Phase::Physics - made again on a
                              reload, it goes on from its state and parameters by name -, its events
                              ScriptCalls to on_animation_event; ClipNames - a clips asset's names, for the editor -;
                              poses sampled each frame between the last two steps
                              on Jobs' pool, transitions eased by inertialization, written as the model's SkinPose -,
                              bone_attachment (an entity hung on a joint of its parent's pose: ParentOffset);
                              AnimationWorld (a service: set, trigger, state, joints, root motion); scripts'
                              animator:set/trigger, animator.state, layer_state, root_velocity, root_turn; the graph's
                              "layers": machines of their own over the body's, by a mask of joints or additive -
                              src/animation/pose_layers -; a pose made as often as it is seen, by its size in the last picture -
                              RenderScene::mSeenFrom, src/animation/pose_rate; animator.every_frame: always -; TryPlaying and TrySeek
                              for an editor's timeline; a blend along one parameter or two - param_y, gradient
                              bands -; limb_ik: a hand or a foot brought to its entity, a descendant of the animated
                              one, after bone_attachments are placed; flinch: the body gives under a blow - flinch:hit -;
                              spring_bones (src/animation/spring_bones): cloaks and tails, chains whose bones pull at each
                              other both ways, out of the wearer's capsules and off the ground, last of all, with no
                              animator too; a ragdoll's animator takes RagdollPose for its pose, and rises out of it;
                              foot_ik, look_at, lean: the pose corrected each frame on the
                              main thread, for the eye alone - src/animation/body_pose, the ground asked of PhysicsWorld -
    input/                    controls (Key by USB HID usage - SDL's scancodes -, mouse and gamepad buttons, axes; their
                              snake_case names), InputEvent (the engine's own: keys, mouse, touches as shares of the
                              window, gamepads), ActionMap (actions by name bound to keys, buttons, axes with a scale,
                              touch areas, the mouse's x, y and wheel - how far it went since the last latch, a
                              camera's turn -), Input (the devices' state -> actions; LatchStep/LatchFrame each see a
                              press once, at any frame rate)
    audio/                    on miniaudio (src/audio alone): AudioDevice (one a process: the mix, buses music, sfx,
                              ui, voice under master, their volumes; Offline for tests, read with ReadFrames;
                              Resume after a browser's gesture), SoundAsset (decoded whole, or streamed from its file
                              - SoundData shared with the voices -), AudioModule: audio_source (whole nearer than
                              min_distance, nothing from max_distance on, between as its rolloff says - natural,
                              squared, linear: DistanceGain, set as the voice's volume each frame -), audio_listener
                              (or the first camera), 64 voices a world - the one with the least left to hear gives way -, a paused world silent but
                              for ui; AudioWorld (a service: PlaySound, a source's play/stop, SetAudible, Deafen, Room); scripts'
                              audio.play_sound/play_sound_at - a volume, a pitch, how far it carries -, set_bus_volume, deafen, room and audio_source:play()/stop();
                              acoustics (acoustics.hpp: a level's - the echo of the place found by rays, walls that muffle, the air, the speed of
                              sound; with none a sound is as recorded) and echo_zone (a box with an echo of its own, by its size and walls - Sabine);
                              src/audio: echo (the reverb itself, ours: first answers, eight delays through a matrix; two tanks, another room has its
                              own), audio_nodes (miniaudio's nodes: a voice's gain, low-pass and send, the echo, deafened ears), surroundings (rays
                              round the listener a few a frame; WayTo - through a wall by its thickness, or round it by an edge: from the doorway)
    physics/                  PhysicsModule on Jolt (src/physics alone; jolt.hpp its glm <-> Jolt): box, sphere,
                              capsule, convex (a model's hull, moves) and mesh (still) colliders, rigid_body (dynamic,
                              or kinematic: moved by its transform) - the colliders under it down to the next
                              rigid_body are parts of one body, placed by their transforms (PlacementIn: the local
                              transforms, so a body made again is the same to the bit) -, character_controller
                              (CharacterVirtual: a velocity set each step, ground, steps, slopes, its weight on what
                              it stands on - mass, 10 by default, Jolt holding about 10:1 -; kinematic: put where its transform is, on_ground still true to
                              the ground); joint (physics_joints:
                              fixed, hinge, slider, distance, swing_twist to another entity's body or the world,
                              limits, springs, motors, break_force -> on_joint_break, joint.broken; its rest on the
                              connected body kept when a body is made again; the two bodies kept from colliding by
                              JointedPairs); vehicle + vehicle_wheel (physics_vehicle: Jolt's wheeled vehicle,
                              throttle/steer/brake/handbrake set by scripts, gauges speed/rpm/gear, the wheels'
                              children turned by ParentOffset, mass_offset); collision (on the body's entity: layer - any name - and the
                              layers it ignores, CollisionGroups; trigger: on_trigger_enter/exit to both scripts, asked by
                              shape each step - characters are no Jolt bodies -; a still body's friction, 0.5 with none;
                              raycast, sphere_cast and overlap_sphere take layers to miss); ragdoll (physics_ragdoll: a skinned
                              model's bones as capsules - ModelJoint::mParent - held by a human's limits by Mixamo's bone names -
                              knees and elbows one-way hinges, facing from the toe - or swing/twist; on from the
                              pose it had, each bone as fast as it went in it, RagdollPose and SkinPose written in Phase::Animation before the animator, push - at a point: the bones by it -, stiffness: how much it holds the pose it had, motors set while it lies too; position, velocity,
                              facing_up to know when to get up; a character passes through the bones under it; let go, its entity
                              stands where the pelvis lies - on the ground under it, turned about the up: StandingPose -);
                              stepped in Phase::Physics - from 100 bodies awake on, by Jobs' pool through physics_jobs,
                              the same to the bit -, what moved written into transforms, contacts as
                              ScriptCalls to on_collision; PhysicsWorld (a service: raycast, sphere_cast, overlap_sphere,
                              velocities, characters, joints, vehicles, ragdolls); snapshots keep Jolt's state, bodies
                              made again under their ids, constraints in Jolt's order (KeyOf: entity + slot)
    navigation/               NavigationModule on Recast and Detour (src/navigation alone), added before the physics: navmesh
                              (a box; its ground found when the level starts from the colliders that stand still - the
                              components, not Jolt's bodies: nav_geometry, so an editing world has it too -, solids
                              filled; walk_mesh: tiles of 48 squares, those a changed collider touches made again on
                              Jobs' pool, Detour's mesh put together from all of them each time, so it follows from
                              the sources alone), nav_agent (our own on Detour's paths, no DetourCrowd but its
                              avoidance: goes to a target, by its character_controller - gravity too - or its
                              transform; on_arrive( reached )), nav_obstacle (a rigid_body in the way while it lies
                              still); NavigationWorld (a service: paths, nearest, random point, go to, edges to draw);
                              scripts' nav_agent:go_to/stop, .moving, .remaining, .velocity, navigation.find_path/
                              nearest/random_point; snapshots keep the agents' ways
    network/                  playing together, over UDP by a protocol of our own, no library: Datagrams (a socket - src/network/udp,
                              the web has none -, or a test's), NetworkConnection (seq, ack and 64 more by bits, reliable messages in order
                              cut into pieces, a state - the newest alone counts -, round trip), NetworkHost (a cookie before a peer costs
                              anything, refusals, 10 s of silence, goodbyes; ServerSearch by broadcast), NetworkSession (one a process,
                              through levels: offline, hosting, joining, joined; players by number - 0 the server, 1 who plays at it or
                              alone, 2 and on those who join -; which level is played), NetworkModule (networked: owner - whose machine
                              moves it -; src/network/network_world: states 30 a second, others shown 0.1 s behind, their bodies held
                              kinematic; prefabs spawned by the server spawned by all; a script's synced and owned values, on_synced;
                              network.host/join/leave/search/on/to_server/to_all/to_player, on_player_joined/left on the server alone;
                              what a client sends is read as anybody's bytes; not in snapshots: those of a game alone)
    platform/                 Platform (SDL, seen nowhere else: one a process, Poll -> InputEvents - TextInput among
                              them -, gamepads opened as they come, QuitRequested, Run - a loop, or the browser's
                              frames, SetCursor - the pointer's shape -, the clipboard's text, TryOpen - a file the
                              system's way -, ChooseFolder and ChooseFile - the system's dialogs -; TakeQuitRequest, for an editor that asks first), Window (the cursor
                              held for a camera: SetCursorLocked; SetTextInput)
    render/gpu/               Gpu (WebGPU's device: wgpu-native on the desktop, emdawnwebgpu on the web; Start ->
                              GpuStartup::TryFinish each frame, since a browser answers between frames; TryStartNow
                              for tests; Check/TryCheckNow - validation errors caught, WGSL's with their lines;
                              Submit, Clear, TryReadRgba8; Fence: whether what was submitted is done - a browser compiles
                              pipelines behind one's back, a level is shown once it has -; StartTimings: GpuTimings, the
                              milliseconds of each pass by its
                              label - a pass begun with TimePass( label ) -, --timings' second table), gpu_binding (bind group layouts and groups an entry at a
                              time), GpuSurface (the window's swap chain, sRGB views,
                              Resize/TryAcquire/Present), GpuHandle (WGPU objects owned; aliases ...Handle),
                              GpuBuffer, GpuTexture (a texture and its view; from a TextureAsset with its mips - BC7 as it is, or unpacked
                              where Gpu::TakesBc7 says no -),
                              CreateShader/CreateRenderPipeline, GpuModel (a ModelAsset's meshes in one vertex and
                              one index buffer, LODs as index ranges, a skin's joints and weights in a second vertex
                              buffer, its rest pose's matrices), GpuAssets (the GPU's copies of the
                              registry's models and textures by id, made again after a reload, Collect),
                              Renderer (one a process; Draw( view, scene, camera, target ): the shadow views, the sky, opaque
                              then transparent surfaces in rgba16float with reversed depth, ACES tonemapping; frustum
                              culling, each mesh's LOD by its error in pixels with hysteresis, meshes alike in one
                              instanced call; skinned meshes through their own pipelines - vs_skinned -, each
                              instance's joint matrices in one storage buffer, its pose's or its model's rest; the
                              debug drawing's lines; a UiScene's world canvases among the surfaces and its screen
                              canvases over the tonemapped picture, batched by texture; materials
                              built from their bases, shader and textures in src/render/gpu/gpu_materials - the
                              standard one for a mesh with none, nothing drawn while they load - RenderStats::mLoading -, a magenta placeholder when they fail; the sky in
                              src/render/gpu/gpu_sky: a view's two cube maps of it - reflections by roughness, diffuse
                              light - drawn again when its colors change, lit.wgsl's group 3; a sky of air through three small
                              textures of a view, atmosphere.wgsl; the light in the fog in
                              src/render/gpu/gpu_fog_volume: 160x90x64 cells out to 120 meters, filled by the engine's
                              one compute pass from the shadow maps, looked up by lit, sky and particles - lit.wgsl's
                              group 0 -, only for a fog that glows, RendererOptions::mLightShafts; shadows are
                              views - a matrix, a layer of its kind's map: the sun's, the spot lights', the point
                              lights' - a light has a run of: the first shadowed directional light its cascades, the
                              nearest lamps with shadows on one or six - ChooseShadows, the farthest's shadow fading -, the maps grown as needed, a layer drawn anew only when the print of what is in it changes - PlaceShadows -;
                              PCF 3x3; a pixel goes over the lights of its cell of the view alone - light_grid, lit.wgsl's
                              lights_from: grass, water and particles too -; surfaces drawn with 4 samples a pixel - RendererOptions::mSamples -, made one
                              in src/render/gpu/gpu_post, a bright sample weighing less, then its bloom and
                              tonemapping; ambient occlusion
                              in src/render/gpu/gpu_occlusion: the opaque depth drawn first, a map at half the
                              size of how much of the sky's light gets there, read by lit.wgsl with the sky's
                              cubes - group 3 -, RendererOptions::mAmbientOcclusion; a decal is a mesh under it drawn once more, by the
                              decal's material through lit.wgsl's fs_decal, between the opaque and the transparent - over a skin
                              fs_skin_decal, laid where the skin was bound;
                              grass in src/render/gpu/gpu_grass: no model of it - grass.wgsl makes each blade of its
                              number, on the ground's height drawn once from above -, tiles of 4 meters in view, fewer
                              and wider blades with distance, RendererOptions::mGrass; it casts no shadows; a cut-out material has pipelines of its own, made when
                              the first asks - fs_cutout, alpha to coverage, and fs_cutout_depth for shadows and the depth; impostors
                              in src/render/gpu/gpu_impostors: a scatter's model of 600 triangles or more is far off a picture of itself -
                              24 taken once it has come, a model a frame, through its material's fs_impostor_... entries: color, normal and depth,
                              translucency, by how much of a texel is covered - on a rectangle turned to who looks, the lights too, drawn by
                              impostor.wgsl as any cut-out draw; it dissolves in over the leaves from RendererOptions::mImpostorPixels on,
                              light_many lights it by the mean of its normals; not while picked or outlined), RenderView (one
                              place a world is seen from: its targets, LOD hysteresis, Pick/TryPicked - the entity
                              at a pixel, back when the GPU has drawn that frame -, SetOutlined - a line around
                              entities through what stands before them, gpu_outline -, Stats), EngineShader (the WGSL of
                              projects/engine/shaders, built in by cmake/embed_shaders.cmake); WGPU types stop here
    render/                   render_scene: camera, directional_light, point_light, spot_light, sky (colors overhead, at the
                              horizon and below, the first directional light its sun; a world's first, the renderer's
                              own with none; light: how much of it reaches surfaces;
                              atmosphere: its color worked out from the sun's height instead - atmosphere.hpp what of it
                              the CPU needs: the light reddened on its way down, gone below the horizon, the dusk
                              brightened -, haze, night), sky_zone (a room's box the sky's light
                              does not fill: light - its share -, color, fade; by pixel, a wall's outer side left as it is,
                              a smaller zone over a larger; the fog in it lit as it says - lit.wgsl's fog_in_rooms -), fog (a level's: color, density, thinner over its height,
                              start, share of the sky; from_sky: the sky's color behind it, sun_glow and lamp_glow: the light
                              it sends on, with its shadows - shafts), particles (particles.hpp, src/render/particles.cpp: born by rate and
                              burst along +Y, sized and colored over a life through a middle, a sheet of pictures - played, melting, or a
                              random one each -, glow, lit; carried by whirls, the wind, swirl and pull - moved, never sped
                              up -; facing the eye, flat or tumbling; soft before what is behind, by the water's copy of
                              the depth, taken when any in view is; simulated on
                              the CPU each frame for the eye alone, in the editor too; ParticleWorld, a service: Emit,
                              Count - scripts' particles:emit( n ), .count -, drawn by src/render/gpu/gpu_particles),
                              post_process (a level's: exposure in stops, bloom and its
                              threshold, contrast, saturation, vignette, ambient occlusion and its radius), model (asset,
                              materials by mesh - an empty slot the model's own -, tint, casts_shadows, takes_decals), grass (over
                              its entity's own model: density, height, colors, variation, distance, max_slope), terrain
                              (terrain.hpp, src/render/terrain.cpp; the heights in assets/terrain_asset - .terrain, "BTER" -:
                              pieces of 64 squares as models made in memory, up to four layers' materials put into one by
                              shaders/terrain.wgsl; physics, navmesh, grass and scatter - their `layer` - take it by itself;
                              shaped by editing's Terrains and terrain.* operators, the viewport's Sculpt - B -), water (a flat
                              piece: src/render/gpu/gpu_water, water.wgsl, after the opaque in a pass of its own over a
                              copy of the picture and its depth - water_behind.wgsl -; refraction, the picture's mirror
                              then the sky's, foam, caustics, a veil by pixel for an eye in it; water.hpp: WatersOf,
                              TrySurfaceAt - physics asks it for rigid_body.buoyancy -, WaterRings; scripts'
                              water.surface/ring), scatter
                              (scatter.hpp, src/render/scatter.cpp: models strewn over the entity's own model or its nearest
                              parent's - density, scales, groves, lean, sink, seed -; PlacesOf works them out from the fields and
                              the ground alone, ScatterModule - before navigation and physics, in the editor too - keeps an
                              entity's ScatterRuntime, a shared ScatterLayout, in step; the Renderer makes items of its cells near
                              the eye - impostors: heavy ones far off as pictures -; trunk: cylinders for the physics, boxes for the navmesh - ScatterWatch tells them), wind (WindAt: how it blows at a place; a
                              world's first: along its -Z over the ground, gusts in waves; RenderWind keeps how far
                              they have gone, by the frames' time, in the editor too), decal (a
                              material laid over the opaque models in a box along its -Z - size, tint, angle, order, custom: three numbers of its own for its material's WGSL, in.custom, how far a stain has spread -; skinned ones take only what hangs on their bones by
                              bone_attachment, laid on the skin as it was bound - RenderDecal::OnSkin -); model_ray: TryHitModel - what a ray meets of a model as last drawn, skinned: the point, the bone it is on; scripts' model:raycast -; RenderModule gathers them each frame into RenderScene (items,
                              lights, cameras, time, debug lines), a world's service; DebugDraw (a world's service:
                              lines, boxes, spheres, axes for one frame); shadow_views: CascadesOf - the camera's view cut
                              into slices out to the light's shadow_distance, each view moved by whole texels -,
                              SpotShadowView, PointShadowViews; light_grid: MakeLightGrid - what the camera sees cut into
                              16x9x24 cells, a bit a light in each: which get to it, on the CPU each Draw, none left out;
                              material_layout: TryReflectMaterial - what a
                              material's WGSL declares, against the contract (group 2, one uniform struct, textures,
                              samplers, fn surface; @default and @color in a line's comment)
    scene/                    Entity, EntityPath, Scene (an EnTT registry; components by type; listeners of a type's
                              components and of fields set), Hierarchy (the tree from the root, names unique among
                              siblings, PathOf/Resolve), ComponentTypes (TrySetField tells the scene; each type under a category - general, rendering, lighting, colliders, physics, navigation, animation, audio, scripts, ui - for the editor to group by),
                              SaveScene/LoadScene (nested JSON with "version" and the level's own "asset" id),
                              FileContext (component types, catalog, prefabs by id), one entity to JSON and back;
                              Prefab (nodes with ids that last, next_id), Instantiate, an instance in a level as
                              its prefab (by id) + overrides (set, add_components, add_children, remove);
                              PrefabInstance and PrefabLink are ComponentTypes' internal types: kept by undo, never
                              in files;
                              SceneSnapshot (the data in memory: entity numbers exact, every type's order kept)
    data/                     Value (what a file keeps for a prop), ValueType, Check; Json (our own small
                              parser and writer), BinaryWriter/Reader (little-endian, for imported assets), Value
                              <-> Json (plain by type, tagged for Any; an asset is { "asset": id, "path": path },
                              found by the path when the id is not); EncodePng (RGBA8 as a PNG, stored blocks: a
                              screenshot, a reference picture)
    reflection/               Reflection (an entt::meta context): TypeBuilder, FieldInfo (range, flags, tooltip, the
                              asset kind a field takes, the names a Name field takes - declared with it -), Get/Set/Call by name,
                              FieldPath ("shadow.bias", "steps[2]"), Value <-> MetaAny, field listeners
    scripts/                  lua.hpp (luaubind names in bubble; Entity, Color, AssetId cross as Luau types),
                              ScriptAsset (bytecode, props read from the AST, requires resolved; TryResolveRequire),
                              ScriptRuntime; ScriptModule (a world's Luau state and runtime: Script component - asset
                              + props overrides as a Value record -, ScriptInstance runtime, callbacks on_start /
                              on_fixed_update / on_update / on_destroy in the frame's order, the require graph loaded
                              first, self kept by snapshots, the time limit, progress and save slots);
                              ScriptApi (what a module adds to scripts beyond reflection: component members, globals,
                              callbacks; ScriptCall - a module calling a script's callback through the world's events);
                              component_reference (docs/components.md from App's descriptions);
                              src/scripts/world_api (entity, color, asset, each component a Luau type from reflection,
                              services described as such - debug_draw -, input, spawn( prefab, parent?, position? )
                              - the prefab parsed once a version, held: PrefabSpawner, the network's spawns too -, math.random on the world's Random; prefabs a
                              script's props name load as it starts),
                              script_values (Value <-> Luau), script_declarations (bubble.d.luau from App's
                              descriptions), script_saves (ScriptProgress, SaveSlots in memory or a folder, the slot
                              format), src/scripts/save_api (save.write/read/info/list)
    localization/             language (a .lang's texts by key, named by its language's code - ru.lang, pt_br.lang -:
                              LanguageAsset, PluralFormOf - CLDR's one, few, many, other -, "language",
                              RegisterLanguageLoader), Localization (one a process: every .lang of the project,
                              several files of a language as one; the language in use - the player's setting, else
                              the system's, else project.bubble's main one, whose text stands in for one missing,
                              said once -; TryGet( key, values ), Refresh each frame), LocalizationModule (ui_text.key,
                              scripts' localize( key, values ), localization.language/languages, on_language_change;
                              in the editor's worlds too)
    ui/                       the game's UI as entities (src/ui alone): ui_canvas (on the screen - its height the
                              screen's - or in the world), ui_rect (flexbox by Yoga: lengths "auto", "120", "50%",
                              absolute pinning, direction, justify, align, grow, gap, visible), ui_image (a color or an
                              image, 9-slice), ui_text (a font's MSDF glyphs, wrapped, aligned; measured for layout),
                              ui_button, ui_toggle, ui_slider (tints by state; on_click, on_change as ScriptCalls), ui_input (a line of
                              text typed into the ui_text beside it: placeholder, most_letters; on_submit; TakesText - the platform's
                              text input -, SetClipboard);
                              UiScene (quads by canvas, a world's service, drawn by the Renderer), UiWorld (a service:
                              SetScreen, Take - input before the game's actions -, boxes, hover, focus; arrows, Tab and
                              a gamepad's pad navigate a canvas with navigation); scripts' ui.focus/focused; laid out
                              in Phase::Ui
    world/                    App (one a process: Jobs, reflection, component types, modules), World (a scene and its
                              modules: data events - added, changed, removed - delivered at the world's turns, before a step's physics too, OnGoing at once -, the
                              frame's phases in one list, FixedClock, SetTimeScale - slow motion: steps as long, fewer of them; the UI and the sound stay real, RealDt -, StepBlend - the phases find what the last step moved
                              Alpha() of the way, in Transform itself, so scripts read what is drawn; back after them, what
                              they set staying; PutThere: an entity put somewhere, shown there at once; AtStep for a module that builds from the steps' own -, Services by type, Events queued - delivered
                              after each step's physics and before the frame's phases, a paused world's too -;
                              Snapshot/Restore - runtime built again from the data, a module's own state through
                              Module::TrySnapshot/Restoring/Restored -, WorldInput: the actions a step and a frame
                              see, GetActions; World::Over - a world over a scene it does not own, a document's: it
                              leaves the scene its data when it goes -; WorldOptions::mEditing - the modules with
                              ModuleType::mInEditor alone, never a step), Module (ModuleType::mScripts: its
                              ScriptApi); transform (position,
                              rotation in radians - Y, X, Z -, scale; AnglesOf, ComputeWorldMatrix) and
                              TransformModule: WorldTransform each frame, through an entity's ParentOffset (a joint
                              it hangs on) when it has one; ProjectSettings (project.bubble: name, main language, start level,
                              actions; TryReadProjectSettings); Game (a service: what scripts ask of whatever runs
                              the world - game.pause/paused, set_time_scale/time_scale/real_dt, lock_cursor/cursor_locked, load_level - the loop makes a world of the
                              level, scripts anew, their progress lasting -, quit -, GameModule)
    game/                     what plays a project, shared by a built game, the runner and the editor: engine_setup
                              (AddEngineModules, RegisterEngineLoaders), LevelLoader (a level by id, its prefabs), GamePlayer
                              (the window, the frame loop, a level shown once all of it loaded, the Game service's asks; --frames, --screenshot, --timings), GameServer
                              (a server alone: no window, no GPU, the sound offline, 60 steps a second; StopAsked - core/process, Ctrl+C - says
                              goodbye), PlayOptions (the command line of bubble_runner and bubble_game: --host, --server, --join, --port, --players,
                              --name, --level), GamePak
                              (a built game's data in one file), GameManifest (its catalog and the scripts' aliases),
                              PlayerSettings (one a process, whatever the level: language, display, quality, volumes, mouse, keys bound
                              again - Take waits for the press before the UI sees it; settings.json beside the saves, what
                              differs alone. The GamePlayer applies it - other samples a pixel take a renderer made anew,
                              warmed off screen first -, the editor its keys, mouse and volumes alone; scripts' settings.get/set/
                              choices/reset, bindings/rebind/rebinding/reset_bindings)
projects/engine/src/...       same tree; ScriptRuntime's .cpp is spread over src/scripts/runtime/
projects/engine/shaders/      the engine's WGSL: lit (what surface() gets and gives, the vertex stage - vs_skinned for
                              a skin -, PBR lighting, the shadow; built after a material's own), standard_material
                              (depth and height_map: seen into from the side - lit's sunk_uv, the ray stepped down the heights -),
                              sky (behind everything, and the cube maps it lights with), atmosphere (the air the sun shines
                              through), shadow, pick (each with a
                              skinned vertex stage too), post (samples into pixels, bloom, exposure,
                              tonemapping), fog (its share, for lit, sky and particles), fog_volume (the light in it), grass and grass_ground, wind (its struct in the frame, gusts, what it does to
                              a point - swayed -: for lit, shadow, pick and grass alike), occlusion (GTAO from the depth, smoothed), particles, outline, ui (images and MSDF glyphs)
projects/import/include/bubble/import/
                              bubble_import, on the engine and never included by it: ProjectFiles (the project's
                              files: read, list with stamps, a save replaces the file whole, remove, move), ImportFile
                              (<source>.import: the asset's id and settings), TryScanProject (ids from .import files
                              and from inside levels and prefabs, new ones written, a copy re-ided, orphans listed);
                              Importer
                              (source + settings -> the engine's format; mMoreKinds: what else it makes under the
                              same id, written every time, empty when the source has none; mSettings: what its
                              .import may set - ImportSetting: name, type, default or the source deciding, tooltip
                              - for the editor), the import cache (TryImportAsset,
                              ImportProject: again when the source's hash, the settings', the importer's version or what it
                              depends on - Importer::mDependsOn: a script's declarations, the actions among them; ReplaceImporter -
                              changes), ScriptImporter (.luau -> ScriptAsset: compiled, props
                              and requires read from the AST; with a ScriptCheck - bubble.d.luau, .luaurc aliases,
                              the project's files - checked strictly by Luau.Analysis: no --!nonstrict, no any, the
                              callbacks annotated; TryProjectScriptCheck, TryReadLuaurc), ShaderImporter (.wgsl, the contract checked),
                              MaterialImporter (.mat checked), PrefabImporter (.prefab kept, checked against the
                              component types), AnimationGraphImporter (.anim kept, checked), LanguageImporter (.lang kept, checked: its name, the forms its
                              language needs; CompareLanguages - what the others lack of the main one, told by a build -), FontImporter (ttf, otf:
                              FreeType's outlines as msdfgen's fields in one atlas - Latin, Latin-1, Cyrillic and what
                              "chars" adds -, metrics, kerning; not on the web - BUBBLE_IMPORT_FONTS), SoundImporters (wav, flac, mp3: kept, checked by decoding; longer
                              than 10 s streams, or as the .import's "stream" says), TextureImporters (stb_image: png, jpg,
                              tga, bmp -> mips averaged as light, BC7 by bc7enc on Jobs' pool - 128x128 or more, sides by
                              four, or as "compress" says -; a font has a texture inside: its version goes up with the
                              texture's), ModelImporters (assimp: glb, gltf, fbx,
                              obj; meshoptimizer's ordering and LODs - across the seams of uvs and normals too -; a skin - its bones and every node over them -
                              as the model's joints and ozz's skeleton and clips beside it, a mesh with no bones on
                              the joint over it, root motion out of the clips as "root_motion" says - our own, the turn
                              about the model's up by swing-twist, whichever way the file stands up, a clip that comes
                              back to where it began left whole -; "clips_from": other files' clips brought onto its
                              skeleton - src/retarget: joints matched by name or by what of a body they are, limbs
                              pointing where the clip's do -, the files read through Importer::mMoreSources and
                              mImportWith, in the cache's key; not on the web
                              - BUBBLE_IMPORT_MODELS);
                              model_materials (TryExtractMaterials: a model's materials as .mat files in
                              <model>_materials beside it, packed textures unpacked, linked by name in the model's
                              .import - "materials" -; files there before are kept);
                              ProjectAssets (the editor's project kept
                              in step: TryRefresh polls the stamps, scans and imports what changed - a prefab, its id
                              inside, with no .import -, says what the registry reloads); project_setup (what
                              bubble_runner and the editor set up alike: AddEngineImporters); game_build (TryBuildGame:
                              a folder with bubble_game under the game's name, game.pak, Microsoft's runtime, the
                              licenses; refused, everything wrong listed, while anything does not import or load; GameTarget::Web:
                              index.html with the engine the web preset built, for any web server)
projects/editing/include/bubble/editing/
                              bubble_editing, on the engine and import, never included by them: Document (a scene, its
                              History with nested groups, dirty by position, its Selection, the editor's view of it -
                              a DocumentView, gone before its scene), Command, the edits
                              (TrySetField, TryCreateEntity...; a rename or a move keeps links), Clipboard and
                              paste/duplicate; Workspace (open documents, the active one, the catalog it adds the
                              files it writes to - following files moved and removed -, prefabs by id; the scene
                              shown beside a data document, TryShownScene) and Operators -
                              the only way the editor acts ("entity.rename", JSON args, one step each, built-ins in
                              builtin_operators.cpp, prefab_operators.cpp, asset_operators.cpp - asset.create from
                              a kind's template, rename with its .import, delete, set_import - a setting of its
                              .import -, extract_materials); DataDocument (a .mat or .anim
                              open as its JSON with a history of its own, active instead of any scene - what is
                              taken out comes back in its place -; data.set, data.remove in data_operators.cpp;
                              graph.add_state, remove_state, rename_state - what names it follows -,
                              rename_parameter - its conditions, blends and speeds too -, set_events - a clip's
                              events whole, under the clip's own name -, add_transition,
                              remove_transition, place - each on a layer's states with "layer" -, add_layer,
                              remove_layer, rename_layer, move_layer, set_mask in graph_operators.cpp; saved, undone, closed as a scene's
                              are); prefab
                              documents (.prefab, node ids
                              kept by Entity), a game played on a copy (IsPlayed: document.save and close refuse it), a prefab saved remakes the instances open (src/prefabs.cpp);
                              EditorLua (the editor's own VM: editor.ops.*, editor.get, editor.group); undo brings
                              an entity back under its own number (Revive)
projects/editor/              bubble_editor, on editing and Dear ImGui, never included by the rest: ImGui's backends
                              of our own (ImGuiInput - the platform's events in, the pointer, text input and the
                              clipboard out -, ImGuiRenderer - its textures, the font atlas grown as glyphs are needed,
                              and its lists drawn by our GPU; our textures in as TextureId( view ) -), ApplyEditorStyle and EditorColor (the
                              palette in one place: neutral greys, one accent - the preferences', a muted blue at first,
                              kept in the style: Accent() - where it means something - selected, on, turned to -,
                              errors, overrides, prefabs, what plays), Preferences (editor_preferences.hpp: one
                              person's EditorPreferences for every project - appearance: font, its size, scale,
                              accent, icons; camera: turn speed, invert Y, Shift's factor, zoom, field of view;
                              viewport; MCP -, described to a Reflection of their own, editor.json in
                              Platform::TrySaveFolder( "editor" ), every field left out at its default),
                              ProjectSettingsPanel (Edit > Project Settings: project.bubble a data document in a window of its
                              own - name, start level, actions and their bindings: a key from a list, a mouse's, a
                              gamepad's, a touch area, the scale; data.set, run once the fields are walked),
                              PreferencesPanel (Edit > Preferences: the fields by reflection, edited as a Value, in
                              effect at once, written when let go; SetUpImGui makes the fonts again between frames
                              when the appearance changes), Icon (editor_icons.hpp: Lucide's
                              characters, merged into the font - an icon is UTF-8 in a label -; IconOf - what an
                              entity is by its components, for the tree -, TryMarkerOf - what the viewport marks: a
                              light, a camera, a sound with no model -), EditorProject
                              (a project open: settings, App with every module - saves into memory -, the
                              registry, its sources kept imported, the Workspace and Operators; TryImporterOf;
                              ClipNames - its models' clips -; the
                              game playing - play.start, stop, pause, step -, TryPlaying; project.bubble read again when it changes - its
                              actions for the next Play, scripts checked against them anew), PlaySession (Play: the
                              scene shown copied into a document of its own - Document::IsPlayed: never saved,
                              closed by play.stop - with every module's world over it, a level a script asks for played in it -
                              LoadAskedLevel: a world of its own, the history and selection gone -, the project's actions from
                              Handle, Release when turned away; the document played from untouched), DocumentWorld (a document's editing world over
                              its scene and the camera on it, its view - a game's world when played -: ViewOf,
                              WorldOf; Gathered - the camera placed
                              once, at a level's camera or around what the scene shows, a prefab with no light lit
                              by EditorSun, never in its scene -), MaterialPreview (a
                              material document's view: a sphere wearing it as the document has it, saved or not,
                              in a world of its own; its bases and its shader's parameters followed as they load -
                              TryLayout -, why it does not read), WorldPicture (a world drawn into a panel, only
                              looked at: a material window's preview), ClickedInWindow (panel.hpp: a panel turned
                              to makes its document the active one), GraphView (an animation graph's view: imgui-node-
                              editor's canvas, states as nodes where editor.states keeps them, transitions as links,
                              the mouse adding, drawing, moving, deleting through graph.*; what is selected for the
                              inspector; the state a game plays lit - LiveState -, or the preview's: GraphPreview, the
                              graph as the document has it played on a model in a world of its own - one the scene
                              plays it on, or the one with most of its clips -, its parameters
                              set by hand; its layers as tabs over the canvas - TryMachine, MachinePrefix -; Timeline: a
                              clip's time under them, dragged, its events moved, added, named; the inspector's
                              BlendSpace: a blend of two parameters as points in a field), EditorCamera, Viewport (the active document's world in a
                              picture the panel's size, the camera on the mouse - the right button flies it, W, A, S,
                              D, Q, E, Shift, the wheel its speed, the cursor held: Steers, MouseMoved -; alt and the
                              left button go round the selection; the wheel toward what is under the mouse, through
                              the focus; alt and a click, F, or the tree's double click - ScenePanel::TakeGoTo - fly it to what is there: GoToSelection -, a click
                              picks through RenderView::Pick - PickTarget: a prefab's instance whole first; the
                              screen UI's element there before it - its box in the canvas's pixels made the
                              picture's -, outlined when selected, dragged by its left and top -, a
                              rectangle drawn selects what it covers - InRectangle -, the gizmo on ImGuizmo moves,
                              turns and scales the active entity and the rest selected with it - MovedTogether; W,
                              E, R, X; one history group a drag -, the selection outlined, its colliders, joints, navmesh, agent's way, lights' reach and cameras' views as
                              the world's debug lines; every light and camera marked - Icons -, and
                              what the picture does not show by its icon on a disc - MarkersOf, a click or a
                              rectangle selecting it, TryMarkerAt -; the scene's UI over
                              the picture, laid out for it; the floor's grid - FloorGrid, faded far off -; a game played
                              shown through its camera with its UI, only looked at, or looked around in with the
                              editor's camera - Free Camera, ShowsGame -; Decompose),
                              ScenePanel (the tree - each row with its entity's icon, a prefab's root a row of its own, RootLabel -: clicks with
                              ctrl and shift, the arrows, F2, drag to move, a menu and keys - ClickCall and TryDropCall say what
                              they ask; operators run after the rows are walked; Create Prefab, NewPrefabPath; an entity made active elsewhere is
                              shown), Inspector (the active entity: its name, its components' fields as Values by
                              kind - FieldInfo's angle, slider, colour, mAssetKind for the asset picker, mChoices for
                              a name's list -, what an instance has otherwise than its prefab told apart - Marked -,
                              an entity
                              field taking a row dropped from the tree, a script's props from its file - set ones
                              apart -, add - a menu a category, ComponentsToAdd; a filter finds a name or a category -, remove, revert to and apply to the prefab; every edit property.set, a
                              drag one history group however many frames - Settle closes it -; a material's base or
                              shader, flags and its shader's parameters - own, its base's or the default; data.set -;
                              a graph's entry, parameters and the state or transition selected on its canvas;
                              a script's self while a game plays, read only - LiveSelf -;
                              a file picked in the assets panel - Inspect: its kind, its error, its importer's
                              settings, asset.set_import -, until the documents' selection changes; TryWhere for
                              tests),
                              ThumbnailService (the pictures of models - three quarters, the standard material -, materials - a ball - and prefabs - put together in the studio, framed on all their models, taken apart -: Request( asset ) gives a ThumbnailHandle, TryGet a picture once it is drawn, a few a frame in a studio world of its own - Pump -, kept in .bubble/thumbnails keyed by the import's .key files, drawn again when the asset, a material's base, shader or texture, or anything a prefab names reloads; RenderView::SetBackground for its grey), AssetsPanel (the project's folders and files as tiles - a texture's picture in its proportions, a model's or a material's from the ThumbnailService, any other kind's icon: FileIcon -, each kind's colour - EditorColor::cKind*, KindColor - a stripe under its tile and a square before its row, as Unreal's content browser marks them, a slider for their size, or as rows - kinds, import errors -, a file dragged
                              out as cAssetPayload to a field, the tree or the viewport, a level or prefab opened at a
                              double click - a material or a graph too -, anything else handed to the system;
                              TakePicked - the file a click picked, for the inspector -; a texture's picture small
                              beside its name - SetThumbnail, the editor's GPU copies -; new folders - MakeFolder,
                              the panel's until a file goes in -; new assets from templates,
                              rename, delete; an entity dropped in from the tree a prefab there;
                              TryPlaceAsset: a prefab or a model - its materials taken out the first time - into the
                              scene, one step), Editor
                              (the dock space, the menu - New Level, Save As, Build Game and Build for Web:
                              project.build, .bubble/game and .bubble/game_web -, the scene's tree and the viewport
                              with a tab a level or a prefab - the scene active last, Workspace::TryShownScene -, a
                              window of its own for each material - its preview - and graph - its canvas -, docked
                              beside the viewport the first time; the inspector, undo and save follow the document
                              turned to last; the assets, the log; Play, Pause, Step, Stop on the menu's bar - Ctrl+P
                              -, the game's input - Handle, first: the editor's UI going without the game's keys and its
                              held, hidden mouse - and held cursor while it has the viewport, Shift+F1 or a
                              click elsewhere taking them back; quitting with documents not saved asks - save all,
                              lose them, stay -; operators alone change anything), McpServer (the Model Context
                              Protocol for agents: Streamable HTTP on 127.0.0.1 alone, one JSON reply a request, a
                              web page's Origin refused; its own thread on the sockets, the tools run on the main
                              thread by Serve between frames; McpProtocol - the JSON-RPC apart from the sockets -),
                              EditorMcpTools (editor_state, scene_tree, get_entity, set_field - JSON as files write
                              it, by the field's type -, list_operators, run_operator, run_lua, list_assets,
                              read_log; ViewportScreenshotTool: the viewport's picture shrunk, a PNG in base64; PlayTool,
                              on agent_play - AgentPlayer: the game played as a player would, by fixed steps as fast as
                              they go: actions, keys, clicks and letters laid out in time, by whatever they are bound to -;
                              values watched, the log, pictures by the game's camera or from beside an entity; between
                              calls the game is held - PlaySession::SetHeld -, play.pause gives it to the person; a moment
                              kept is the orders up to it, gone back to by playing them over, so libraries' state and
                              coroutines are as they were -; started by
                              --mcp or the preferences, moved or stopped as they change). RecentProjects
                              (recent.json beside editor.json: the projects opened, the last first) and
                              TryCreateProject (a folder with project.bubble, levels/main.scene, .gitignore);
                              ProjectPicker (the start window: recent projects - one gone shown so -, Open Project:
                              its project.bubble through Platform::ChooseFile - SDL's dialog, answered in Poll - or
                              typed, New Project; TryProjectRoot: a project.bubble or its folder). main.cpp is
                              bubble_editor [project.bubble] [--open path]... [--play] [--mcp
                              [port]] [--frames N] [--screenshot file.png], the desktop alone: no folder, the start
                              window; File > Close Project goes back to it (asked first as quitting is); the start
                              window and each project an ImGui context of their own, made again between frames, a
                              project's layout in its .bubble/editor_layout.ini
projects/demo/                bubble_demo, on the engine alone (never import or editing) - the web's build too -: a
                              scene made in code - boxes of a few materials, one its own WGSL, the sun, a lamp - drawn by the
                              Renderer and played by scripts compiled in memory on physics: the red box - a character
                              controller - walks by move_x and move_z, jumps with a blip, throws crates (a prefab
                              spawned on E), two boxes tumble, the camera follows, a HUD - a button dropping a crate,
                              a slider for the sounds' volume - takes the input over it,
                              a pad chimes and lights up when it is reached (progress, the autosave slot in
                              Platform::TrySaveFolder); a touch or click picking what it lands on;
                              `--frames N` quits after N frames, exit code 0
projects/game/                bubble_game, on the engine alone: a built game's executable, playing the game.pak beside it;
                              errors in a box, log.txt beside the saves; --frames, --screenshot, --timings; on the web a
                              script and a .wasm for the page web/index.html: game.pak fetched with a bar, saves in IDBFS,
                              Escape given to the game though the browser keeps it, ?level=. main returns there before the
                              first frame (Platform::Run), so what a frame uses is not on the stack
projects/runner/              bubble_runner <project.bubble> [--frames N] [--screenshot file.png] [--timings] [--import-only]
                              [--build [folder] | --build-web [folder]], on the
                              engine and import, the desktop alone: a project's game run from its folder - project.bubble's
                              start level and actions, its sources imported into .bubble/imported as it starts and
                              again as they change, the scripts checked against .bubble/bubble.d.luau (written there
                              for a language server too), the Game service's cursor, quit and another level - a world of its own -; the sandbox is played
                              with it
projects/tests/               doctest; folders follow the engine's, import/, editing/ and editor/; log_watch.hpp (what was
                              logged); animation/skinned_model.hpp (a skinned .glb made in code: two joints, three
                              clips); ui/test_font.hpp (a TrueType font made in code: a few glyphs, a kerning pair); render/render_fixture.hpp (a project in memory, the GPU, the renderer, frames
                              drawn and read back); render/reference_image.hpp + render/reference/*.png (pictures
                              checked with a rasterizer's tolerance; BUBBLE_UPDATE_REFERENCES=1 writes them anew, a
                              failing one goes beside the tests' binary); import/docs_test.cpp (docs/ against the
                              engine); deps/ tests deps (luaubind too)
docs/                         for whoever makes games with the engine: components.md, written by the engine from its
                              descriptions, and guides in Russian by task (lighting, decals, grass, particles, physics, triggers, scripts, game mechanics,
                              animation, navigation, network, sound, ui, localization, player settings) with recipes
```

## Style

`STYLE.md` is the rule book - read it before writing code. The essentials:

- **Errors.** Nothing there and that is normal: `opt` / `OptRef`. Can fail
  and someone should hear why: `expected<T, E>` with a message a person can
  act on (what is wrong, what there is instead). Cannot happen if the code is
  right: `logic_error`, never caught to carry on; the engine's own
  costly invariants: `BUBBLE_ASSERT`, debug only. Context is added once per
  level on the way up; the code that stops an error logs it, once, and does
  not return it again. No error codes, bool + out-param or null for "failed".
- **Names.** Types and functions `PascalCase`, members `mName`, statics
  `sName`, constants `cName`, files `snake_case`. Everything a user sees -
  components, fields, Luau API, operators, files - is `snake_case`.
- **Formatting.** Four spaces, braces on their own line, spaces inside
  parentheses: `Foo( a, b )`. `and`, `or`, `not`. 120 columns.
- **Build time.** Code goes in the `.cpp` by default; a template goes in a
  header when it has to, and stays there when moving it out would take
  contortions - a balance of reading and compiling.
- **No `std::`.** The standard library comes through `bubble/types`
  (`string`, `vector`, `hmap`, `opt`, `expected`, `unexpected`, `function`,
  `format`, `OsPath`, `Ref`, `u32`...); a missing name is added there as a
  `using`. Left as `std::`: `move`, `forward`, `hash` specializations, the C
  library at a C boundary.
- **Pointers.** Owning: `Scope`/`Ref`; a shared asset: `AssetRef<T>`. A link to something that outlives you:
  `T&`. A link to something that can go away: `Handle` from a `SlotMap`.
  Maybe-missing results and parameters: `OptRef<T>`, never a member. Raw
  pointers only at a C API boundary inside the low layers.
- **`Id` vs `Handle`.** `...Id` is saved (`AssetId`); `...Handle` is a
  run-time link with a generation, never written to a file. A variable that
  links says what and how: `scriptHandle`, `mInstanceHandle`, `assetRef`,
  `assetId`; a bare `handle` only in generic code like `SlotMap`.
- **`Maybe` and `Try`.** A variable, parameter or member of type `opt`, `OptRef`
  or `expected` ends in `Maybe`: `const auto lightMaybe = scene.TryGet<Light>( entity )`.
  A function returning `opt`, `OptRef`, `expected` (or an `AssetRef`/pointer that may
  be empty) is `Try...`: `TryGet`, `TryFind`, `TryFrom`, `TryLoad`; a plain `Get`/`As`
  always has a result (missing is a `logic_error`).
- **Comments** say why, in plain sentences, at the density of the code around
  them. No commented-out code.
- **Strings** are UTF-8 in `string`; identifiers ASCII; never build an
  `OsPath` from a `string` (use `PathFromUtf8`).
- **No globals** besides the log, the profiler and the Name table. **No migration code.**
  **Profiling** through `bubble/core/profile.hpp` macros only.
- **Tests**: doctest, named as sentences, in the folder that mirrors the
  code; error messages checked by their text; Luau tests check the stack is
  balanced (`lua_gettop( L ) == 0`).

## Working rules

- Commit and push only when asked.
- Scripting work: use the `bubble-scripting` skill.
- A feature is done when it is documented. A new component has a `Note`, each of
  its fields an `mTooltip` with its units (a test asks for both), and
  `docs/components.md` is written anew with `BUBBLE_UPDATE_REFERENCES=1`; the
  guide in `docs/` it belongs to says when to use it, with a recipe. In guides,
  code goes in ` ```luau `, ` ```json mat ` and ` ```json anim ` blocks and fields
  are named `component.field`: a test checks both against the engine.
