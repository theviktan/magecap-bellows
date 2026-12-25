# MageCap Bellows roadmap

Where the engine stands today, what it needs to compete with Godot, and how 2D games, the
ForgeScript language and MageCap Forge fit in. Written November 2026 against Godot 4.7.2 (current
stable) and Godot 4.8 (beta); updated November 24, 2026, after 0.6.0 shipped, with Ron's
priorities (section 2), and November 28, 2026, with the feature checklist (section 8). This is a
planning document: update it as milestones land.

## 1. Where Bellows stands against Godot

Godot is a mature engine with a large contributor base: 4.7 alone shipped 1,265 fixes from 309
contributors, and 4.8 has passed 1,500 fixes since 4.7. Bellows cannot out-feature it in the short
term. It can compete by being excellent at a focused set of things and by offering what Godot does
not: an editor built to be driven by AI agents, a natural-language scripting language, and tight
integration with MageCap Forge.

| Area | Godot 4.7 / 4.8 | Bellows 0.11 | Gap |
|------|-----------------|---------------|-----|
| 3D rendering | Forward+/Mobile/Compatibility renderers, SDFGI/VoxelGI/lightmaps, AreaLight3D, HDR output, SSR, volumetric fog, decals, texture streaming (4.8), contact shadows (4.8) | PBR, IBL, directional/point/spot/sky lights, cascaded soft shadows with contact shadows, SSAO, bloom, tonemapping, FXAA, transparency, unlit materials, up to eight UV maps, texture filtering and wrap modes, frustum and occlusion culling, LOD, instanced drawing, camera-relative rendering, terrain, decals; CPU and GPU particles, trails, beams and effect shapes with dissolve and distortion; fog and TAA, screen-space reflections, area lights, upscaling, HDR output, baked global illumination and reflection probes, mesh debris and an effects editor, paths with meshes and spawners, voxel terrain, textures and meshes scripts build | Lightmaps and large-world coordinates (0.12); texture streaming, foliage, water and a shader graph (0.13) |
| 2D | Full 2D engine: sprites, TileMapLayer, 2D lights/shadows, 2D physics, Line2D, polygons, parallax, one-way collisions | Sprites (regions, nine-slice, sorting layers, pixel art), 2D cameras (zoom, pixel perfect, follow, limits), 2D physics (Box2D: bodies, box/circle/capsule colliders, triggers, raycasts), tilemaps (tilesets, solid tiles, Tile Palette painting), sprite animation (Sprite Frames clips, SpriteAnimator), auto-tiling (terrains), animated tiles, one-way platforms (bodies and platform tiles, drop-through), the 2D view's grid snapping, rulers and guides, the Inspector's sprite slicer | 2D joints, polygon colliders, 2D lights, Line2D, polygons and parallax (0.12) |
| Game UI | Control nodes, containers, themes, RichTextLabel, auto-fit fonts (4.8), accessibility (AccessKit) | Canvases, anchored rects, panels, images, buttons, toggles, sliders, dropdowns, text inputs, scroll views, layouts, MSDF text, theme files (with sounds, text styles and tooltips), a game-wide theme switched at run time with fades, built-in MageCap, Light and Dark themes, a theme editor, Main Menu and HUD templates, a UI view in the editor, rich text (Godot-style tags, links, effects, text that types itself out), accessibility (text size, color-blind filter, High Contrast theme, subtitles, reduce motion, rebindable controls and a Controls Screen, screen readers through AccessKit) | Auto-fit fonts (0.12) |
| Animation | AnimationPlayer/Tree, skeletal animation, blend spaces, IK (4.6), tweens with signal waits (4.7) | Skeletal animation (GPU skinning) and node animation, clip crossfades, Animator with preview, layers, blend spaces, state machines, root motion, IK, ragdolls, animation events, timelines, retargeting, bone attachments, tweens | None of the earlier ones; Godot's tools are older and more polished |
| Physics | Jolt (default since 4.6), Godot Physics 2D | Jolt 3D, Box2D 2D, triggers, raycasts, shape casts and overlaps, joints with limits, motors and breaking, a Character Controller, physics interpolation | Cloth and soft bodies (0.13) |
| Navigation | Navmesh, agents, avoidance | Recast/Detour navmesh baking, path queries, Nav Agents with avoidance, navigation links (jumps, ladders), runtime rebaking of an area on worker threads | None of note |
| Audio | Buses, effects, streams, spatial audio | 2D/3D sources, listener, one-shots, streaming of large files, a mixer with the game's own buses and effects (reverb, filters, delay, compressor, limiter) | None of note |
| Scripting | GDScript (with LSP, debugger, refactoring), C#, GDExtension (C/C++/Rust) | ForgeScript and Python 3.13 on one API, hot reload, script events, LSP, refactoring, a debugger with conditional breakpoints, log points and Watch | Native plugin API (a major release) |
| Editor | Docks, scene tabs, inspector, Asset Store (4.7), runtime 2D manipulation (4.8), symbol renaming (4.8), profiler, remote scene tree | Docked editor, inspector, content browser, console, undo, play mode, prefabs, Project Manager, built-in Script Editor, agent server, CPU and GPU profiler, Hierarchy groups | Level blockout (CSG, 0.14); multiple scenes and a frame debugger (later); plugin API and asset store (major releases) |
| Platforms | Windows, macOS, Linux, Android, iOS, Web, XR (Android XR, Steam Frame), visionOS (4.8) | Windows, Linux (Vulkan); export for the editor's own platform only | Web, Android, macOS and iOS, consoles, XR (major releases) |
| Other | Multiplayer, localization (pseudolocalization in 4.8), input map, resources, signals | Prefabs, JSON scenes, input actions, gamepads, export, a Windows installer with updates from inside the editor | Localization, video playback, Steam integration (later); multiplayer (a major release) |
| AI automation | None built in | Agent server, `bellows.editor` API, CLI, skills | Bellows leads |

## 2. Ron's priorities (decided November 24, 2026)

After 0.6.0, Ron set what Bellows needs to compete with the other engines:

1. **Platforms:** Windows, Linux, mobile and Web now. macOS and consoles come later.
2. **2D and 3D:** Bellows must make 2D games as well as 3D ones (section 3).
3. **Particles and decals:** wanted (section 7, 0.7).
4. **Performance tools:** a must: profilers first, then the systems that keep large scenes fast.
5. **Lighting and quality:** wanted: global illumination, reflections, fog, area lights, temporal
   anti-aliasing and upscaling, HDR output.
6. **Ecosystem** (documentation site, tutorials, community): later, once Bellows can compete with
   the other engines on features.

## 3. Supporting 2D games

2D is a parallel engine inside the engine. Recommended order:

1. **Sprite renderer** - a batched quad renderer (one draw per texture atlas) with an orthographic
   2D camera, sorting layers and order-in-layer, nine-slice sprites, and pixel-perfect mode.
   Components: `SpriteRenderer`, `Camera2D` (follow, limits, zoom, shake).
2. **Text** - MSDF font atlases so text stays sharp at any size; shared with the game UI.
3. **2D physics** - Box2D v3 (MIT) as a second physics world: rigid bodies, box/circle/capsule/
   polygon colliders, one-way platforms, joints, raycasts, triggers.
4. **Tilemaps** - tilesets with per-tile collision, auto-tiling (terrain rules), animated tiles,
   multiple layers, and a tile painting mode in the editor.
5. **Animation** - sprite-sheet animation clips (`SpriteAnimator`) and a general property
   animation timeline that 3D can share.
