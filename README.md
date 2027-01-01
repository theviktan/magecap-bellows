<img src="Resources/Icons/Bellows.png" alt="MageCap Bellows icon" width="96" align="right">

# MageCap Bellows

**A simple, modern 3D game engine for Windows and Linux** by MageCap Games. Physically based
rendering, real physics, ForgeScript and Python scripting, one-click game export - and an editor
that AI agents can drive end to end.

![The MageCap Bellows editor](docs/Images/Editor.png)

![The FeatureTest scene in the runtime](docs/Images/FeatureTest.png)

## Features

* **Renderer** (Vulkan 1.3 via NVRHI): metallic/roughness PBR, image-based lighting from HDRIs
  (e.g. [Poly Haven](https://polyhaven.com/hdris)) or a procedural sky, cascaded soft shadows (PCSS)
  with contact shadows, rectangle, disk, sphere and tube area lights with soft shadows, screen-space reflections, distance and height fog, SSAO, HDR bloom, ACES/AgX tonemapping, FXAA or TAA (temporal anti-aliasing with motion vectors), upscaling (render scale with TAA rebuilding the detail, and sharpening), HDR10 output on HDR screens, baked global illumination (GI Volumes of light probes with several bounces, the sky blocked indoors, and box-projected Reflection Probes), alpha blending and masking, glTF 2.0 models with
  their materials and textures, on up to eight UV maps (models made facing +Z, as Blender exports them, can be turned to
  face forward: right-click the model, **Front Faces**). Copies of a mesh are drawn together in
  instanced batches, and a **Mesh Instances** component draws thousands of copies from one entity.
  Everything is drawn relative to the camera, so worlds many kilometers across stay sharp.
  Imported models get simpler levels of detail (meshoptimizer), drawn where the difference is under a pixel,
  and occlusion culling leaves out what the biggest things in view hide, without changing the picture.
  **Custom shaders** (`.bshader`, Godot-style GLSL) give a material a look of its own: wind, dissolves,
  toon shading, moving water, with settings in the Inspector and changes shown as soon as they're saved.
  A camera's **Screen Effects** run screen shaders over the whole picture: vignettes, black and white,
  big pixels, haze by distance ([docs/Shaders.md](docs/Shaders.md)).
* **Terrain**: heightmap ground with up to eight painted texture layers (images, tints, normal maps),
  holes, shadows and collision, shaped and painted from scripts.
* **Skeletal animation**: rigged, animated glTF models play their clips (walk, run, wave) through
  an **Animator** component, skinned on the GPU, with crossfades between clips and shadows that
  follow the pose. Models whose clips move parts without a skeleton (MageCap Forge's Foundry doors
  and windmills) play the same way, looping as their files say. Scripts play clips (`play animation "Run" on hero`) and can find where a bone is. Pick the clip, speed and looping in the Inspector, and **Preview** it in the
  viewport with a time slider to look at any moment. **Animation events** (`footstep`, `hit`) mark
  moments of a clip, or frames of a sprite's, and scripts hear them as they play. **Layers** play
  clips over part of the skeleton (an upper body shooting while the legs run), overriding or adding,
  and **blend spaces** blend clips by parameters (walk to run by speed), their footfalls in step. A
  **state machine**, drawn as a graph in its own panel, moves between states on parameters, flags and
  triggers that scripts set. With **root motion**, a clip's own walking moves and turns the entity, so
  feet don't slide. **IK** bends the pose to reach targets: two-bone limbs with poles, look-at, and foot
  placement on uneven ground. **Ragdolls** hand a skeleton to physics, from the pose it's in, and
  blend back to the animation. **Timelines**, keyframed in the Animation workspace, move any
  property, play clips and send events to scripts: doors, lifts, camera moves, cutscenes. **Retargeting** plays another model's clips (an animation pack) on a
  skeleton of different proportions.
* **Navigation** (Recast/Detour): bake a navmesh from the scene's static colliders and terrains in
  **Scene Settings**, and **Nav Agent** characters walk it, steering around walls and each other
  (`walk guard to gate.position`, then `when destination reached`). **Nav Links** let them jump gaps
  and climb ladders, and scripts hear when they do. While the game runs, `bake_navigation` rebakes
  just the area a new building changed, on worker threads. Scripts can also find paths (`find_path`)
  and check where agents can stand.
* **Paths**: a **Path** is a smooth curve through points, and a **Path Follower** moves an entity
  along it while the game plays (moving platforms, patrols, carts, camera tracks), looping, turning
  back or stopping at the end, facing the way it goes in 3D or 2D. Paths are drawn and edited right
  in the Scene and 2D views; scripts can edit them too and ask where any distance along them is. A
  **Path Mesh** sweeps a road, river, pipe or curb along a path, or bends a model along it, and
  collides on its own; a **Path Spawner** places fence posts, trees or any prefab along one.
* **Particles**: a **Particle Emitter** sends particles (fire, sparks, smoke, dust, magic, streaks,
  shockwaves) at a rate or in bursts, from a point, sphere, box, ring or line, up or outward, with
  gravity, drag and swirling noise; size curves and color gradients over each particle's life;
  particles that face the camera, stretch along their motion or lie flat; rotation and spin;
  flipbook textures; additive or alpha blending. Bright ones bloom, and they play in the editor
  while you tune them. **Simulate on GPU** moves and draws them on the GPU, up to a million per emitter.
  **Mesh debris**: particles can be 3D models that tumble (rock chunks, splinters, shell casings), or a
  model's own parts flying apart, bouncing off colliders and settling (light collisions, hundreds at
  once) or piling up as rigid bodies that push things (full collisions), with a puff of dust, a sound
  and a script event where each lands.
- **Effects editor**: build an effect (`.beffect`) from layers on a timeline (particles, mesh debris,
  trails, beams, effect shapes, lights that flash and fade, sounds and camera shakes), each starting
  and ending at its own time, with a looping preview in its own tab. Start from blank or one of 14
  starters (explosion, hit sparks, muzzle flash, portal, healing aura, campfire, torch, rock smash,
  crate break and more), then place it with an Effect component or play it from a script, at a place
  or on an entity.
- **Textures scripts draw on**: a script makes a texture, sets and reads its pixels and saves it as a
  PNG, and it shows wherever an image goes (materials, sprites, UI images, particles). A camera can draw
  its view into one every frame, for a minimap, a security screen or a mirror.
- **Voxel terrain**: ground made of voxels, drawn as blocks or as a smooth surface, with a top, side and
  bottom look per material; land generated from a seed (hills, grass, dirt and stone layers, caves); editor
  tools to place and remove blocks, add, dig, paint, smooth and flatten with a brush, and fill or empty
  boxes, every stroke undoable; scripts dig, fill and damage it, with debris per material; it collides where
  it was changed, and agents walk on it, with the navmesh baked again under what's dug while the game runs.
- **Meshes scripts build**: a script builds a mesh from points and triangles (with normals, UVs and point
  colors), moves its points as often as every frame (water, cloth, a deforming blob), collides with it, and
  saves it as a `.glb` model.
* **Trails**: a **Trail** leaves a glowing or textured ribbon behind a moving entity (sword slashes,
  comet tails, spell streaks, tire marks), with width and color along it, turned to the camera, spread
  along the entity (a sword's swipe) or flat on the ground (tire tracks).
* **Beams**: a **Beam** draws a glowing line to a point, to another entity, or until it hits a
  collider (lasers, tractor beams, lightning arcs), with a scrolling texture and a lightning wobble.
* **Effect shapes**: an **EffectShape** draws a ring, disc, cylinder, cone, sphere or dome (or a
  slice of one) that plays a cycle of size, color and dissolve, spins, scrolls its texture and fades at
  its edges and rim, and bends what's behind it like heat haze: shockwaves, magic circles, shields, light
  pillars, portals. Presets start you off.
* **Decals**: project an image (footprints, cracks, posters, road paint) onto the surfaces inside a
  box, lit and shadowed with them, with a fade on surfaces turned away and a sort order.
* **2D**: 2D projects (New Project → 2D) open in a flat 2D view that pans and zooms, with rulers,
  guides and grid snapping (in pixels or world units). A
  **SpriteRenderer** draws an image (or a sprite sheet's cell, picked on the image in the Inspector) in
  its exact colors, flipped,
  nine-sliced, sorted by layer and order, and a **Camera2D** zooms, stays pixel perfect, follows an
  entity and keeps inside limits. **2D physics** (Box2D): static, dynamic and kinematic 2D bodies with
  box, circle and capsule colliders, triggers, collision events, 2D raycasts and one-way platforms
  (with drop-through). **Tilemaps**: tilesets with solid and one-way platform tiles, Tile Map layers that draw in one batch and collide, and a Tile Palette
  to paint, erase, fill and pick tiles in the viewport; **auto-tiling** with tileset terrains (16-tile
  sides or 47-tile blob sets) and **animated tiles**. **Sprite animation**: Sprite Frames clips
  from sheet cells or separate images, edited with a live preview, played by a SpriteAnimator.
  **Templates**: the 2D Starter, or a finished little game scripted in ForgeScript: the **Platformer**,
  the **Top-Down** adventure or the falling-blocks **Puzzle**.
* **Physics** (Jolt): static, dynamic and kinematic bodies; box, sphere, capsule, triangle-mesh and
  compound colliders; triggers; collision callbacks; raycasts, shape casts and overlaps; joints (fixed, hinge, ball, slider,
  distance, spring and rope) with limits, motors and breaking; and a **Character Controller** for
  players and NPCs that walks by the velocity a script sets, slides along walls, climbs stairs and
  slopes, and rides moving platforms.
* **Audio** (miniaudio): 2D and 3D sound sources, listener, one-shots, and a mixer: buses of your own
  beside Master, Music and Effects, with low-pass and high-pass filters, reverb, delay, a compressor
  and a limiter, set up in Project Settings and changed by scripts while the game plays.
* **Text**: crisp world-space text from any .ttf/.otf font (multi-channel signed distance fields),
  with wrapping, alignment, clipping, ellipsis, outlines and camera-facing labels. Rich text takes
  Godot-style tags (bold, italic, colors, sizes, fonts, shadows, pictures, clickable links, and wave,
  shake, rainbow, pulse, fade and tornado effects), and text can type itself out letter by letter.
* **Game UI**: screen canvases that scale with the screen, rects anchored and stretched like Godot's,
  rounded panels with borders and images, and screen text, drawn crisp over the game. The editor's
  **UI view** shows the game's screen at a chosen size (1080p, 4K, portrait, ...) with handles to move
  and resize the selected rect and drag its anchors, and the Inspector has Godot-style anchor presets.
  **Create → UI** also makes whole screens to start from: a Main Menu, a HUD and a Controls screen. UI themes style every
  widget, scroll bars and tooltips, give text Title, Heading, Body and Caption styles, and can add click,
  toggle, hover and focus sounds; one theme can style the whole game, and scripts switch it with a fade.
  Any UI rect can have a tooltip. Light and Dark themes are built in, and the Inspector edits a theme with
  a live preview of every widget in every state. Games switch to fullscreen and back with Alt+Enter
  or F11 (a project setting turns that off).
* **Accessibility**: players choose a text size (layouts grow to fit), a color-blind filter that
  corrects for protanopia, deuteranopia or tritanopia at a strength they pick, a High Contrast theme,
  subtitles (with their size and background), and reduce motion, which calms UI fades, moving
  letters and camera shake. Their choices, and any keys and gamepad buttons they rebind on a
  Controls screen, are saved for them; Project Settings sets where new players start. Screen
  readers (Narrator and NVDA on Windows, Orca on Linux) read the game's UI and use its widgets,
  through AccessKit, with subtitles read aloud as they change.
* **Hierarchy groups**: file top-level entities under groups, folders with an icon, a color and a
  note saying what they're for (**New group** at the top of the Hierarchy, then drag entities onto
  it or right-click → **Move to Group**). Groups never move or parent anything; children follow
  their parent, and scripts can use the same groups (`for each bay in everything in group "Docking"`).
  Gray badges at the end of each row show what else an entity has: a script, physics, sound, a
  light, animation or a nav agent. View the scene **By type** or **By tag** as well, search with
  `tag:`, `has:` and `group:` (or the filter chips), pin entities to the top, hide or lock a group in
  the editor, and let **Organize** suggest groups for the lights, cameras, UI and sound. Runs of
  numbered names (`Crate 1` to `Crate 40`) fold into one row.
* **Scripting** in **MageCap ForgeScript** or **Python 3**, with the same API in both: behavior scripts
  with lifecycle and physics events, Inspector-editable fields (numbers, text, vectors, colors and
  other entities), entity creation/destruction, prefabs, input, physics, audio, and tweens that move
  any number or vector property smoothly over time. See [docs/ScriptingAPI.md](docs/ScriptingAPI.md).
* **MageCap ForgeScript**: Bellows' own natural-language scripting language and its flagship way to
  write game logic (`set speed to 5`, `when collided with other`, `wait 2 seconds`). The language, its
  `forgescript` tool and its tests are in `ForgeScript/` (guide:
  [docs/ForgeScript/LanguageGuide.md](docs/ForgeScript/LanguageGuide.md)); what comes next is in
  [docs/Roadmap.md](docs/Roadmap.md).
* **Editor**: hierarchy, inspector, content browser with drag and drop (renaming or moving an asset
  keeps every reference to it), console with a Python
  prompt (select and copy its lines), transform gizmos, picking, undo/redo, play/pause/step,
  linked prefabs (nested prefabs, variants, overrides you can apply or revert, and a prefab mode to edit
  them in), render settings, project manager, and **Export Game** (a standalone build with its own
  Python runtime, its assets packed into one file with their compiled shaders and imported textures and models). **Ctrl+K** (or the search box in the title bar) finds any command, entity, scene
  or script by a few letters.
* **Project Manager** like Godot's: every project in one list with search, sorting, favorites,
  New Project templates, Import and Scan. Panels can be closed from their tab and brought back from
  **View → Panels**, docked anywhere by dragging their tab, and reset with **View → Reset Layout**;
  the Content panel has a folder tree.
* **Script Editor** built in, like Godot's: a **Scene / Script** switch on the rail at the left, tabs for
  open scripts, ForgeScript and Python highlighting, an outline of functions and events, find and
  replace, completion, live error checking (the line turns red as you type), ForgeScript
  completion and hover help from the ForgeScript language server (engine functions, phrases and
  your own names, with signatures and docs; Ctrl+Space or "." to ask), ForgeScript **Rename**
  (F2), **Find All References** (Shift+F12), **Format Document** (Shift+Alt+F) and **Quick Fix**
  (Ctrl+.) in the Edit menu and on right-click, and the ForgeScript guides one click away in **Help**. Attach scripts with right-click → **Attach Script...** in the
  Hierarchy or by dragging a script onto an entity.
* **ForgeScript debugger**: click left of a line (or press F9) to add a breakpoint, then play. When
  a script reaches it the game pauses, the Script Editor shows the line, and the **Debugger** panel
  shows the call stack and the variables of each call. Continue (F5), Step Over (F10), Step In
  (F11), Step Out (Shift+F11), or stop at the next line that runs. Right-click a breakpoint (or
  Shift+F9) to give it a condition (`health < 10`) or a message to log instead of stopping, and add
  lines to the Debugger's **Watch** list to see them worked out at every stop. Breakpoints last for
  the editor session; saved scripts reload once the stopped script goes on.
* **Profiler**: **View → Profiler** times every frame on the CPU, part by part: events, the scene
  update (game UI, animation, tweens, scripts with each Python script on its own line, ForgeScript,
  navigation, physics, audio), rendering and the editor's own UI, and on the GPU, render pass by
  render pass (shadows, ambient occlusion, opaque, sky, transparent, bloom, tone mapping, game UI
  and more) plus the editor UI. A graph shows the last 300 frames, CPU as bars and GPU as a line;
  **CPU** and **GPU** on the toolbar choose what the **Average** tab (each part's total and self
  time, its slowest frame and calls per frame) and the **Frame** tab show. Clicking a bar pauses
  recording and shows that frame. GPU times arrive a few frames after their frame. It times play
  inside the editor, not Play in a game window.
* **Automation**: everything in the editor is scriptable (`bellows.editor`), from the Console,
  from `--run-script`, or remotely through the local agent server - ask an AI agent to build a
  game and it can create, play-test, screenshot and export it.
  See [docs/EditorAutomation.md](docs/EditorAutomation.md).

## Download (Windows)

You don't need to build the engine to use it. Releases are on the
[Releases page](https://github.com/theviktan/magecap-bellows/releases):

1. Open https://github.com/theviktan/magecap-bellows/releases and find the newest release
   (for example **MageCap Bellows 0.7.0**).
2. Under **Assets**, click **MageCap-Bellows-<version>-Windows-Setup.exe** to download the setup
   program.
3. Double-click it. If Windows SmartScreen says "Windows protected your PC", click **More info** and
   then **Run anyway** (Bellows is not code-signed yet). It needs no administrator rights: click
   through the pages and **Install**, and Bellows opens at the end. It's in the Start menu as
   **MageCap Bellows** from then on.
4. Installed this way, Bellows updates itself: when a new version is out it shows what's new and
   installs it with one click (**Help → Check for Updates...** looks right away). See
   [docs/Updates.md](docs/Updates.md).

Prefer no installer? Download **MageCap-Bellows-<version>-Windows.zip** instead, right-click it,
choose **Extract All...**, extract it anywhere (for example `C:\MageCapBellows`) and double-click
**BellowsEditor.exe** in it. That copy tells you about new versions too, and you unzip each one
yourself.

To try changes made since the last release, take a build of `main`: open
https://github.com/theviktan/magecap-bellows/actions/workflows/ci.yml, click the newest run on
`main` with a green check mark, and download **MageCap-Bellows-<version>-<commit>-Windows** from
**Artifacts** (you need to be signed in to GitHub). The commit in the name, also shown in
**Help → About**, tells builds apart. Release notes are in [docs/ReleaseNotes](docs/ReleaseNotes).
The only requirement is a graphics driver with Vulkan 1.3 (any recent Intel, AMD or NVIDIA driver).

## Building on Windows 11 (step by step)

You need about 6 GB of free disk space. Install these once:

1. **Visual Studio 2022** (Community is fine) from https://visualstudio.microsoft.com/downloads/.
   In the Visual Studio Installer, on the **Workloads** tab, tick **Desktop development with C++**,
   then click **Install**. This includes CMake.
2. **Vulkan SDK** from https://vulkan.lunarg.com/sdk/home#windows. Click the latest
   **SDK Installer** for Windows, run it and keep the default components. It provides the shader
   compiler the build uses. Restart your computer afterwards so the `VULKAN_SDK` variable is set.
3. **Python 3.13 (64-bit)** from https://www.python.org/downloads/windows/ ("Windows installer
   (64-bit)"). On the first installer page tick **Add python.exe to PATH**, then click
   **Install Now**.
4. **Git** from https://git-scm.com/download/win (or use GitHub Desktop, which includes Git).
5. **Rust** from https://rustup.rs: click **rustup-init.exe (64-bit)**, run it, and press **Enter**
   to take the default installation. The build uses it to compile AccessKit, which lets screen
   readers read games' UI (the first build downloads its crates, so it needs an internet
   connection). Close and reopen any PowerShell window afterwards so `cargo` is found.
6. An up-to-date **graphics driver** with Vulkan 1.3 support (Intel, AMD and NVIDIA drivers from the
   last few years all have it; on Intel UHD laptops use the latest driver from intel.com).

Get the code (the `--recursive` part also downloads the third-party libraries):

1. Open the **Start** menu, type `Developer PowerShell for VS 2022` and open it.
2. Go to the folder where you keep projects, for example: `cd C:\Dev`
3. Run: `git clone --recursive https://github.com/theviktan/magecap-bellows.git`
4. Run: `cd magecap-bellows`

   (If you cloned with GitHub Desktop instead, open this PowerShell in the repository folder and
   run `git submodule update --init --recursive` once.)

Build:

5. Run: `cmake --preset windows`
6. Run: `cmake --build build/windows --config Release`
7. Start the editor: `build\windows\bin\BellowsEditor.exe`

   You can also open `build\windows\MageCapBellows.sln` in Visual Studio, right-click
   **BellowsEditor** in Solution Explorer, choose **Set as Startup Project**, and press **F5**.

Run the tests: `ctest --test-dir build/windows -C Release --output-on-failure`

(Debug and Release builds share the `bin` folder; build with `--config Debug` when you want to debug the engine in Visual Studio.)

## Building on Linux (Ubuntu 24.04 or newer)

```bash
sudo apt install build-essential cmake ninja-build git python3-dev glslang-tools \
    libvulkan-dev mesa-vulkan-drivers libx11-dev libxrandr-dev libxinerama-dev \
    libxcursor-dev libxi-dev libwayland-dev libxkbcommon-dev
curl --proto '=https' --tlsv1.2 -sSf https://sh.rustup.rs | sh -s -- -y   # Rust, for AccessKit
git clone --recursive https://github.com/theviktan/magecap-bellows.git
cd magecap-bellows
cmake --preset linux-release
cmake --build build/linux-release
./build/linux-release/bin/BellowsEditor
ctest --test-dir build/linux-release --output-on-failure
```

The engine needs Python 3.11 or newer with its development files (`python3-dev`); 3.13 is the
tested version.

The first build downloads AccessKit's Rust crates from crates.io (at the versions its
`Cargo.lock` names), so it needs an internet connection; later builds don't.

## Your first game

1. Start the editor. The **Project Manager** opens: click **New Project**, type a name, keep or
   change the location (**Browse...**), pick **3D** (or **2D**) and **3D Starter** (or **2D
   Starter**), and click **Create & Open**. A 2D project opens in the 2D view. Every
   project you open is listed there with search, sorting and favorites (the star); **Import** adds
   an existing `.bproject` and **Scan** finds all projects in a folder. Come back to it any time
   with **File → Project Manager...**.
2. Use **Entity → 3D Object** to add shapes, select them in the viewport or the **Hierarchy**
   panel, and move them with the gizmo (**W** move, **E** rotate, **R** scale; hold **Ctrl** to snap, or click the magnet in the viewport's toolbar to snap all the time).
   Fly around the viewport with the **right mouse button** held plus **W A S D**.
3. Right-click an entity in the **Hierarchy** and choose **Attach Script...**. Pick **ForgeScript**
   or **Python**, keep the suggested path (for example `Scripts/Cube.forge`) and click **Create**.
   The new script opens in the **Script** workspace: type your code, press **Ctrl+S** to save, and
   click **Scene** (the cube at the top of the rail on the left) to go back to the 3D view. (You can also create scripts
   in the **Content** panel with right-click → **ForgeScript Script** / **Python Script**, and drag
   a script onto an entity in the Hierarchy to attach it.)
4. Press **Play** (Ctrl+P) to run the game in its own window, the way it runs once exported; F5 plays
   the project's start scene, F6 the open scene, and F8 (or closing the game window) stops it. The game's
   messages appear in the Console. To play inside the editor viewport instead (with the ForgeScript
   debugger and the live Inspector), pick **Editor viewport** in the small menu next to Play.
5. **File → Save Scene** (Ctrl+S), then **File → Export Game...** to build a standalone game.

`Projects/FeatureTest` is a complete sample: open it with **Open Project** and press Play.

## Repository layout

| Folder | Contents |
|--------|----------|
| `Bellows/` | Engine (static library) and shaders |
| `BellowsEditor/` | Editor |
| `BellowsRuntime/` | Game runtime (exported games use it) |
| `BellowsTests/` | Unit, GPU and automation tests |
| `ForgeScript/` | The ForgeScript language: compiler, virtual machine, `forgescript` tool, tests |
| `Python/bellows/` | The `bellows` Python package |
| `Projects/FeatureTest/` | Sample project that uses every feature and tests the scripting API |
| `Projects/FeatureTest2D/` | The 2D sample project, which tests the 2D engine at work |
| `Tools/` | Agent CLI and build tools |
| `docs/` | Scripting, ForgeScript and automation reference |

Contributors (human or AI) should read [AGENTS.md](AGENTS.md) first. Plans for 2D, ForgeScript and
MageCap Forge integration are in [docs/Roadmap.md](docs/Roadmap.md).

## License

MageCap Bellows and MageCap ForgeScript are free and open source under the
[Apache License 2.0](LICENSE). Copyright 2026 MageCap Games; see [NOTICE](NOTICE).

Built by MageCap Games. AI tools assist with development; every change is directed, reviewed and tested by a human developer before release.

The games you make with Bellows are yours: you can sell them under any license you choose, with
no royalties. An exported game includes the engine's license and notice files
(`Bellows-LICENSE.txt` and `Bellows-NOTICE.txt`) because it contains the Bellows runtime.

Bellows also uses open-source libraries, fonts and CC0 assets under their own licenses; see
[ThirdPartyNotices.md](ThirdPartyNotices.md). Exported games include that file too.
