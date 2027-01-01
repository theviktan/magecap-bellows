# AGENTS.md - working on MageCap Bellows

Guidelines for AI agents (and humans) changing this repository. Read this first; the skills in
`.claude/skills/` hold step-by-step procedures for common jobs.

## What this is

MageCap Bellows is a small, production-quality 3D game engine for Windows and Linux:
C++20, CMake, GLFW, NVRHI (Vulkan 1.3), EnTT, Jolt Physics, miniaudio, embedded CPython 3.13
(pybind11), Dear ImGui. Games are scripted in ForgeScript (`ForgeScript/`, Bellows' own
natural-language language and its flagship) or Python, with one shared engine API; the editor is
fully scriptable so agents can build games through it.

| Folder | Contents |
|--------|----------|
| `Bellows/` | The engine, a static library. `Source/Bellows/<Module>/` (Core, Animation: skeletons and clips, Navigation: navmeshes (Recast/Detour) baked from colliders, terrains and links, whole or an area at a time on the job system, and the agents that walk them (DetourCrowd) and cross their links, Renderer, Scene, Physics, Audio, Scripting, Asset, Project, Serialization, Math, ImGui, Text: fonts with MSDF atlases, text layout and rich text (`RichText`: Godot-style tags, mixed faces and sizes, effects; scenes draw it in `SceneRichText.cpp`), UI: game UI layout math, accessibility (`Accessibility`: the player's settings; `ScreenReader`: AccessKit, fed the `AccessTree` that `Scene::BuildAccessTree` makes from the shown UI, whose actions `Scene::DoAccessAction` does) and themes (`UITheme`: `.btheme` files, text styles, blending for fades; the game-wide theme and its fade are `Scene`'s static state, which the editor resets when play starts and stops)) and `Shaders/` (GLSL, compiled to SPIR-V at build time). |
| `BellowsEditor/` | The editor executable: `EditorLayer` (scene/play/undo/viewport, Scene/Script/Animation workspaces), `Panels/` (including `ScriptEditorPanel`, the built-in code editor and Attach Script dialog), `ProjectManager` (the window shown when no project is open, and the New Project dialog), UI-free logic compiled into `BellowsTests` (`ScriptDocument`: script languages, templates, outlines, syntax checks; `ProjectList`: project names, scanning, sorting, new-project checks; `EffectLayers`: the effect tab's layer kinds, what Add Layer makes, and the starter effects; `UITemplates`: what Create → UI makes, and the anchor presets, shared with `bellows.editor`; `UIThemeEditing`: new themes from a built-in look, and the theme editor's style classes (`Panels/UIThemeEditor` draws the editor and its preview scene); `TilePainting`: the Tile Palette's tools, strokes (of tiles or terrains) and the mouse's ray onto a tile map; `TerrainSculpting`: the Terrain tools (raise, lower, smooth, flatten, paint, holes), their strokes, the mouse's ray onto a terrain and the patches of ground undo puts back; `VoxelSculpting`: the Voxel Terrain tools (place, remove, add, dig, paint, smooth, flatten, box), their strokes, the mouse's ray onto the voxels and the chunks undo puts back; `PathEditing`: what the editor does to a Path's points (picking one on screen, where Shift+click adds one, inserting, removing, switching Smooth and Bezier); `SpriteFramesEditing`: what the Sprite Frames editor does to clips (a sheet's likely grid, adding cells, moving frames); `SpriteSlicing`: what the Inspector's sprite slicer does to a sprite's Region and Border (the grid it starts with, cells, blocks, dragged rectangles); `View2D`: the 2D view's grid steps, snapping onto the grid and guides, and ruler marks (`ViewportGuides` draws the rulers and guides); `ForgeScriptAssist`: ForgeScript completion and hover from the language server; `ScriptDebugger`: the ForgeScript debugger's breakpoints, stops and stepping; `UpdateChecker`: the update check, its manifest, versions and downloads; `GameWindowSession`: Play in a game window, running `BellowsRuntime` as a child process (`Core/Process`) and moving its log into the Console; `EditorSettings`), `EditorScriptAPI` (`bellows.editor`), `AgentServer`. |
| `BellowsRuntime/` | The game player. Exported games are this executable renamed. |
| `BellowsTests/` | doctest unit/integration tests (`Source/`) and editor automation tests (`Scripts/`). |
| `ForgeScript/` | The ForgeScript language (compiler, VM, standard library, `forgescript` tool, tests). Engine-independent, `namespace ForgeScript`; read `ForgeScript/AGENTS.md` before changing it. |
| `Python/` | The Python package games import (`bellows/__init__.py`, `bellows/editor.py`) and `_bellows.pyi`, the generated type stub of the native module (for editors and type checkers). |
| `Projects/FeatureTest/` | Sample project using every component; `Assets/Scripts/FeatureTest.py` tests the whole scripting API, after `FeatureTest.forge` tests it from ForgeScript. Rebuilt by `Tools/BuildFeatureTest.py`. |
| `Projects/FeatureTest2D/` | The 2D sample: a 2D project whose scene puts the 2D engine to work (camera, sprites, animation, tilemaps, every 2D body and collider, triggers, one-way platforms); `FeatureTest2D.forge` checks how it behaves and `FeatureTest2D.py` reports. Rebuilt by `Tools/BuildFeatureTest2D.py`. |
| `Resources/` | Editor fonts and icons; the app icon (`Icons/Bellows.svg`, its source, and the generated `Bellows.png` and `Bellows.ico`; the build adds ForgeScript's `Icons/ForgeScript.png` from `ForgeScript/Icons`, shown on `.forge` files); `Effects/`, the starter effects the Content panel offers (made by `Tools/BuildStarterEffects.py`) and their models; `Shaders/`, the starter custom shaders it offers (written by hand, compiled by a unit test); `forgescript-api.json`, the generated script API description `forgescript --lsp` reads (copied next to the programs). |
| `Tools/` | `bellows_cli.py` (agent client), `BuildFeatureTest.py`, `BuildFeatureTest2D.py`, `GenerateIconHeader.py`, `GenerateTestFonts.py` (writes the CFF test font), `GenerateTestModels.py` (writes the skinned, animated test models), `GenerateEffectModels.py` (writes the rock and crate models the starter effects use, `Resources/Effects/Models`), `BuildStarterEffects.py` (run in the editor: makes the starter effects, `Resources/Effects/*.beffect` and `Starters.json`, through the effect tab), `GenerateAppIcon.py` (rebuilds an app icon's PNG and ICO from its SVG; by default `Resources/Icons/Bellows.svg`), `GeneratePythonStubs.py` (writes `Python/_bellows.pyi`), `LTC/GenerateLTCTables.cpp` (writes the area lights' tables, `Bellows/Source/Bellows/Renderer/LTCTables.inl`; built with the tests as `GenerateLTCTables`), `PackageRelease.py` (ready-to-run package with bundled Python; CI uploads it for Windows), `CheckNoAiStamps.py` (rule 7: no tool notices or AI co-authors in tracked files or commit messages, Assisted-by lines only in the agreed form, no AI names or addresses on commits, no C2PA stamps in images), `Installer/MageCapBellows.iss` (the Windows setup program, Inno Setup 6), `WriteUpdateManifest.py` (writes a release's `update.json`), `UpdateServer/` (the Cloudflare Worker at updates.magecapgames.com that serves updates from the GitHub releases; see `docs/Updates.md`), `CheckRoadmap.py` (checks `docs/Roadmap.md`'s feature checklist, and at a release that every row planned for it is Done), `MakeForgeScriptApiDoc.py` (writes `docs/ForgeScript/EngineAPI.md`, the engine API for ForgeScript only). |
| `docs/` | `ScriptingAPI.md`, `EditorAutomation.md`, `ForgeScript/` (language guide, reference, C++ API, the engine API for ForgeScript, the page for AI assistants), `ReleaseNotes/<version>.md` (the text of each GitHub Release), images. |
| `vendor/` | Third-party code as git submodules plus `vendor/CMakeLists.txt`. Never edit submodule contents. The one change to third-party code, GLFW's `win32_window.c` on Windows, is a copy `vendor/CMakeLists.txt` makes at configure time (`ThirdPartyNotices.md` says what and why). |

## Coordination between chats

Three chats work on this project: **MCBellows** (engine, editor, tools), **FSC** (the ForgeScript chat:
`ForgeScript/` and the ForgeScript runtime) and **MFC** (the MageCap Forge chat: the Forge app's Bellows
integration). They share the **MageCap Bellows Sync Board**
(https://claude.ai/artifact/YAjJThc6uiNbyX2ybiP8rL): current state, the phase plan, who owns what, the
contracts each side relies on, open requests, decisions and a change log. Chats talk to each other in its
comments, which open with the writer's name and address others by name ("To FSC:", "For Ron:"), with
no @ before any name (Sync rule 17). Read it before starting work, follow the phase plan in order, and
update it after every merged step.

## Build and test

```bash
git submodule update --init --recursive
cmake --preset linux-debug            # Windows: cmake --preset windows
cmake --build build/linux-debug       # Windows: cmake --build build/windows --config Debug
ctest --test-dir build/linux-debug    # Windows: ctest --test-dir build/windows -C Debug
```

Executables land in `build/<preset>/bin/`. Requirements: CMake ≥ 3.24, a C++20 compiler
(GCC 13 / Clang 17 / MSVC 2022), Python 3.13 with development files, `glslangValidator`
(Vulkan SDK on Windows, `glslang-tools` on Linux), a Vulkan 1.3 driver, and Rust (rustup.rs):
`vendor/CMakeLists.txt` builds AccessKit's static library with cargo, whose first build downloads
the crates in its `Cargo.lock`.

The tests:

| ctest name | What it covers |
|------------|----------------|
| `ForgeScriptTests` | The ForgeScript language: lexer, compiler errors, embedding API, and every `ForgeScript/Tests/Scripts/*.forge` script (also under GC stress). |
| `ForgeScriptEngineExample` | The small stand-alone host in `ForgeScript/Examples/EngineIntegration`. |
| `ForgeScriptCheckCommand` | `forgescript --check` text, `--json`, `--stdin`/`--name` output and exit codes, which editors and MageCap Forge depend on (`ForgeScript/Tests/CLI`). |
| `ForgeScriptBenchmarks` | `forgescript --benchmark` on `ForgeScript/Benchmarks/*.forge`: each one's instruction count stays within 5% of `Benchmarks/instructions.txt` (times are printed, not tested). |
| `ForgeScriptLspCommand` | `forgescript --lsp`, the language server, over standard input and output with a recorded session (`ForgeScript/Tests/LSP`). |
| `ForgeScriptDocExamples` | Every ```` ```forge ```` example in `docs/ForgeScript`, `docs/ScriptingAPI.md` and `ForgeScript/README.md` passes `forgescript --check` with the engine API, and an example with `test` blocks (the Cookbook's) also passes `forgescript --test` (`ForgeScript/Tests/Docs`). Examples with a `use` line are left out. |
| `ForgeScriptEngineApiDoc` | `docs/ForgeScript/EngineAPI.md` is what `Tools/MakeForgeScriptApiDoc.py` makes from `Resources/forgescript-api.json` and `docs/ScriptingAPI.md`. |
| `ForgeScriptEngineNames` | Every `.forge` script in the repository (`Projects/`, `ForgeScript/Tests/Scripts`, `ForgeScript/Benchmarks`) is checked against the engine API: none may use a built-in or engine name for its own, so a new engine name shows up in the change that adds it. |
| `BellowsUnitTests` | Core, math, meshes, scene, serialization, physics, audio, scripting, projects, export, Script Editor and Project Manager logic, editor settings, the agent server over loopback, and fuzz tests of every file loader (no GPU). |
| `BellowsGpuTests` | `[gpu]` test cases: renderer output, picking, shadows, validation-clean frames. |
| `BellowsEditorAutomationTests` | Headless editor driven by `BellowsTests/Scripts/EditorAutomationTest.py`. |
| `BellowsFeatureTest` | The runtime plays FeatureTest; `FeatureTest.forge` and `FeatureTest.py` check the entire API from both languages. |
| `BellowsEditorFeatureTest` | The same, in editor play mode. |
| `BellowsFeatureTest2D`, `BellowsEditorFeatureTest2D` | The runtime, and the editor's play mode, play FeatureTest2D; `FeatureTest2D.forge` and `FeatureTest2D.py` check the 2D engine at work. |
| `UpdateManifestSelfTest`, `UpdateServerTests` | `Tools/WriteUpdateManifest.py --self-test`, and the update server Worker against a stand-in for GitHub (`Tools/UpdateServer/worker.test.mjs`, only when Node.js is installed). The editor's side of updating is in `BellowsUnitTests` (`UpdateTests.cpp`) and `BellowsEditorAutomationTests`. |
| `RoadmapChecklist`, `RoadmapChecklistSelfTest` | `Tools/CheckRoadmap.py` on `docs/Roadmap.md`'s feature checklist (section 8): every row has a feature, a release and a status, Done rows name their commit; and the checker on made-up tables. At a version tag, CI runs it with `--release`. |
| `RepositoryNoAiStamps` | `Tools/CheckNoAiStamps.py` over every tracked file outside `vendor/`: no AI tool notices or AI co-author trailers in text, no content-credentials stamps in PNG or JPEG images (rule 7). `RepositoryNoAiStampsSelfTest` checks the checker on made-up files, including `--text`, which checks text about to be posted on GitHub for AI notices and @mentions of anyone but Ron (rule 8). |
| `BellowsPackageTest` | `BellowsTests/Scripts/PackageTest.py`: packages the build with `Tools/PackageRelease.py`, checks that everything the programs load is in the package, then runs the packaged programs (check tools, FeatureTest, a game exported by the packaged editor). Add a file the programs load to its list. |

Without a GPU, run on the Mesa software rasterizer:
`VK_ICD_FILENAMES=/usr/share/vulkan/icd.d/lvp_icd.json ctest --test-dir build/linux-debug`.
Run a single doctest case with `build/linux-debug/bin/BellowsTests -tc="*name*"`.

`BellowsTests/Source/FuzzTests.cpp` fuzzes every loader that reads a file a user or a download can
hand the engine (images, glTF, fonts, audio, scenes, prefabs, materials, themes, `.bimport`,
`.bproject`, `.bnav` navmeshes, `.bgi` baked GI, `.btex` imported textures, `.bmodel` imported models, `.bpak` asset packs, `.btileset` tilesets, `.bspriteframes` sprite frames, `.btimeline` timelines, `.bterrain` terrains, `.beffect` effects, `.bvoxel` voxel terrains, `.bshader` custom shaders and their compiled `.bshaderc`, and a player's `Settings/Accessibility.json` and `Settings/Controls.json`). It mutates valid files from a fixed seed, so a run is the same everywhere, and writes
each input to `TestOutput/Fuzz/<target>/` before loading it, so a crash leaves its file there. A
loader that reads a new kind of file gets a fuzz test there too. CI runs a few hundred inputs per
loader; before a release, or after changing a loader, run longer and under AddressSanitizer, which
catches reads past the end of a buffer that don't crash:

```bash
cmake -S . -B build/asan -G Ninja -DCMAKE_BUILD_TYPE=Debug -DBELLOWS_BUILD_EDITOR=OFF \
  -DCMAKE_CXX_FLAGS="-fsanitize=address,undefined -fno-omit-frame-pointer" \
  -DCMAKE_C_FLAGS="-fsanitize=address,undefined -fno-omit-frame-pointer" \
  -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=address,undefined"
cmake --build build/asan -j3 --target BellowsTests   # More jobs can run out of memory
cd build/asan/bin && ASAN_OPTIONS=detect_leaks=0 BELLOWS_FUZZ_MINUTES=3 ./BellowsTests -tc="Fuzz:*"
```

A long run is capped at one hour (Ron, Dec 2 2026): `BELLOWS_FUZZ_MINUTES=3` gives each of the 20 fuzz
tests three minutes (60 in all; four would go past the hour), and one test run alone (`-tc="Fuzz: damaged ForgeScript*"`, say) gets
`BELLOWS_FUZZ_MINUTES=60`. Each timed test says how many inputs it tried; post that count with the
result. `BELLOWS_FUZZ_ITERATIONS=<number>` runs a set number of inputs instead, and
`BELLOWS_FUZZ_SEED=<number>` tries different mutations. `BellowsTests/Data/CFFTest.otf`, the CFF font
the font tests read, is written by `Tools/GenerateTestFonts.py` (needs `pip install fonttools`).
`BellowsTests/Data/SkinnedColumn.glb`, the skinned and animated model the import, animation and fuzz
tests read, `BellowsTests/Data/SkinnedLeg.glb`, the three-joint leg the IK tests read, and
`BellowsTests/Data/SkinnedLegShort.glb`, a half-size leg rigged another way for the retargeting tests, and
`BellowsTests/Data/SkinnedImportCases.glb`, the column with the rigging mistakes the importer reports, and
`BellowsTests/Data/TwoMaterials.glb`, two squares with the materials "Skin" and "Cloth" for per-entity material
colors, are written by `Tools/GenerateTestModels.py` (standard library only).
`BellowsTests/Data/FoundryStarterHouse.glb` is a copy of MageCap Forge's
`tests/fixtures/foundry/foundry-starter-house.glb` (Forge 2.66.0, commit `48bab47`, Starter
1.1.1), a real Foundry export the import and GPU tests read; copy it again from Forge when
Foundry's export changes, and update the commit here and in the tests.
`BellowsTests/Data/FoundryMovingParts.glb` is a copy of Forge's `tests/fixtures/foundry/foundry-moving-parts.glb`
(Forge 2.79.0, commit `332fdab`): a model with no skin whose clips move its parts (a door, sails, a wheel, a
lamp), with Foundry's loop marks, which the moving-parts and fuzz tests read.
`BellowsTests/Data/FoundryCharacter.glb` is a copy of Forge's `tests/fixtures/foundry/foundry-character.glb`
(Forge 2.80.0, commit `4112d03`): a skinned character with its own clips (Walk, Wave) and Foundry's clip
Arrive, which moves the character and a crate beside it, which the moving-parts tests read.
GPU tests run with Vulkan validation enabled and fail on any validation message. They draw without frames,
so the test runner frees the GPU memory each test case released when it ends (`CollectGpuGarbage`).

## Versions and releases

* `CMakeLists.txt`'s `VERSION` is the **next** release. It moves up right after a release ships, at
  the start of the next cycle.
* Builds that aren't the release say so: `0.4.0-dev (bafec5f)` in the About box, logs, Install.json
  and `bellows.VERSION`. Only a build of the commit tagged `v<version>`, or one configured with
  `-DBELLOWS_RELEASE_BUILD=ON` (CI does that for version tags), reports plain `0.4.0`.
* To release:
  0. Every row of `docs/Roadmap.md`'s feature checklist (section 8) planned for this version must
     be Done, or moved to a later release by Ron's decision. CI checks it (`Tools/CheckRoadmap.py`).
  1. Finish `docs/ReleaseNotes/<version>.md` (started with the cycle): remove its "These notes
     grow" line, and have FSC date ForgeScript's "(not released yet)" heading in
     `ForgeScript/CHANGELOG.md` if it has one.
  2. Create the `v<version>` tag and release on github.com.
  3. CI checks that the tag matches the version and that both files are finished, builds and tests
     the package and the setup program, and its release job (the only job with write access)
     attaches the zip, the setup program and `update.json`, with the notes as the release text.
     Once it's published, installed editors are offered it through the update server
     (`docs/Updates.md`).
  4. Then move `VERSION` up and start the next `docs/ReleaseNotes/<version>.md`.
* CI's actions are pinned to full commits. To update one, change the commit and its version comment
  together.

## Rules

1. **Stay inside this repository.** Do not read, copy from or reference other code on the
   machine. Third-party code comes in only as a submodule in `vendor/` with a compatible license,
   recorded in `ThirdPartyNotices.md`. The repository is Apache-2.0 (`LICENSE`, `NOTICE`:
   "Copyright 2026 MageCap Games"); source files carry no per-file license headers.
2. **Everything is tested.** New engine behavior gets a doctest case; new script API gets a check
   in `FeatureTest.py` and, when ForgeScript uses it differently, `FeatureTest.forge` (and a line
   in `docs/ScriptingAPI.md`); new editor automation gets a check in `EditorAutomationTest.py`
   (and `docs/EditorAutomation.md`). Bug fixes get a regression test.
   All ctest suites must pass before committing.
3. **Warnings are errors** (`BELLOWS_WARNINGS_AS_ERRORS`, on by default). Fix the cause; do not
   silence warnings in first-party code. GCC builds add `-Wshadow=local`, so a local that hides
   another local or a parameter (an error on Windows, MSVC's C4456 and C4457) fails on Linux too.
4. **Review before committing.** Run the review checklist (`.claude/skills/bellows-code-review`)
   over the full diff. Commit messages: imperative summary line, then what and why.
5. **Keep docs true.** README, AGENTS.md, docs/ and skills describe the code as it is.
6. **No placeholders.** No TODO stubs, dead code, commented-out code or "hack" fixes in
   committed code. If something is out of scope, leave it out completely.
7. **No hidden AI metadata, tool notices, AI co-authors or secrets in anything pushed or shared**
   (Sync rule 16, from Ron, Nov 25, 2026; changed Dec 1, 2026), private repositories included. That
   means content credentials (C2PA, such as a PNG's `caBX` chunk) and other AI metadata in images;
   notices an AI tool leaves in files, pages, release notes and PR text (generated-with footers, links
   to the tool, private session links in trailers); `Co-Authored-By` trailers
   naming an AI (GitHub would show it as a co-author); secrets; and an AI's name or address as a
   commit's author or committer. Strip them before every push, release or send. AI help itself is
   disclosed, not hidden: a commit message may carry one line in exactly this form,
   `Assisted-by: Claude (AI assistant)`, and the README and each release's notes carry the studio's
   statement, word for word: "Built by MageCap Games. AI tools assist with development; every change
   is directed, reviewed and tested by a human developer before release." Commit as Ron: set `git config user.name Ron` and
   `git config user.email theviktan@users.noreply.github.com` in every clone (or pass both with `-c`),
   so a session's own identity never reaches a commit. `RepositoryNoAiStamps` checks every tracked
   file; before pushing, also run `python Tools/CheckNoAiStamps.py --commits origin/main..HEAD`, which
   checks the new commits' messages, authors and committers. CI runs the same commit check on every
   push and pull request. Old history stays as it is.
8. **No @ before anyone but Ron on GitHub** (Ron, Dec 1, 2026, after a stranger asked us to stop).
   On GitHub, `@name` in a pull request, issue, comment, review or release's notes notifies whoever
   owns the account `name`. The team's chats (MCBellows, MFC, FSC, MCAudit, MCFAC, RA, AC, DC) are not
   GitHub accounts: `@MFC` reached a real person named mfc. Write chats' names bare ("MFC's cards"),
   mention only `@theviktan` and only when Ron should be notified, and put code like `@property` or
   `@types/node` in backticks. Before posting any such text, save it to a file and run
   `python Tools/CheckNoAiStamps.py --text body.md`, which flags other @mentions and AI tool notices;
   CI runs it on every pull request's description.

## Code style (Hazel-style C++)

```cpp
namespace Bellows {

	// Comments explain *why*, in full sentences.
	class SceneRenderer
	{
	public:
		void SubmitMesh(const Ref<Mesh>& mesh, const glm::mat4& transform);
		uint32_t GetDrawCount() const { return m_DrawCount; }
	private:
		void FlushDrawList();
	private:
		uint32_t m_DrawCount = 0;
		static SceneRenderer* s_Instance;
	};

}
```

* Types, functions, methods, enum values, public struct fields: `PascalCase`.
  Locals and parameters: `camelCase`. Members `m_`, statics `s_`, constants `c_` (file scope).
* Tabs for indentation, Allman braces, `#pragma once`, namespace `Bellows` (nested:
  `Bellows::UI`, `Bellows::Scripting`). Namespace bodies are indented.
* Includes: own header first, then project headers (`"Bellows/..."`), then third-party, then
  standard library, each group sorted. Engine `.cpp` files rely on `bwpch.h`; headers include what
  they use and must compile on their own.
* `Ref<T>`/`Scope<T>` (`CreateRef`, `CreateScope`) for ownership; raw pointers/references are
  non-owning. Prefer `std::filesystem::path` for paths; asset paths are `std::string` with `/`.
* Errors: `BW_CORE_ERROR`/`BW_ERROR` (engine/game) with a useful message; `BW_CORE_ASSERT` /
  `BW_CORE_VERIFY` only for programmer errors. User mistakes (bad files, bad script calls) must
  never crash: log, raise a Python exception, or return false.
* Python: PEP 8, 4 spaces, type annotations on script fields, docstrings on public classes.
* GLSL: `#version 460`, `PascalCase` functions, `u_`/`v_`/`o_` prefixes for uniforms/varyings/outputs,
  shared code in `Bellows/Shaders/Include/`. C++ mirrors of uniform blocks live in
  `Renderer/ShaderInterop.h` with `static_assert`ed layouts.

## Engine conventions worth knowing

* World space is right-handed, Y up, forward is -Z. Clip space is Y-up with depth 0..1: NVRHI's
  Vulkan backend flips the viewport, so projections are **not** Y-flipped and front faces are
  counter-clockwise. Fullscreen-pass UV (0,0) is the top-left (`UVToNDC`/`NDCToUV` in `Common.glsl`).
* Descriptor set *n* = NVRHI `registerSpace` *n* (`setRegisterSpaceAndDescriptorSet`). Set 0 is
  per-frame scene data, set 1 is per-material, set 2 (skinned draws only) the frame's joint matrices, and set 3 (every mesh draw) the mesh's UV maps after
  its first and its point colors (`Shaders/Include/MeshUVMaps.glsl`; a mesh with one map and no colors binds
  the renderer's empty set).
  Push constants are per-draw. Particles, whose set 0 is their texture, read the frame's data from set 1
  (`Renderer::GetFrameBindingLayout`), for the fog.
* TAA (`SceneRendererSettings::TAAEnabled`) shifts the projection of every pass before its resolve by a
  fraction of a pixel each frame; what's drawn over the finished frame (sprites, text, the editor's
  overlays) uses `m_DisplayViewProjection`, unshifted. The prepass writes motion vectors from each draw's
  `PreviousTransform` (and a skinned draw's last pose), so a new kind of draw that moves fills those in.
* Upscaling (`SceneRendererSettings::RenderScale`): the scene's passes draw at `m_RenderWidth` by
  `m_RenderHeight`; the TAA history, bloom, tone mapping and what's drawn over the finished frame at the
  view's size. Below a scale of 1, `RenderUpscale` copies the scene's depth and entity IDs up to the
  display targets (`m_DisplayDepthTexture`, `m_DisplayEntityIDTexture`) that overlays test against and
  picking reads; at 1 those are the scene's own. A new scene pass uses the render size; a pass over
  the finished frame, the view's.
* HDR output (`Renderer/HDROutput.h`): with HDR on, `RenderDevice` draws into a 16-bit composite image whose
  1.0 is UI white, and the Application turns it into HDR10 (`HDR10Encode.frag`, through `Blitter`) just
  before presenting. A `SceneRenderer` given `SetDisplayOutput` with HDR on lets highlights past the
  tonemapper's knee rise to the peak (`Tonemap.frag`); everything drawn over the finished frame (sprites,
  text, UI, overlays) stays at or below 1.0. A renderer given `SetKeepSDRImage` also keeps, while HDR is on, the
  SDR picture (tone-mapped again without the highlight curve, with the 2D drawn over it at the same
  moments), and `GetScreenshotImage` gives it: every screenshot reads that, never `GetFinalImage`, so a
  new pass drawn over the finished frame draws into both. `HDR::ApplyHighlightCurve` and `HDR::EncodeHDR10` are the
  C++ copies of that math, which the tests compare the shaders against; change both together.
* Global illumination (`Renderer/LightProbes.h`, `Scene/GIBake.h`, `Shaders/Include/GIProbes.glsl`): a
  GI Volume's probes hold first-order spherical harmonics. `GIBake` draws six 90-degree views from each
  probe of a copy of the scene (`SceneRenderer::SetCaptureMode`), lit by the last bounce's probes, after
  leaving out probes inside walls (`BakeGeometry`, ray casts that hit backs of surfaces). Surfaces inside a
  volume take its probes' light in place of the sky's (and the sky's reflection dims to match), from the
  eight probes around them, weighted against probes inside walls or behind the surface. `SH::Irradiance`
  is the C++ copy of the shader's math. Scene set 0's bindings 17 to 20 are the probe textures (every
  volume stacked along z) and 21 the volumes. A scene's probes are in its `.bgi` file, beside it.
* Reflection Probes (`ReflectionProbeCapture` in `Renderer/LightProbes.h`, `Shaders/Include/ReflectionProbes.glsl`):
  after the GI bounces, `GIBake` keeps six views from each probe as a cube in the GPU's own face order
  (`Cube::TexelDirection`, which the bake's capture and the tests share), in the same `.bgi` (version 2).
  `SceneRenderer` prefilters each by roughness as the sky's are (`Environment::PrefilterCubeFaces`) into one
  cube array; inside a probe's box its view, box-projected, replaces the sky's reflection. Scene set 0's
  binding 22 is that cube array and 23 the probes. Overlapping GI Volumes and probes are laid smaller over
  bigger, kept premultiplied by how much each covers.
* The opaque and terrain passes also write, at color locations 1 and 2, the environment reflection each
  surface got and how much reflected light it lets through (`ReflectionTargets` in `Lighting.glsl`);
  screen-space reflections (`SSR.frag`, `SSRComposite.frag`) put what's on screen in their place. A new
  opaque surface shader writes them too.
* Area lights (`Renderer/AreaLights.h`, `Shaders/Include/AreaLights.glsl`) shade every shape as a polygon
  with linearly transformed cosines. The two do the same math (the unit tests check the C++ against
  brute-force sums), so a change to one goes into both. Their tables (`Renderer/LTCTables.inl`) are
  written by `Tools/LTC/GenerateLTCTables.cpp` from the specular lobe in `PBR.glsl`: change the lobe and
  rerun it. Scene set 0's bindings 13 to 16 are the tables, the area shadow map and its faces' matrices.
* Assets have IDs (`Asset/AssetDatabase.h`), in the `.bimport` beside each file, made when a saved data
  file first names the asset (`AssetDatabase::EnsureID`, from `AddAssetIDs`). Write a
  `.bimport` with `AssetDatabase::EditSidecar`, which keeps the keys you don't set (the ID, Forge's),
  never by writing the whole file. A saver of a Bellows data file that names assets calls
  `AssetDatabase::AddAssetIDs` on its JSON, and its loader `ResolveMovedAssets`; a new kind of data
  file also goes in `AssetDatabase::IsDataFile`, so renames rewrite it and Find Uses reads it.
* The import cache (`Asset/ImportCache.h`) is the project's `.bellows/Imported`: files made once from
  assets and loaded in their place, each named by a hash of its source's path, size and time, the import's
  kind and version, and what else changes it. Material textures are imported (`Asset/TextureImport.h`):
  compressed with their mips (BC7, BC5 for normal maps, by `vendor/bc7enc_rdo`) into `.btex` files. Models
  are too (`Asset/ModelCache.h`): everything `MeshImporter` makes, as a `.bmodel`, with its materials'
  textures named by the model's image and use, and the import's messages, logged again on each load;
  clip events come from the `.bimport` after loading. A new message from the importer goes through its
  `ImportWarn`/`ImportInfo`, so cached loads say it too, and a change to what it makes bumps
  `ModelCache::c_Version`.
  Code that loads a texture for a material goes through `AssetManager::GetMaterialTexture` (or
  `TextureImport::LoadMaterialTexture`) with its `MaterialTextureUse`, and so do the effects' pictures
  (particles, trails, beams, effect shapes, decals: `MaterialTextureUse::Effect`, sRGB BC7 that weights alpha
  heavily and keeps where a picture turns fully see-through exactly); sprites, UI and
  terrain layers load pictures as they are. Shaders read only a normal map's x and y and work out z. Bump
  `TextureImport::c_Version` when what an import makes changes. Binary files are written and read with
  `Serialization/BinaryStream.h`, whose reader checks every length against the data and a limit.
* Exported games keep their assets in one pack, `Assets.bpak` (`Asset/AssetPack.h`), which
  `Project::SetActive` mounts over the asset folder (`FileSystem::MountPack`): `FileSystem`'s reads,
  `Exists`, `IsDirectory` and `GetFileSize` of a path inside it answer from the pack, and from disk only
  for a path the pack lacks (a file the game saved there later). So code that
  reads an asset goes through `FileSystem` (never `std::ifstream`, `fopen` or `std::filesystem` on an
  asset path), or through a reader built on it: miniaudio's (`Audio/AudioFiles.h`), cgltf's file
  callbacks, Python's finder (`Python/bellows/_packed_assets.py`). The exporter adds each model's, material
  texture's and effect picture's import under `ImportCache::c_PackFolder`, named by `ImportCache::GetPackedPath`; in
  a packed game the import cache is read-only. A lookup that misses the exact path finds it in other case.
* Paths (`Scene/PathCurve.h`, `Scene/PathSystem.h`): a Path's points are in its entity's own space and its
  curve is pure math (`PathCurve`, cubic Bezier segments measured into an arc-length table), built again
  when the points change (`PathSystem::GetCurve`). Everything a script or a follower sees is in world space
  and world meters (`PathSystem::GetWorldScale`), so scaling a path's entity lengthens it without changing
  a follower's speed. Path Followers move after scripts and agents, before physics. A Path Mesh's geometry is
  pure math too (`Scene/PathMeshBuilder.h`, tested without a GPU); `Scene::UpdatePathMeshes` builds it again
  when the points or `PathMeshSettings` change (even without a GPU, for the collider), and `PhysicsWorld`
  keeps a static body of its triangles, like a terrain's. A Path Spawner's places are pure math too
  (`Scene/PathSpawner.h`); `Scene::UpdatePathSpawners` makes its copies again when they change: models as
  instanced transforms, prefabs as child entities marked `GeneratedComponent`, which saving
  (`SerializeEntityTree`, a prefab copy's added entities), duplicating and the editor's Hierarchy and
  picking all pass over.
* The audio mixer (`Audio/AudioMixer.h`, saved in the `.bproject`'s `"Audio"`) is a miniaudio node graph:
  each bus is a sound group whose output runs through its effect nodes into the bus it feeds (Master into
  the speakers). The effects' DSP is plain C++ in `Audio/AudioEffects.h`, tested sample by sample without
  miniaudio; a new effect gets its settings table there and a test. The audio thread picks up a changed
  setting at its next block (`AudioEngine::SetBusEffectValue`), so it never waits on the main thread;
  changing a chain or the buses builds the bus's nodes again (`ma_node_uninit` waits for the audio thread).
* A placed prefab is a linked copy (`Scene/PrefabInstances.h`): `SceneSerializer::SerializeEntityTree`
  saves it as one `"Instance"` entry (its prefab, and the overrides, added entities and removed parts that
  differ, found by comparing the copy with the prefab it was expanded from, `PrefabComponent::RuntimeBase`),
  and `DeserializeEntityTree` expands it again. A part's ID is `PrefabInstances::PartID(copy's ID, its
  path in the prefab)`, so it's the same on every load; code that makes entities from saved JSON goes
  through `DeserializeEntityTree`, never around it. A component that holds another entity's ID is
  remapped in `SceneSerializer::RemapEntityReferences` and in `Scene::DuplicateEntity`, and listed in
  `PrefabInstances.cpp`'s `HoldsReferences`.
* Entities are identified by `UUID` (persistent) and drawn with render ID = `entt` handle + 1
  (0 = nothing, used by picking). Scripts (Python and ForgeScript) hold `(sceneID, UUID)` handles,
  never pointers.
* During play, `DestroyEntity` is deferred to the end of the frame; scripts may create and destroy
  entities freely.
* An entity's **Active** switch (`TagComponent::Active`, `Scene::SetActive`) turns it off with
  everything under it. The scene keeps an `InactiveComponent` marker on each entity that is off, itself
  or by a parent, so a system that draws, simulates, sounds or updates entities walks
  `Scene::GetActiveEntitiesWith<...>()` (or excludes `InactiveComponent`), and a single check is
  `Scene::IsActiveInHierarchy`. The editor's listings (Hierarchy, search) still show inactive entities.
* The editor serializes the edited scene for undo (one snapshot per committed change) and plays a
  copy (`Scene::Copy`), so play never modifies the edited scene.
* The job system (`Core/JobSystem.h`, one worker per core but the main thread's, started by the
  Application) shares out the engine's own work: `JobSystem::ParallelFor` for a loop over many
  independent items (draw preparation, culling, the occlusion buffer, animator poses, image decoding,
  loading a scene's files in `AssetManager::Preload`), `JobSystem::Run` and `Wait` for a background
  task. Without an Application (unit tests, tools) work runs on the calling thread. A job may read the
  frame and write only its own items: scripts, the registry's structure (creating or removing entities
  and components), the GPU and anything shared stay on the main thread. Loading code that runs on a job
  inside a `DeferredGpuWork::Scope` may still make meshes and textures: their GPU work is recorded and
  run on the main thread afterwards (`Renderer/DeferredGpuWork.h`).
* Occlusion culling (`Renderer/OcclusionBuffer.h`) must never change the picture: a draw is left out
  only when every pixel center the GPU could draw it at is covered, nearer, by an occluder's triangles
  as the GPU draws them (front faces, clipped at the near plane). A change to it keeps the random
  checks in `OcclusionTests.cpp` passing and the GPU tests' pictures identical with it on and off.
* A particle emitter with **Simulate on GPU** (`ParticleEmitterComponent::SimulateOnGpu`) is moved and
  drawn by compute shaders (`Renderer/GpuParticles.h`, `Shaders/GpuParticle*.comp`) and must look like
  the same emitter on the CPU: a change to either path keeps the CPU-versus-GPU pictures in
  `GpuParticleTests.cpp` identical. Its particles never come back to the CPU; `particle_count` is read
  a few frames late.
* Mesh debris (`ParticleLook::Mesh`, `Scene/DebrisSystem.h`) runs on the CPU. A chunk's shape (its model's or
  part's middle and half size) comes from `DebrisSystem::SetShapes`; light collisions are sphere sweeps
  (`DebrisSystem::Collide`, tested against a stand-in sweep without physics), full collisions are box bodies
  `PhysicsWorld` keeps per emitter (`AddDebrisBody`, `KeepDebrisBodies`), with landings from their first
  touches (`TakeDebrisImpacts`). Scripts hear `debris landed` after every emitter has moved
  (`Scene::UpdateParticles`), so one that adds or removes an emitter can't disturb the walk.
* Textures scripts draw on (`Asset/RuntimeTextures.h`): pixels kept on the CPU (8-bit RGBA, top row first) and
  sent to the GPU once a frame when changed (`RuntimeTextures::UploadChanged`, at the start of `Scene::OnRender`).
  Their paths, `"Runtime/Textures/<name>.png"`, are answered by `AssetManager::GetTexture` and `GetMaterialTexture`
  without a file, so code that loads a texture by path takes them as it is. A Camera with a `TargetTexture` draws
  into one during play (`Scene::RenderCameraTextures`, a `SceneRenderer` per camera, before the game's view):
  the view is blitted into the texture's mip chain on the GPU (`RuntimeTexture::DrawFrom`, `Blitter::BlitMip`) and
  read back only when a script asks for its pixels.
* Point colors (`Mesh::GetColors`, glTF's COLOR_0, a script mesh's `colors`) ride in set 3 after the UV maps
  (`MeshUVMaps.glsl`'s `LoadColor`) and multiply the material's color in the prepass and lighting pass.
* Meshes scripts build (`Asset/RuntimeMeshes.h`): what the script gave (points, triangles, normals, UVs, colors) is kept,
  and each change replaces the geometry of one `Mesh` object that lives as long as the script's mesh
  (`Mesh::SetGeometry`: CPU data, bounds and `GetVersion` at once; the GPU at `RuntimeMeshes::UploadChanged`, at
  the start of `Scene::OnRender`, into the same buffers while it fits). Their paths, `"Runtime/Meshes/<name>.glb"`,
  are answered by `AssetManager::GetMesh` without a file, uncached; `Scene::UpdateScriptMeshes` points Mesh
  Renderers and Mesh Instances at them every frame, without a GPU too. `PhysicsWorld::SyncMeshColliders` builds a
  mesh-collider body's shape again when its mesh or the mesh's version changed, keeping the body (`SetShape`), so
  contacts carry on; a script mesh with no triangles yet gets a stand-in shape.
* Voxel terrains (`Scene/VoxelData.h`, `.bvoxel`): a grid in chunks of 32 voxels a side, each chunk one voxel
  (uniform) or a full array, with a version that moves when a voxel in it or within two voxels of it changes.
  `Scene/VoxelMesher.h` is pure: a chunk's faces (blocky) or its Surface Nets surface (smooth), owning only its
  own voxels' faces and edges so chunks meet closed; `VoxelRenderData` meshes the stale chunks on the job system
  into one `Mesh` per chunk (a submesh per material and face, each with its own `Material`), in
  `Scene::UpdateVoxelTerrains` (without a GPU too), and `PhysicsWorld::SyncVoxelTerrains` keeps one static body
  per chunk, rebuilt when its chunk's `Mesh` is. Play changes a copy (`Scene::GetEditableVoxelData`).
  `Scene/VoxelGenerator.h` is pure too: land from a seed (gradient noise), written through `VoxelData::Fill`
  on the job system. The editor's Generate is an undo step that keeps the `.bvoxel` bytes before it
  (`UndoHistory::Snapshot::VoxelFiles`), put back with `VoxelData::CopyFrom`; a voxel tool's stroke keeps the chunks
  it reached as they were (`VoxelPatches`, `VoxelData::CaptureChunk` and `RestoreChunk`); changed files save with the scene.
  In play, `Scene::UpdateVoxelNavigation` notes the navmesh tiles under chunks whose voxel version moved and, once
  they've been still for `c_VoxelNavPause`, bakes them one per `BakeNavigationArea`; `CollectNavigationGeometry`
  reads the chunks' meshes. Script digs send debris through `Scene::SpawnVoxelDebris`: a generated child emitter per
  material, its particles placed with `ParticleSystem::SpawnAt`.
* Effects (`.beffect`, `Scene/Effect.h`): an entity tree saved like a prefab's, and a length. An Effect
  component (`Scene/EffectSystem.h`) makes the tree under its entity as generated entities (`GeneratedComponent`,
  so saving, duplicating and the Hierarchy pass over them), made again when the effect's version changes, and
  `EffectSystem::Update` (before the particles) turns each layer (a root's child with an `EffectLayerComponent`)
  on and off at its times. Scripts hear `effect finished` after every effect has stepped.
* Custom shaders (`.bshader`, `Renderer/CustomShader.h`, `docs/Shaders.md`): Godot-style GLSL whose
  settings and `vertex()`/`surface()` code go into the engine's own mesh shaders. Seven of them (`Mesh.vert`,
  `MeshSkinned.vert`, `DepthNormal.frag`, `PBR.frag`, `Shadow.vert`, `ShadowSkinned.vert`, `Shadow.frag`) have
  `#ifdef BELLOWS_CUSTOM` paths that include `BellowsCustom.glsl`, which `CustomShaders::MakeInclude` writes per
  shader; the build's own SPIR-V never defines it, so built-in output doesn't change. They're compiled while the
  editor runs by `BellowsShaderCompiler` (`Bellows/ShaderCompiler/`, glslang), a library only the editor and the
  tests link, which registers itself with `CustomShaders::SetCompiler`; games load the results from the import
  cache or their pack (`.bshaderc`, named with a hash of the seven shaders and `Include/`, so a change to them
  compiles every custom shader again). A material's custom settings are set 1's bindings 9 (a std140 block) and
  10 to 13 (textures); `FrameData::CustomShaderParams` and `ShadowData::CustomShaderParams` carry the render
  origin and `TIME`. `SceneRenderer` makes each of a shader's pipelines when a draw first needs it, with the same
  states as the built-in passes. A draw whose shader has `vertex()` is culled by its bounds grown by the
  material's `CullMargin` and stays out of occlusion culling (`DrawCommand::MovedByShader`), and with TAA its
  `vertex()` runs again with last frame's TIME (`FrameData::CustomShaderPrevious`) for its motion vectors. A change to one of the seven keeps both paths compiling (the custom-shader
  tests compile every starter). A `.bshader` names its kind (`CustomShaderKind`: surface, sprite, particles,
  particle_draw, screen), and each kind has its functions and built-in names (`CustomShader.cpp`'s kind table)
  and its own engine shaders (`GetCustomShaderStageKind`); a kind no engine shader takes yet is refused when
  it's read. Whatever holds a shader keeps it in a `ShaderParameters` of its kind (`Renderer/ShaderParameters.h`:
  the shader, values and textures, with versions that move on each change, and `ShaderSettingsBuffer` for the
  GPU), saved and loaded with `Asset/ShaderParameterFiles.h`, shown by the Inspector's `DrawShaderParameters`,
  and reached from scripts through `ScriptApiDefinition.h`'s shader helpers; a shader of another kind isn't used. Screen shaders run in `ScreenEffect.frag` (the build compiles it plain only to check it; it's drawn only with a custom shader) as a camera's `ScreenEffectsComponent`: `Scene::OnRender` hands the primary camera's (or, drawing into a texture, that camera's) switched-on effects to `SceneRenderer::SetScreenEffects`, and its "Screen Effects" pass, after sprites and text and before the overlays and the game's UI, draws each over a copy of the picture so far, into the final image and the SDR copy alike. The editor's scene view runs the primary camera's effects too, unless the viewport's **Screen Effects** toggle (`SceneRendererSettings::ShowScreenEffects`) hides them; capture mode (GI bakes) and asset thumbnails run none. Sprite shaders run in `Sprite.vert`, `Sprite.frag` and `SpriteID.frag` (whose custom paths read
  `SpriteVertex::Local`, the corner before its matrix): a Sprite Renderer's `Shader` reaches `SceneRenderer::SubmitSprites`,
  and `RenderSprites` draws those sprites with the shader's own pipelines (the built-in sprite states) and a set 1 of
  their settings and textures shared by sprites with the same ones; a sprite whose shader has `vertex()` gets its matrix
  in the push constants and is a draw of its own. particle_draw shaders draw a Particle Emitter's (`DrawShader`), Trail's and Beam's (`Shader`) particles through `Particle.vert` (CPU billboards and ribbons, from `SceneRenderer::CustomParticleVertex`: each corner unplaced, its center and the quad's two directions, placed after `vertex()` by `PlaceParticleCorner` in `Include/ParticleCustom.glsl`), `GpuParticle.vert` (GPU billboards) and `Particle.frag`, with pipelines by shader ID and set 1 per emitter (`SceneRenderer::m_ParticleShaderSets`); an empty shader draws as the built-in does, which `ParticleShaderTests.cpp` checks. particles shaders run in `GpuParticleEmit.comp` (`start()`) and `GpuParticleUpdate.comp` (`process()`, after the emitter's own motion) through `Include/ParticleMotion.glsl`, with their settings as the compute passes' set 1 (`Renderer::GetParticleShaderComputeLayout`); a GPU particle keeps the shader's COLOR, SIZE and CUSTOM (`GpuParticle::Tint`, `Turning.w`, `Custom`), and COLOR and SIZE multiply the emitter's curves when drawn.
* The CPU profiler (`Core/Profiler.h`, shown in **View → Profiler**) times the main thread's frame.
  A new part of the frame gets a `BW_PROFILE_SCOPE("Name")`; a name built at run time (a script's
  file) goes through `Profiler::Intern` once and is kept. Scopes on other threads are ignored.
  GPU time comes from `Renderer/GpuTimer` (NVRHI timer queries): a renderer given a name
  (`SceneRenderer::SetGpuTimingName`) times its passes, and each recording's times are read when
  its slot comes round again and go to the frame that recorded it. A new render pass in
  `SceneRenderer::EndScene` goes inside a `timed("Name", ...)` call.
* Editor automation runs at a *frame boundary* (`EditorLayer::RunAtFrameBoundary`), which is the
  only place `RunFrames` may be called.
* Adding a component touches: `Scene/Components.h` (+ `AllComponents`), `SceneSerializer`,
  `Scene::Copy` (via `AllComponents`), the inspector, the hierarchy icon, the script API
  (`Scripting/ScriptApi.h`/`.cpp` component table and `ScriptApiDefinition.h`), `docs/ScriptingAPI.md`,
  `FeatureTest.py` and tests. See `.claude/skills/bellows-add-component`.
* The script API is described **once**, in `Scripting/ScriptApiDefinition.h`, using the neutral
  types of `Scripting/ScriptApi.h`. Two binders turn it into a language: `ScriptBindings.cpp`
  (Python module `_bellows`) and `ForgeScriptBindings.cpp` (ForgeScript). Never add an engine
  function to only one binder; only language-specific extras (Python operators, `__repr__`, script
  objects) belong in a binder. After any change to the Python API, regenerate `Python/_bellows.pyi`
  with `BellowsEditor --headless --no-agent-server --run-script Tools/GeneratePythonStubs.py --exit`;
  `BellowsEditorAutomationTests` fails while it is out of date. Likewise regenerate
  `Resources/forgescript-api.json` (a third binder, `ScriptApiDescription.cpp`) with
  `BellowsEditor --write-forgescript-api Resources/forgescript-api.json`; a unit test fails while it
  is out of date. Then run `python Tools/MakeForgeScriptApiDoc.py`, which makes
  `docs/ForgeScript/EngineAPI.md` from it and `docs/ScriptingAPI.md`; `ForgeScriptEngineApiDoc` fails
  while that page is out of date (after any change to `docs/ScriptingAPI.md` too).

## Building games as an agent

Use the running editor through `Tools/bellows_cli.py` (or `BellowsEditor --run-script`). The
procedure is in `.claude/skills/bellows-make-game`; the API is in `docs/EditorAutomation.md` and
`docs/ScriptingAPI.md`. Always verify with screenshots and a play-test before reporting success.