6. **2D lighting** - point/spot lights for sprites with normal maps and soft shadows from
   occluders; particles (CPU first, GPU later).
7. **Editor 2D mode** - a 2D viewport with snapping, rulers and guides, a sprite slicer, and a
   tilemap painter. The same scene format holds 2D and 3D entities; `Transform` stays 3D (Z is the
   draw depth), which keeps one entity model.
8. **Templates** - platformer, top-down, puzzle (Tetris-style) starter projects, plus a FeatureTest2D
   project that tests the whole 2D API like FeatureTest does for 3D.

## 4. Becoming an engine an AAA studio could use

Large studios rarely switch engines; the realistic path is indie and AA studios first, while
building the foundations bigger teams require:

* **Performance architecture** - a job system (multi-threaded scene update, culling, physics and
  asset loading), GPU-driven rendering with frustum/occlusion culling and LOD, texture and mesh
  streaming, large-world (double-precision) coordinates.
* **Direct3D 12 on Windows** - NVRHI already supports D3D12, so a second backend is mostly
  shader compilation (DXC/Slang) and testing. Godot 4.6 made D3D12 its Windows default.
* **Asset pipeline** - an import step (source files to optimized, cached runtime formats), stable
  asset IDs instead of paths, dependency tracking, a derived-data cache shareable across a team, and
  packed archives for shipping.
* **Team workflows** - prefab variants and overrides, nested prefabs, text formats that merge
  cleanly in Git, Git LFS/Perforce awareness, multi-user scene locking.
* **Extensibility** - a stable C API / plugin SDK (like GDExtension) for native modules, and an
  editor plugin API (custom panels, inspectors, importers, gizmos).
* **Tooling** - CPU/GPU profiler (Tracy is BSD-licensed), memory tracker, frame debugger,
  script debugger with breakpoints, crash reporting with symbol upload.
* **Platforms** - Web (a WebGPU backend, which NVRHI doesn't have, plus a Web build of Python), Android
  (Vulkan, which NVRHI already uses), macOS and iOS, consoles and XR are the major releases (Ron,
  December 23, 2026), their numbers not chosen yet; Web was planned for 0.11 and moved so 0.11 could
  ship sooner. iOS needs Metal (MoltenVK) and Apple's tools, which run only on a Mac, so it lands
  with macOS. Console SDKs are under NDA: studios typically license them, so console support means
  a private, partner-only branch.
* **Release discipline** - semantic versioning, LTS branches, migration guides, CI on every
  platform (already started in `.github/workflows/ci.yml`), a public issue tracker, and a real
  documentation site.

A business decision belongs here too: an open-source license (Godot is MIT) attracts contributors
and trust; a commercial license with source access funds development. Decide before inviting
outside contributors.

## 5. ForgeScript

Goal: ForgeScript is to Bellows what GDScript is to Godot - the flagship, easiest way to write game
logic, with an English-like style. Python stays fully supported alongside it, the way Godot offers
both GDScript and C#: each script file is either `.forge` or `.py`, and a game can mix them.

### Where it stands

The language itself is done and lives in `ForgeScript/` (guide: `docs/ForgeScript/LanguageGuide.md`):
variables and constants, text with `{interpolation}`, lists, maps, vectors, functions and closures,
**phrases** (`phrase heal (target) by (amount)`), **kinds** (classes) with inheritance, events
(`when hit by damage`, `trigger`), tasks (`wait 2 seconds`, `wait until ready`, `start patrol()`),
`try`/`catch`/`fail`, `use` for modules, a garbage collector, friendly compile and runtime errors,
the `forgescript` command line tool (runner, checker, interactive prompt) and a VS Code grammar.
It is covered by `ForgeScriptTests` (every test script also runs with the garbage collector on every
instruction) and is clean under AddressSanitizer and UndefinedBehaviorSanitizer.

ForgeScript now runs in the engine: `.forge` files attach to entities with the Script component,
receive the lifecycle and physics events, show their top-level settings in the Inspector, report
errors with file and line in the Console, and are edited in the editor's Script Editor.
`FeatureTest.forge` checks the engine API from ForgeScript in the FeatureTest scene. What is left is
the ForgeScript-only engine phrases (item 3 below), so scripts can read like the target:

```forge
# The target: an entity script written in ForgeScript.
set speed to 5

when update with delta
	if key "W" is down then
		move self forward by speed * delta
	end
end

when collided with other
	if other's name is "Spikes" then
		play sound "Audio/Hurt.wav"
		self.destroy()
	end
end
```

### Architecture (decided November 2026)

1. **Own virtual machine.** ForgeScript compiles to bytecode for its own VM (`ForgeScript/Source`),
   not to Python. That is what makes `wait`, tasks, events and plain-English runtime errors work
   naturally, and lets games that use only ForgeScript ship without a Python runtime later.
2. **One description of the engine API, two languages.** Today the API is written once, by hand,
   for pybind11. It is now a shared **script API description** (`Scripting/ScriptApiDefinition.h`):
   every type, property, method and function is described once with typed C++ lambdas, and two
   binders turn it into the Python module and the ForgeScript bindings. Names are the
   same in both languages (`entity.transform.position`, `rigid_body.add_force(...)`), so docs,
   examples and `FeatureTest` coverage carry over, and a new engine feature appears in both
   languages from one change.
3. **ForgeScript extras on top.** Engine phrases (`move (thing) toward (target) by (amount)`,
   `play sound (path)`, `key (name) is down`) are thin wrappers registered for ForgeScript only.
4. **Engine integration.** `ScriptComponent` accepts `.forge` or `.py`; one ForgeScript module per
   scripted entity with `self` bound to the entity; lifecycle callbacks map to events
   (`on_create` -> `when created`, `on_update(dt)` -> `when update with delta`,
   `on_fixed_update(dt)` -> `when physics update with delta`, `on_destroy` -> `when destroyed`,
   collisions and triggers -> `when collided with other` / `when collision ends with other` /
   `when entered by other` / `when exited by other`); script variables become Inspector fields;
   errors go to the Console with file and line; scripts recompile when edited.
5. **Tests.** Registry unit tests, ForgeScript binding tests, and a `FeatureTest.forge` that mirrors
   `FeatureTest.py`, so the whole API is proven from both languages.

### Next steps

1. Done: the script API is described once (`Scripting/ScriptApiDefinition.h`); the Python module
   is built from it without any change to the Python API, and the ForgeScript binder
   (`Scripting/ForgeScriptBindings.cpp`) exposes the same API to ForgeScript.
2. Done: `.forge` support in `ScriptEngine` and the Script component (`Scripting/ForgeScriptRuntime`),
   lifecycle and physics events, Inspector fields from top-level `set` lines
   (`ForgeScript::FindScriptVariables`), `FeatureTest.forge`, and `docs/ScriptingAPI.md` in both
   languages.
3. Done: editor support (the Script Editor with ForgeScript highlighting and checking, new
   ForgeScript scripts from templates, Attach Script). Next: the ForgeScript engine phrases
   (`move (thing) toward (target) by (amount)`, `play sound (path)`, `key (name) is down`).
4. Language additions that make game code easier: "did you mean ...?" suggestions for misspelled
   names, warnings for variables set but never used, default parameter values, a `match`
   statement, task handles (`set t to start patrol()`, `stop t`), whole numbers and bit flags,
   JSON, `finally`, enums.
5. Tooling: a ForgeScript Language Server (completion, hover docs, go-to-definition, diagnostics,
   rename), the TextMate grammar in the Bellows script editor, a formatter, and a debugger through
   the Debug Adapter Protocol.

## 6. MageCap Forge integration

Bellows already has the hard part: a local, token-protected agent server that can run code,
read logs and take screenshots (`docs/EditorAutomation.md`). Forge integration builds on it:

1. **Forge Link for Bellows** - the sixth Forge Link engine. Forge connects to the running
   editor's agent server (port and token from `AgentSession.json`), so no add-on install is needed
   in Bellows. Engine description in Forge's project picker: "MageCap Bellows - MageCap Games'
   own 3D engine with Python and ForgeScript."
2. **Assay (playtests)** - a "Report bug" action in Bellows (and a hotkey in exported games)
   that sends the scene, selected entity, camera position, recent log lines and a screenshot
   (`capture_window`) to Assay; Assay links back so a click opens Bellows at that spot.
3. **Chisel and Whetstone (code)** - ForgeScript support through the ForgeScript Language
   Server: highlighting, completion and real diagnostics, with Whetstone's hints built on the
   compiler's error messages (works offline, no AI needed). Python scripts get the same through a
   standard Python language server.
4. **Anvil (tasks)** - cards can reference entities, scenes and scripts by Bellows IDs; Forge can
   ask Bellows to focus them.
5. **Ember (AI)** - Ember drives Bellows through the agent server the same way Claude does today
   (`.claude/skills/bellows-make-game`), so "make me a Tetris clone" works from inside Forge.
6. **Sightglass (stats)** - an optional analytics hook in exported games (events, session
   length) that Sightglass can import.

## 7. Sequence

Shipped:

| Release | Contents (from `docs/ReleaseNotes`) |
|---------|----------|
| 0.3 | ForgeScript scripts in the engine, the Script Editor, materials (0.3.0); ForgeScript 1.2 (0.3.1); MSDF text, the first game UI, saving, crash reports (0.3.2) |
| 0.4 | The UI view and other editor UI tools, more game UI, pausing the game, ForgeScript 1.5, security fixes |
| 0.5 | Keeping entities across scenes, turning models that face the other way, safer delete and rename in the Content panel, damaged files no longer crash, ForgeScript 1.6 |
| 0.6 | Tweens, tags, skeletal animation, navigation, `field changed`, camera shake, data files, glTF samplers and unlit materials, Script Editor refactoring and a debugger with conditional breakpoints and Watch, ForgeScript 1.7 |

Planned, from Ron's priorities (section 2). Ron confirmed this order, with iOS waiting for macOS, on November 24, 2026 ("Yes the order you have is perfect."):

The releases after 0.11 can be rearranged (Ron, December 23, 2026): a piece of work finished in full
before its planned release (custom shaders, say) can ship sooner, and a release that needs more time
can move later.

| Release | Contents |
|---------|----------|
| 0.7 | **Performance tools and effects:** a CPU and GPU profiler (Tracy is BSD-licensed) with frame stats in the editor; particles (CPU first, GPU later) and decals; the Windows installer and updates from inside the editor. **Visual effects made in Bellows** (Ron, November 28, 2026: building blocks first; then, the same day, release 0.7 after trails, beams and effect shapes): richer particles, trails and ribbons, beams, effect shapes with effect materials |
| 0.8 | **2D and the animation pipeline** (Ron, November 28, 2026: "I do want to get the 2D and Animation pipeline done as soon as possible"; releases may bundle several parts, as Forge's do). Editor redesign steps 5 and 6 first. **2D:** sprites, Camera2D, Box2D physics, tilemaps, sprite animation, a 2D editor mode and 2D templates (section 3). **Animation:** a state machine, blend spaces, IK, an animation timeline, ragdolls, layers and masks, root motion, animation events, retargeting. **Gameplay essentials:** a character controller, physics joints, shape casts and overlap queries, physics interpolation, entity fields for scripts, and the entity Active switch. **For Sapience** (Ron, December 5, 2026): game speed and per-material colors. Mesh debris and the Effects editor, moved here from 0.7, moved on to 0.9 the same day |
| 0.9 | **Large worlds and performance** (Ron, December 8, 2026, for his city builder): instanced drawing of thousands of copies, camera-relative rendering, terrain, LOD and occlusion culling, a job system; plus GPU particles, navigation links and runtime rebaking, glTF animations on parts that aren't skinned, and ForgeScript threads (December 9). Built in that order, each usable on its own. The visual effects and lighting rows moved on to 0.10 the same day |
| 0.10 | **Making and shipping mid-size games** (Ron, December 12, 2026: "0.10 is going to be a big one"): **lighting and quality:** fog and temporal anti-aliasing first, then screen-space reflections, area lights, upscaling, HDR output and global illumination; an asset import pipeline with packed game files; nested prefabs and prefab variants; audio bus effects; splines and paths; **visual effects, continued:** mesh debris with physics and the Effects editor with `.beffect` assets. Also in 0.10: a project setting that turns off Alt+Enter and F11 (done) |
| 0.11 | **Game UI:** themes, rich text, accessibility; script-writable textures, dynamic meshes and voxel terrain. **Custom shaders**. Web was moved to the major releases by Ron on December 23, 2026 |
| 0.12 | **2D and big worlds** (Ron, December 23, 2026): auto-fit fonts, parallax, Line2D and 2D polygons, 2D joints and polygon colliders, 2D lights and shadows, large-world coordinates, lightmap baking |
| 0.13 | **Nature and materials** (Ron, December 23, 2026): water, foliage and grass, cloth and soft bodies, texture streaming, a shader graph |
| 0.14 | **Level blockout** (Ron, December 23, 2026): CSG. Later releases are added as what's needed soonest becomes clear |
| 1.0 | Stable API, migration guides, LTS policy; then the ecosystem (documentation site, tutorials, community) |
| Major | **Major releases** (Ron, December 23, 2026), numbers not chosen yet: Web, Android, macOS and iOS, consoles, VR and AR, multiplayer, Direct3D 12, the editor plugin API, a native plugin SDK, an asset library |
| Later | Not yet in a release: gamepad touchpads and gyros, kind and contract fields for scripts, localization, video playback, floating editor views, Steam integration, multiple open scenes, a memory tracker and frame debugger |

Each row's features are listed one by one in section 8, which CI holds every release to.

### Editor redesign

Ron chose design F, "Bellows: its own personality", on November 25, 2026 ("Awesome, we are going
with F"), on the "MageCap Bellows Editor Redesign" canvas. Its rules: MageCap's navy surfaces,
shared with MageCap Forge; the ember accent only for the selection and Play, everything else neutral;
a hovered row never looks like a selected one; plain wording ("Running", not "Stoked"); "MageCap
Bellows" as the name everywhere. The work lands in steps, alongside the 0.7 features, each one
tested and shown to Ron against the design:

1. **Theme tokens** (0.7): the navy palette, neutral toggles and primary buttons, the warm
   selection, rounder fields and tabs, the "MageCap Bellows" title.
2. **Title bar and icon rail** (0.7): the search box (Ctrl+K) for commands, entities, scenes and
   scripts, the project and scene with the unsaved dot, the ember Play button (it moves into the
   viewport toolbar in step 4), Export game; Scene, Script, Profiler and Content on a rail at the
   left, Settings at its foot. Animation joins the rail when the editor has an Animation workspace.
3. **Panels** (0.7): rounded panels with gaps and grips between them, the panel headers, the warm
   selection in the Hierarchy and Content panels.
4. **Viewport** (0.7): one floating toolbar (tools, snapping, space, Play), the orientation gizmo, the
   CPU/GPU readout, a faint selection glow with an off switch in the View menu; it also moves the
   toolbar off the game's own UI.
5. **Inspector** (0.8): compact X/Y/Z drag fields, the uniform-scale lock, switches, and the ForgeScript
   card with the script inline (Open in Script, Debug).
6. **Content and status bar** (0.8): asset previews with type badges; the frame-time graph and plain
   status text.

## 8. Feature checklist

Every feature Bellows still needs, with the release it's planned for and where it stands. Ron asked
on November 28, 2026 for the features no release had picked up to be added "so it's never forgotten
again and worked through correctly and professionally". The rules:

* A feature found missing gets a row here before any work on it, with the release Ron agrees to.
* A row moves to another release only by Ron's decision, written in its Notes with the date.
* A row is **Done** only when the feature is merged with its tests and docs; its Notes name the
  commit.
* `Tools/CheckRoadmap.py` reads this table: the `RoadmapChecklist` test checks every row is well
  formed, and when a version is tagged, CI refuses to publish the release while any row planned
  for that version isn't Done.

Statuses: Planned, In progress, Done. Releases: a version (0.8, 1.0) or Later.

<!-- checklist:start -->
| Feature | What it means | Release | Status | Notes |
|---------|---------------|---------|--------|-------|
| CPU and GPU profiler | View → Profiler: frame times and each render pass's GPU time | 0.7 | Done | 0.7 profiler parts 1 and 2 |
| Particles | Particle Emitter on the CPU | 0.7 | Done | 50b2b52 |
| Decals | Images projected onto surfaces | 0.7 | Done | 1e0354e |
| Installer and updates | Per-user setup program; updates from inside the editor | 0.7 | Done | a3c81a0, Audit 21 fixes 7516f8a |
| VFX 1: richer particles | Curves, gradients, facings, spin, flipbooks, swirl, ring and line shapes | 0.7 | Done | ab98bc3 |
| VFX 2: trails and ribbons | Strips that follow a moving point: slashes, comet tails, spell streaks | 0.7 | Done | Trail component, 5cbd723 |
| VFX 3: beams | A strip between two points or along a raycast, scrolling and glowing: lasers, lightning, tethers | 0.7 | Done | Beam component (point, entity and raycast ends, lightning wobble) |
| VFX 4: effect shapes and materials | Rings, cones, domes, slash arcs and swirls with scrolling, edge fade, dissolve and distortion: portals, shockwaves, shields | 0.7 | Done | EffectShape component (shapes, slices, cycle, scroll, edge fade, rim, dissolve, distortion, presets) |
| VFX 5: mesh debris | Mesh particles with physics, and dust where they land: rock smashes | 0.10 | Done | Moved from 0.7 by Ron, November 28, 2026 ("complete Trails and ribbons, beams and effect shapes and materials and then release 0.7"), then from 0.8 to 0.9 by Ron, December 5, 2026, for what Sapience needs ("let's go with everything you mentioned and option A"), then from 0.9 to 0.10 by Ron, December 8, 2026 ("We will do it for 0.8.2", then his picks: camera-relative rendering now, the city-builder order, meshoptimizer for LOD, and 0.9 as the large-worlds and performance release); moved from 0.10 by Ron, December 12, 2026: "0.10 should now be 1-4 and Splines"; moved back to 0.10 by Ron, December 12, 2026 ("Add the lighting and quality back into it as well as mesh debris and effects editor"). Ron, December 16, 2026: a Mesh look on the Particle Emitter (its other settings still apply); per emitter, light collisions (chunks bounce and rest without pushing anything) or full rigid bodies; chunks from a list of models picked at random, or from a model's parts flying apart; where a chunk first lands, a dust puff, a sound and a 'debris landed' script event. Marked Done by Ron, December 16, 2026: ParticleEmitter look, meshes, mesh_parts, collision (light, full), dust, landing sounds, `debris landed`, 6dcc237 |
| VFX 6: Effects editor | `.beffect` assets: layers on a timeline, a looping preview, starter effects, `play effect` from scripts | 0.10 | Done | Moved from 0.7 by Ron, November 28, 2026 ("complete Trails and ribbons, beams and effect shapes and materials and then release 0.7"), then from 0.8 to 0.9 by Ron, December 5, 2026, for what Sapience needs ("let's go with everything you mentioned and option A"), then from 0.9 to 0.10 by Ron, December 8, 2026 ("We will do it for 0.8.2", then his picks: camera-relative rendering now, the city-builder order, meshoptimizer for LOD, and 0.9 as the large-worlds and performance release); moved from 0.10 by Ron, December 12, 2026: "0.10 should now be 1-4 and Splines"; moved back to 0.10 by Ron, December 12, 2026 ("Add the lighting and quality back into it as well as mesh debris and effects editor"). Marked Done by Ron, December 16, 2026: `.beffect` layers (particles, mesh debris, trails, beams, effect shapes, lights, sounds, camera shakes), the effect tab, 14 starter effects, the Effect component, `play_effect`, `play_effect_on`, `effect finished`, 511528d, 79cf986 |
| Game speed | `set_time_scale`: the whole game faster or slower (0.05x to 32x), and `step_paused` for a paused game | 0.8 | Done | Added by Ron, December 5, 2026, for Sapience's time controls. `set_time_scale`, `time_scale`, `step_paused`, 33a8f51 |
| Per-material colors | One material of a model colored for one entity (`set_material_color`, the Inspector's Material Colors), saved with the scene | 0.8 | Done | Added by Ron, December 5, 2026, for Sapience's goblin colors. `set_material_color`, `material_color`, `material_names`, the Inspector's Material Colors, 33a8f51 |
| Redesign step 5: Inspector | Compact X/Y/Z fields, uniform-scale lock, switches, the ForgeScript card | 0.8 | Done | Component cards, axis fields, scale lock, switches, script card, 0735784 |
| Redesign step 6: Content and status bar | Asset previews with type badges, the frame-time graph, plain status text | 0.8 | Done | Model and material previews (cached), type badges, frame-time graph, version in the status bar |
| 2D | Sprites, Camera2D, Box2D physics, tilemaps, sprite animation, 2D editor mode, 2D templates (section 3) | 0.8 | Done | Part 1 done: SpriteRenderer (regions, pivot, flips, nine-slice, sorting layers, picking), Camera2D (zoom, pixel perfect, follow, limits), and 2D projects (added by Ron, November 29, 2026: "when opening Bellows and creating a new project just like how it has 3D the user should also be able to pick 2D"): New Project's 3D or 2D, the 2D Starter, the editor's 2D view. Part 2 done: Box2D 3.2 physics (RigidBody2D; box, circle and capsule colliders; triggers; collision events; raycast_2d; interpolation; Create → 2D → Physics Box and Platform). Part 3 done: tilemaps (TileSet assets with solid tiles, TileMap layers drawn in one batch with merged collision, the Tile Palette's Paint, Erase, Rectangle and Pick tools in the viewport, TileMap and TileSet in both script languages, a tiled 2D Starter); auto-tiling and animated tiles are still to come. Part 4 done: sprite animation (Sprite Frames assets with named clips from sheet cells or separate images, per-frame durations, the Sprite Frames editor with a live preview, the SpriteAnimator component with editor preview, SpriteAnimator in both script languages, an animated 2D Starter player). Part 5 done: auto-tiling (tileset terrains in Sides or Corners-and-sides modes, terrain painting in the Tile Palette with neighbors refitting, variants) and animated tiles, both in both script languages and the 2D Starter. Part 6 done: one-way platforms (Platform tiles, One Way on RigidBody2D, drop-through) in both script languages, and a one-way plank in the 2D Starter. Part 7 done: the 2D view's grid snapping (positions land on the grid, a step in pixels or units), rulers, and guides saved with the scene. Part 8 done: the Inspector's sprite slicer (a Sprite Renderer's region from a sheet's cells, a block of cells or any rectangle; a sliced sprite's border dragged on its image). Part 9 done: the Platformer template (New Project → 2D → Platformer: a finished level with coins, slimes, spikes, one-way planks, a goal flag and a HUD, scripted in ForgeScript). Part 10 done: the Top-Down template (a map seen from above with gems, slimes, hearts, a key, a locked gate and a treasure chest, scripted in ForgeScript). Part 11 done: the Puzzle template (falling blocks, Tetris-style, one ForgeScript script drawing into a TileMap). Part 12 done: FeatureTest2D, a 2D sample project whose scene and scripts test the 2D engine at work, in the runtime and in editor play mode |
| Character controller | A capsule that walks, climbs steps and slopes and slides along walls, for players and NPCs | 0.8 | Done | The CharacterController component on Jolt's CharacterVirtual: walks by a script's velocity with gravity, slides along walls, steps up stairs and slopes, rides moving platforms, jump(speed), pushes dynamic bodies, noticed by triggers and hit by raycasts; in the Inspector with its capsule drawn and both script languages, cd27904 |
| Physics joints | Fixed, hinge, slider, spring, distance and rope joints between bodies, with limits and motors | 0.8 | Done | Animation part 8: the Joint component (fixed, hinge, ball, slider, distance, spring and rope) on Jolt constraints, with limits, velocity and position motors, breaking, and joined bodies kept from colliding; in the Inspector with viewport gizmos and both script languages |
| Shape casts and overlaps | Sweeping a sphere, box or capsule through the world, and finding what overlaps a shape | 0.8 | Done | sphere_cast, box_cast and capsule_cast (first hit, with distance 0 when starting inside), overlap_sphere, overlap_box and overlap_capsule (nearest first, once per entity); ignore and triggers; both script languages, 458a211 |
| Physics interpolation | Bodies drawn between their last two physics steps, so movement is smooth when the frame rate and the physics rate differ (no stutter at 144 Hz, none in slow motion) | 0.8 | Done | Added by Ron, November 29, 2026 ("we need to make sure we add physics interpolation to the engine"); Scene Settings → Physics → Interpolation, on by default |
| Entity Active switch | Turning an entity off with everything under it: not drawn, no body, no sound, scripts held; the Inspector's switch and `active` in scripts | 0.8 | Done | Added by Ron, November 29, 2026 ("Yes entities get an Active switch"), 67864a1 |
| Animation state machine | States, transitions on parameters and crossfades, edited in the editor and driven from scripts | 0.8 | Done | Animation part 4: states playing clips or blend spaces, transitions with conditions, exit times and Any State, typed parameters (number, flag, trigger), the State Machine graph panel, both script languages |
| Blend spaces | Blending clips by one or two parameters (walk to run by speed and direction) | 0.8 | Done | Moved to 0.8 by Ron, November 28, 2026 ("I do want to get the 2D and Animation pipeline done as soon as possible"; "Sounds good"). Animation part 3: 1D and 2D (gradient band) blend spaces with clips kept in step, Animator parameters, in the Inspector (with a graph) and both script languages |
| IK | Two-bone IK, look-at and foot placement | 0.8 | Done | Moved to 0.8 by Ron, November 28, 2026 ("I do want to get the 2D and Animation pipeline done as soon as possible"; "Sounds good"). Animation part 6: Animator IK chains (two-bone with poles, look-at with a limit, foot placement with ground tilt and lowered hips) after the clips and layers, in the Inspector and both script languages |
| Animation timeline | Keyframing any property, with events, in an Animation workspace | 0.8 | Done | Moved to 0.8 by Ron, November 28, 2026 ("I do want to get the 2D and Animation pipeline done as soon as possible"; "Sounds good"). Animation part 10: `.btimeline` assets of property, event and clip tracks played by the Timeline component on an entity and those under it, the Animation workspace's Timeline panel (keys, eases, a preview that puts the scene back), and both script languages |
| Ragdolls | Skeletons that fall with physics, using the joints | 0.8 | Done | Moved to 0.8 by Ron, November 28, 2026 ("I do want to get the 2D and Animation pipeline done as soon as possible"; "Sounds good"). Animation part 9: the Ragdoll component (parts made from a humanoid's or any skeleton's bones and sized to the skin, ball and hinge joints, starting from the pose and motion shown, blending back to the animation), in the Inspector with gizmos and both script languages |
| Animation layers and masks | Clips playing on parts of the skeleton at once: an upper body shooting while the legs run | 0.8 | Done | Moved to 0.8 by Ron, November 28, 2026 ("I do want to get the 2D and Animation pipeline done as soon as possible"; "Sounds good"). Animation part 2: Animator layers (Override or Additive, weight, fades) with bone masks, in the Inspector and both script languages |
| Root motion | A clip's own movement moving the entity, so feet don't slide | 0.8 | Done | Moved to 0.8 by Ron, November 28, 2026 ("I do want to get the 2D and Animation pipeline done as soon as possible"; "Sounds good"). Animation part 5: the root bone's movement along the ground and turn (and up and down when asked) moves the entity, by velocity for a dynamic body, while the model plays in place; in the Inspector and both script languages |
| Animation events | Events at chosen frames of a clip: footstep sounds, the frame a hit lands | 0.8 | Done | Moved to 0.8 by Ron, November 28, 2026 ("I do want to get the 2D and Animation pipeline done as soon as possible"; "Sounds good"). Animation part 1: events on 3D model clips (the Animator's Inspector, saved in the model's .bimport) and on sprite frames (the Sprite Frames editor), sent to scripts by name in both languages |
| Animation retargeting | One skeleton's animations played on another rig with different proportions | 0.8 | Done | Moved to 0.8 by Ron, November 28, 2026 ("I do want to get the 2D and Animation pipeline done as soon as possible"; "Sounds good"). Animation part 7: an Animator's Clips From Other Models, bones matched by name or a bone map, each bone's model-space turn carried over and the hips' movement scaled to the skeleton's height |
| Entity fields for scripts | Script settings that hold an entity, picked in the Inspector | 0.8 | Done | `target: bellows.Entity = None` (Python) and `set target as Entity to nothing` (ForgeScript); saved by ID, moved to the copy when duplicated, pasted or placed as a prefab; the Inspector's entity picker. Approved by Ron, December 3, 2026 ("Row 92 - Yes for both"): settings that hold a kind or contract come later. 153fd3e (engine, Python, editor), f9c6678 (ForgeScript) |
| Fog and TAA | Distance and height fog, and temporal anti-aliasing that removes the shimmer on thin things (fences, wires, foliage edges) | 0.10 | Done | Split from Lighting and quality; Ron, December 12, 2026: "0.10 should now be 1-4 and Splines"; done in 6334c43 |
| Lighting and quality | Screen-space reflections, area lights, upscaling, HDR output, global illumination | 0.10 | Done | Moved from 0.9 to 0.10 by Ron, December 8, 2026; fog and TAA split out to 0.10 and the rest moved to Later by Ron, December 12, 2026: "0.10 should now be 1-4 and Splines"; moved back to 0.10 by Ron, December 12, 2026 ("Add the lighting and quality back into it as well as mesh debris and effects editor"); area lights in rectangle, disk, sphere and tube shapes, all with soft shadows (Ron, December 12, 2026). Done in fa465ee (screen-space reflections), 11e80de (area lights), 27ea854 (upscaling), c17f79a (HDR output; marked Done by Ron, December 13, 2026, before it was seen on an HDR screen), d2f7ca5 (GI Volumes) and bd8831d (Reflection Probes) |
| Instanced drawing | Thousands of copies of a mesh drawn in a few draw calls: matching Mesh Renderers batched on their own, and one entity drawing many copies (props, trees, buildings) | 0.9 | Done | Added by Ron, December 8, 2026, for his city builder; first in 0.9. Done in bb6b5ab (batched Mesh Renderers and the Mesh Instances component) |
| Camera-relative rendering | Drawing relative to the camera, so a world many kilometers across doesn't jitter far from the origin; full double-precision positions stay a Later row | 0.9 | Done | Added by Ron, December 8, 2026, in place of large-world coordinates for now; second in 0.9. Done in 495bd46 |
| LOD and occlusion culling | Fewer triangles far away; nothing drawn that's hidden | 0.9 | Done | Simpler meshes made at import with meshoptimizer (MIT; Ron, December 8, 2026); LOD fourth and occlusion culling sixth in 0.9. LOD: 981f639. Occlusion culling, exact (the picture never changes), terrain included: d07bf39 |
| Job system | Scene update, culling and asset loading on many threads | 0.9 | Done | Fifth in 0.9 (Ron, December 8, 2026). Scene update and culling: fbfb30b; a scene's files loaded together: 298d84e; the occlusion buffer drawn on it: d07bf39 |
| GPU particles | Particles simulated on the GPU, for hundreds of thousands | 0.9 | Done | A Simulate on GPU switch per emitter, off by default, up to 1,000,000 particles; scripts can't read GPU particles back and particle_count is a few frames late (Ron, December 9, 2026): c625750 |
| Navigation links and rebaking | Jumps and ladders between navmesh areas; rebaking while the game runs | 0.9 | Done | Ron, December 9, 2026: agents cross links by themselves (a jump arc or a climb) and scripts hear when they start and finish; an area's tiles rebake on worker threads while the game runs; terrain is baked into the navmesh: de81363 |
| glTF animations on parts that aren't skinned | Play a model's glTF animations on its plain nodes (MageCap Forge's Foundry moving parts) | 0.9 | Done | Ron, December 9, 2026: after GPU particles and navigation links. Played by the Animator, each moving part acting as a bone. A clip loops or plays once as its file says (extras.magecapFoundry.loop, or a name ending in -loop, dropped from the name); clips with no mark follow the Animator's Loop: 064e87d |
| Skin and moving-part clips in one model | A skinned character's clips and clips that move nodes outside its skeleton (Foundry's F7c characters with F7a clips) play on one Animator | 0.9 | Done | Ron, December 9, 2026: play both, a 0.9 row after the others. The moved nodes join the skeleton as bones: 42e5428 |
| Every UV map of a model | glTF models' UV maps all read (TEXCOORD_0 to TEXCOORD_7), each material texture on the map its file names | 0.9 | Done | Ron, December 9, 2026: "Make sure Bellows reads all UV Maps and does not ignore any"; all, up to 8, models with one map keep today's vertex size; each texture's map from the file, set in the Inspector and .bmat: 7a5610d |
| ForgeScript threads A: loops spread over frames | `for each ... over N frames` shares a long loop's work out over frames, on one thread | 0.9 | Done | Ron, December 9, 2026 (FSC's design, options A then B): 4fedb43 |
| ForgeScript threads B: worker scripts | Worker .forge scripts, each in its own VM on a thread pool of their own, talking to entity scripts by copied messages, with no engine calls inside | 0.9 | Done | Ron, December 9, 2026: handled straight through (no waits in a worker file), with stop() to end one early: afebce3 |
| Bone attachment | An entity on a bone of its parent's skinned model, set once in the editor (a Bone Attachment component), following the bone through every clip | 0.9 | Done | Ron, December 11, 2026: after tagging 0.9.0, ships in 0.9.1; a child with a Bone Attachment component, the bone picked from a list: 95e8f90 |
| Hide one piece of a model | A Mesh Renderer hides pieces of its model by name, for that entity only: a switch per piece in the Inspector, saved with the scene, and hide_part/show_part for scripts | 0.9 | Done | Ron, December 11, 2026: after tagging 0.9.0, ships in 0.9.1; a switch per piece: 95e8f90 |
| Trail facing modes | A Trail's ribbon faces the camera (as now), lies along the entity's own axis (a sword swipe as wide as the blade) or lies flat on the ground (tire tracks) | 0.9 | Done | Ron, December 11, 2026: hold 0.9.1 for the small features; ships in 0.9.1: 4b3d431 |
| Fullscreen shortcut | Alt+Enter and F11 switch a running game between a window and fullscreen; scripts can too | 0.9 | Done | Ron, December 11, 2026: hold 0.9.1 for the small features; ships in 0.9.1: 4b3d431 |
| Fullscreen shortcut setting | A project setting turns Alt+Enter and F11 off, for a game with its own fullscreen option; scripts' set_fullscreen works either way | 0.10 | Done | Ron, December 12, 2026: "Yes" to the setting, shipping in 0.10: d808c35 |
| UI theme sounds | A UI theme plays sounds for common actions: clicking, toggling, the pointer moving onto a widget, and keys or a gamepad moving the focus (Bellows has no tab widget, so no tab sound) | 0.9 | Done | Ron, December 11, 2026: hold 0.9.1 for the small features; ships in 0.9.1: 4b3d431 |
| Contact shadows | Screen-space contact shadows for the directional light: the fine shadows where things touch, which shadow maps miss | 0.9 | Done | Ron, December 11, 2026: hold 0.9.1 for the small features; ships in 0.9.1: 4b3d431 |
| Android | Vulkan on Android, touch input, Android export | Major | Planned | moved from 0.10 by Ron, December 12, 2026 ("Move android out of 0.10"); release not chosen yet; Ron, December 23, 2026: moved to the major releases, number not chosen yet |
| Localization | String tables, switching language at run time, per-language fonts, pseudolocalization | Later | Planned | moved from 0.10 by Ron, December 12, 2026 ("localization to later"); release not chosen yet |
| Audio bus effects | Reverb, low-pass and high-pass filters, delay, compressor and limiter on mixer buses | 0.10 | Done | Ron, December 15, 2026: effects are set up in a Project Settings mixer (saved with the project) and by scripts at run time; games can make their own buses beside Master, Music and Effects, each feeding Master or another bus. Marked Done by Ron, December 16, 2026: own buses, low-pass, high-pass, reverb, delay, compressor and limiter in a Project Settings mixer, `add_bus_effect` and the rest from scripts, 477df50 |
| Texture streaming | Textures load their detail as it's needed, within a video memory budget set per project | 0.13 | Planned | Ron, December 11, 2026; moved from 0.10 by Ron, December 12, 2026: "0.10 should now be 1-4 and Splines"; release not chosen yet; Ron, December 23, 2026: scheduled for 0.13 |
| Floating editor views | The Scene and 2D views open in windows of their own, which can be moved to another monitor | Later | Planned | Ron, December 11, 2026; moved from 0.10 by Ron, December 12, 2026: "0.10 should now be 1-4 and Splines"; release not chosen yet |
| Gamepad touchpads and gyros | Controller input through SDL3: several touches on DualShock 4 and DualSense touchpads, and gyros that calibrate themselves once motion input is on | Later | Planned | Ron, December 11, 2026; moved from 0.10 by Ron, December 12, 2026: "0.10 should now be 1-4 and Splines"; release not chosen yet |
| Script-writable textures | Scripts make a texture and set its pixels, read them back, draw a camera's view into it (a minimap, a security screen, a mirror) and save it as a PNG; it shows on materials, sprites and UI images | 0.11 | Done | Ron, December 21, 2026: "Things Bellows is missing that are needed", built first in 0.11. Marked Done by Ron, December 22, 2026: textures scripts draw on, read and save as PNGs, and cameras that draw into them; 873811c, merged in 66871fc |
| Dynamic meshes | Scripts build a mesh from vertices, triangles, normals, UVs and colors, change it every frame (water, cloth, rope), make a collider from it and save it as a model | 0.11 | Done | Ron, December 21, 2026: "Things Bellows is missing that are needed", built first in 0.11. Marked Done by Ron, December 22, 2026: meshes scripts build and change, colliders from them, saved as models, and point colors; 1dc9994, db8deb3, 777c96c, merged in 66871fc |
| Voxel terrain | Ground made of voxels that games dig and build in, in two styles: smooth (caves and tunnels) and blocky (cubes placed and broken) | 0.11 | Done | Ron, December 21, 2026: "Things Bellows is missing that are needed", built first in 0.11. Marked Done by Ron, December 22, 2026: blocky and smooth voxel terrain dug, filled and damaged by scripts, generated from a seed, editor tools, navmesh rebuilds and debris; aff3135, 9306584, 8b9f3d1, 12e8feb, merged in 4c8daec |
| Web | A WebGPU backend and Web export | Major | Planned | Ron, December 22, 2026: ForgeScript games first, Python on the web later; the whole renderer, not a smaller web set; every browser and device that runs WebGPU now; an export is a folder (index.html and the game's files) to upload anywhere, with one-click publishing later; third after rich text and accessibility; Ron, December 23, 2026: every device that runs WebGPU (the renderer packed to fit WebGPU's default limits), one thread so games run on any host; moved from 0.11 so 0.11 can ship sooner ("We will move Web"); release not chosen yet; Ron, December 23, 2026: moved to the major releases, number not chosen yet |
| Game UI themes | One look for every widget, switchable at run time | 0.11 | Done | Ron, December 22, 2026: a game-wide theme, a theme editor, every widget themed, smooth switching, and built-in Light and Dark themes. Marked Done by Ron, December 22, 2026: text styles, tooltips, themed scroll bars and panels, set_ui_theme with fades, Builtin/Light and Builtin/Dark, the Inspector's theme editor; 5e8584b, d22621b, f979679 |
| Rich text | Bold, italic, colors, sizes and inline icons in a text | 0.11 | Done | Ron, December 22, 2026: Godot-style tags (`[b]`, `[color=red]`); bold, italic, colors, sizes and inline icons, plus links scripts hear, outlines and shadows on part of a text, and animated effects (wave, shake, rainbow, pulse, fade, tornado), and text that types itself out a letter at a time; bold and italic from real font files (a family of four), with Inter's free italic files added to the built-in font; on UI and 3D world text; first of the three. Marked Done by Ron, December 23, 2026 ("Yes"): Rich Text on Text (tags, sizes, fonts, outlines, shadows, pictures, links and `link clicked`, the six effects, Visible Characters and Typing Speed with `typed`), c7aae0d, c2466ce, 5e1b61a |
| Accessibility | Screen readers (AccessKit), text scaling, color-blind modes | 0.11 | Done | Ron, December 22, 2026: screen readers for games' UI (not the editor yet); text scaling that players set, with layouts growing with the text; color-blind modes as both a screen filter and safer theme colors; and, also chosen by Ron, subtitles, a reduce-motion setting, a ready-made controls screen for remapping input actions, and a high-contrast built-in theme; second of the three. Ron, December 23, 2026: screen readers through AccessKit's C bindings as a submodule built from source (adding Rust to the build, on CI and on Windows); reduce motion calms the engine's own UI and theme fades, rich text's moving letters, and camera and screen effects, and games can read the setting for more; the color-blind filter corrects colors (for protanopia, deuteranopia and tritanopia) with a strength setting. Marked Done by Ron, December 23, 2026 ("Yes"): player settings saved per player (text size with growing layouts, a color-blind filter with a strength, High Contrast, subtitles, reduce motion) and defaults in Project Settings; the High Contrast theme and themes' ColorBlind sections; a UI Binding component and the Controls Screen; screen readers (Narrator, NVDA, Orca) through AccessKit, with Accessible Name, 47c1c15, 665872f, 6f22768, d8022d1, 738e52f |
| Custom shaders | Shaders written in code for materials, sprites, particles (billboards, trails, beams and mesh debris) and full-screen effects, without waiting for the shader graph | 0.11 | Done | Ron, December 22, 2026: "GO ahead with custom shaders"; GLSL, Godot-style (a `.bshader` with settings, an optional `vertex()` and `surface()`, the engine keeping the lighting); surfaces first, then effects (sprites, particles, full-screen effects), each merged on its own; glslang 16.7.0 added to compile them in the editor. Ron, December 24, 2026: trails, beams and mesh debris get custom shaders too, and 0.11 waits for them. Done (Ron, December 25, 2026): materials in 4f11d41, shader kinds in 380200a, screen effects in 4fc1cbb, sprites in 97dc676, particles, trails, beams and mesh debris in be58c7e |
| Nested prefabs and variants | Prefabs inside prefabs, and variants that override a base prefab | 0.10 | Done | moved from 1.0 by Ron, December 12, 2026: "0.10 should now be 1-4 and Splines". Ron, December 14, 2026: placed prefabs stay linked to their file and keep each copy's changes as overrides; copies in scenes from before 0.10 stay plain copies until right-click → Link to Prefab; Apply to Prefab and Revert from a scene; double-clicking a prefab opens it in a prefab mode in place of the scene (the editor has no scene tabs), with Save and Back to Scene; right-click → Unlink turns a copy back into a plain one; Save as Prefab links the entity to the new prefab; variants from right-click → Create Variant on a prefab; marked Done by Ron, December 15, 2026. Done in d9c1523 (linked copies, nested prefabs, variants: the engine) and ecda772 (the editor: Apply, Revert, Link, Unlink, Create Variant, prefab mode) |
| Editor plugin API | Custom panels, inspectors, importers and gizmos | Major | Planned | Was Later; scheduled November 28, 2026; Ron, December 23, 2026: moved to the major releases, number not chosen yet |
| Stable API and LTS | Migration guides, a long-term-support policy | 1.0 | Planned | |
| macOS and iOS | Metal through MoltenVK | Major | Planned | Ron, December 23, 2026: moved to the major releases, number not chosen yet |
| Consoles | Partner-only branch under the console makers' agreements | Major | Planned | Ron, December 23, 2026: moved to the major releases, number not chosen yet |
| Kind and contract fields for scripts | Script settings that hold another entity's script by its ForgeScript kind or contract | Later | Planned | After 0.8 by Ron, December 3, 2026 ("Row 92 - Yes for both"). Needs FSC's design for how a script reaches another script's object |
| Multiplayer | Networking and replication | Major | Planned | Ron, December 23, 2026: moved to the major releases, number not chosen yet |
| Multiple open scenes | Several scenes open in the editor at once | Later | Planned | |
| Terrain | Heightmap terrain sculpted and painted in the editor, with texture layers, holes and collision | 0.9 | Done | Added by Ron, November 28, 2026; put in 0.9 by Ron, December 8, 2026, for his city builder, third in 0.9. Done in 9b2943f (component, layers, holes, collision, script API) and b1cbe02 (sculpting and painting in the editor) |
| Foliage and grass | Painting thousands of plants and rocks onto surfaces, drawn instanced, swaying in the wind | 0.13 | Planned | Added by Ron, November 28, 2026; release not chosen yet; Ron, December 23, 2026: scheduled for 0.13 |
| Water | Water surfaces with waves, reflections, depth color and shoreline foam, and buoyancy for bodies | 0.13 | Planned | Added by Ron, November 28, 2026; release not chosen yet; Ron, December 23, 2026: scheduled for 0.13 |
| Splines and paths | Curves drawn in the editor that entities follow, and meshes (roads, rails, rivers) laid along them | 0.10 | Done | Added by Ron, November 28, 2026; release not chosen yet; moved to 0.10 by Ron, December 12, 2026 ("Move splines into 0.10"). Ron, December 15, 2026: points the curve runs smoothly through (Catmull-Rom), each switchable to Bezier handles; a Path Follower component (speed, loop, ping-pong or stop, facing the way it moves) and script queries (point and direction at a distance, nearest point, length); copies of a prefab or mesh spawned every N meters; a model bent along the path and a cross-section swept along it, points snapped onto terrain, and colliders for the generated meshes; in both 3D and 2D scenes. Ron, December 15, 2026, for path meshes: flat strip, tube, channel and custom cross-sections; a Snap Points to Terrain button; a bent model repeated to fill the path; meshes and colliders rebuilt whenever the points change, in the editor and in play. Ron, December 15, 2026, for the spawner: copies generated from the path and kept in step with it (models drawn instanced, prefabs as child entities), not saved or edited one by one; one prefab or model per spawner; a side offset (left, right or both), random turn, scale and sideways jitter from a seed, and facing along the path. Marked Done by Ron, December 16, 2026: Path (smooth and Bezier points, 3D and 2D), PathFollower and `path ended`, script queries, PathMesh (strip, tube, channel, custom shape, bent models, collision, Snap Points to Terrain), PathSpawner, 2ec2cc3, 6f16415, 7d09727 |
| Shader graph | A node-based material editor: custom surface and effect shaders without writing GLSL | 0.13 | Planned | Added by Ron, November 28, 2026; release not chosen yet; Ron, December 23, 2026: scheduled for 0.13 |
| Video playback | Playing video files on game UI and on surfaces: intros, cutscenes, in-world screens | Later | Planned | Added by Ron, November 28, 2026; release not chosen yet |
| Cloth and soft bodies | Cloth for flags, capes and curtains, and squashy soft bodies | 0.13 | Planned | Added by Ron, November 28, 2026; release not chosen yet; Ron, December 23, 2026: scheduled for 0.13 |
| Level blockout (CSG) | Boxes, cylinders and stairs combined and cut in the editor to rough out levels, then exported to meshes | 0.14 | Planned | Added by Ron, November 28, 2026; release not chosen yet; Ron, December 23, 2026: scheduled for 0.14 |
| Reflection probes | Local reflections captured in the editor for shiny surfaces indoors and out | Later | Done | Added by Ron, November 28, 2026; release not chosen yet; Ron, December 23, 2026 ("Anything already completed needs to be marked as such"): built in 0.10 with the GI bake, d3a2edd |
| Lightmap baking | Baked lighting and shadows for static scenes, fast on low-end machines | 0.12 | Planned | Added by Ron, November 28, 2026; release not chosen yet; Ron, December 23, 2026: scheduled for 0.12 |
| Steam integration | Achievements, cloud saves, stats and the overlay through Steamworks | Later | Planned | Added by Ron, November 28, 2026; release not chosen yet |
| VR and AR | OpenXR headsets and controllers | Major | Planned | Added by Ron, November 28, 2026; release not chosen yet; Ron, December 23, 2026: moved to the major releases, number not chosen yet |
| Direct3D 12 backend | A second renderer backend on Windows (NVRHI supports it); shaders through DXC or Slang | Major | Planned | Added by Ron, November 28, 2026; release not chosen yet; Ron, December 23, 2026: moved to the major releases, number not chosen yet |
| Asset import pipeline | Source files imported to cached runtime formats, stable asset IDs, dependency tracking, packed archives for shipping | 0.10 | Done | Added by Ron, November 28, 2026; release not chosen yet; moved to 0.10 by Ron, December 12, 2026: "0.10 should now be 1-4 and Splines"; marked Done by Ron, December 14, 2026. Done in 37acf2c (stable asset IDs and dependency tracking: references kept through renames, Find Uses), fed646a (material and model textures compressed into the import cache), a712d7b (imported models in the import cache) and 2716011 (exported games keep their assets in one .bpak pack, packed but not scrambled, with the imports inside) |
| Large-world coordinates | Double-precision positions so huge worlds don't jitter far from the origin | 0.12 | Planned | Added by Ron, November 28, 2026; release not chosen yet; Ron, December 23, 2026: scheduled for 0.12 |
| Memory tracker and frame debugger | Memory use by system and asset, and a frame's draws, passes and resources inspected step by step | Later | Planned | Added by Ron, November 28, 2026; release not chosen yet |
| Native plugin SDK | A stable C API for native modules (like GDExtension), in C, C++ or Rust | Major | Planned | Added by Ron, November 28, 2026; release not chosen yet; Ron, December 23, 2026: moved to the major releases, number not chosen yet |
| Asset library | Finding and installing shared plugins, scripts and assets from inside the editor | Major | Planned | Added by Ron, November 28, 2026; release not chosen yet; Ron, December 23, 2026: moved to the major releases, number not chosen yet |
| Ecosystem | A documentation site, tutorials and a community (Ron's priority 6: once Bellows can compete on features) | Later | Planned | Added by Ron, November 28, 2026; release not chosen yet |
| Auto-fit fonts | UI text that shrinks to fit its box | 0.12 | Planned | Ron, December 23, 2026: from the Godot comparison, scheduled for 0.12 |
| Parallax | 2D backgrounds in layers that move slower than the camera, for depth | 0.12 | Planned | Ron, December 23, 2026: from the Godot comparison, scheduled for 0.12 |
| Line2D and 2D polygons | Lines with width, caps and joints, and filled polygons, drawn in 2D | 0.12 | Planned | Ron, December 23, 2026: from the Godot comparison, scheduled for 0.12 |
| 2D joints and polygon colliders | Box2D joints (hinges, springs, sliders and the rest) and polygon-shaped 2D colliders | 0.12 | Planned | Ron, December 23, 2026: from the Godot comparison, scheduled for 0.12 |
| 2D lights and shadows | Lights in 2D scenes, with shadows cast by sprites and tiles | 0.12 | Planned | Ron, December 23, 2026: from the Godot comparison, scheduled for 0.12 |
<!-- checklist:end -->

## Sources

* [Godot 4.7 release page](https://godotengine.org/releases/4.7/)
* [Godot 4.7.2 maintenance release](https://godotengine.org/article/maintenance-release-godot-4-7-2/)
* [Godot 4.8 beta 1](https://godotengine.org/article/dev-snapshot-godot-4-8-beta-1/)
* [Godot 4.6 release page](https://godotengine.org/releases/4.6/)
