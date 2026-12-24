# Third-party notices

MageCap Bellows is built on the following open-source software and assets. Full license texts
are in each library's folder under `vendor/` (as git submodules) or next to the asset.
Exported games include the runtime libraries marked with *.

## Libraries

| Library | Version | Used for | License |
|---------|---------|----------|---------|
| [GLFW](https://www.glfw.org) * | 3.4, changed on Windows (below) | Windows and input | zlib/libpng |
| [NVRHI](https://github.com/NVIDIA-RTX/NVRHI) * | main | Rendering abstraction over Vulkan | MIT |
| [Vulkan-Headers](https://github.com/KhronosGroup/Vulkan-Headers) | 1.4.352 | Vulkan API headers | Apache-2.0 / MIT |
| [GLM](https://github.com/g-truc/glm) * | 1.0.3 | Math | MIT (Happy Bunny or MIT) |
| [EnTT](https://github.com/skypjack/entt) * | 3.16.0 | Entity-component system | MIT |
| [Jolt Physics](https://github.com/jrouwe/JoltPhysics) * | 5.7.0 | Physics | MIT |
| [Box2D](https://github.com/erincatto/box2d) * | 3.2.0 | 2D physics | MIT |
| [miniaudio](https://miniaud.io) * | 0.11.26 | Audio | Public domain (Unlicense) or MIT-0 |
| [pybind11](https://github.com/pybind/pybind11) * | 3.0.4 | Python bindings | BSD-3-Clause |
| [CPython](https://www.python.org) * | 3.13 | Embedded scripting runtime (bundled with exported games) | PSF License |
| [Dear ImGui](https://github.com/ocornut/imgui) | 1.93 (docking) | Editor UI | MIT |
| [ImGuizmo](https://github.com/CedricGuillemet/ImGuizmo) | master | Editor transform gizmo | MIT |
| [ImGuiColorTextEdit](https://github.com/goossens/ImGuiColorTextEdit) | master | Script Editor code editing widget | MIT |
| [spdlog](https://github.com/gabime/spdlog) * | 1.17.0 | Logging | MIT |
| [cgltf](https://github.com/jkuhlmann/cgltf) * | 1.15 | glTF loading | MIT |
| [stb](https://github.com/nothings/stb) * | master | Image loading and writing; font outlines and kerning (stb_truetype), atlas packing (stb_rect_pack); Ogg Vorbis decoding (stb_vorbis) | MIT / Public domain |
| [msdfgen](https://github.com/Chlumsky/msdfgen) * | 1.9.2 (core only) | Multi-channel signed distance fields for crisp text | MIT |
| [Recast & Detour](https://github.com/recastnavigation/recastnavigation) * | 1.6.0 (Recast, Detour, DetourCrowd) | Navigation meshes, pathfinding and crowds | zlib |
| [AccessKit](https://github.com/AccessKit/accesskit-c) * | 0.24.0 (C bindings), with its Rust crates (below) | Screen readers reading and using game UI (UI Automation on Windows, AT-SPI on Linux) | MIT or Apache-2.0 (parts from Chromium, BSD-3-Clause: `LICENSE.chromium`) |
| [meshoptimizer](https://github.com/zeux/meshoptimizer) * | 1.3 | Simpler meshes for levels of detail | MIT |
| [bc7enc_rdo](https://github.com/richgel999/bc7enc_rdo) | master (bc7enc and rgbcx only) | Compressing imported textures to BC7 and BC5 (the editor; exported games load them already compressed) | MIT (or public domain, Unlicense) |
| [glslang](https://github.com/KhronosGroup/glslang) | 16.7.0 (GLSL front end and SPIR-V back end only) | Compiling custom shaders (`.bshader`) in the editor (exported games load them already compiled) | BSD-3-Clause, with parts under BSD-2-Clause, MIT and Apache-2.0 |
| [tinyexr](https://github.com/syoyo/tinyexr) * | 3.4.0 | OpenEXR image loading | BSD-3-Clause (includes OpenEXR code, BSD-3-Clause) |
| [nlohmann/json](https://github.com/nlohmann/json) * | 3.12.0 | Scene, prefab and project files | MIT |
| [portable-file-dialogs](https://github.com/samhocevar/portable-file-dialogs) | master | Native file dialogs in the editor | WTFPL / public domain |
| [doctest](https://github.com/doctest/doctest) | 2.5.3 | Unit tests (not shipped) | MIT |
| [Inno Setup](https://jrsoftware.org/isinfo.php) | 6 | Builds the Windows setup program (its setup and uninstall code is in the setup program, not in Bellows) | Inno Setup License (zlib-style: use for any purpose, commercial included; since 6.5 its authors ask commercial users to buy a license) |

**AccessKit's Rust crates.** Cargo builds AccessKit's C bindings from the submodule, with the crates
its `Cargo.lock` names, downloaded from crates.io: on Windows `accesskit_windows` and the `windows`
crates, on Linux `accesskit_unix`, `zbus` and their async runtime. Every crate built into a game is
MIT, Apache-2.0, Zlib or Unlicense licensed (most give the choice of MIT or Apache-2.0); each one's
license is in its folder under Cargo's registry, and `cargo metadata` in `vendor/accesskit-c` lists them.

**GLFW is changed on Windows.** The build compiles a copy of `src/win32_window.c` in which the
check for stuck Shift and Windows keys skips a window another program owns, instead of reading that
window's data as its own (which crashed two copies of a game whose input Windows had linked).
`vendor/CMakeLists.txt` makes the copy and marks the changed lines; the submodule is unchanged.

## Fonts and icons (editor)

| Asset | License |
|-------|---------|
| [Inter](https://rsms.me/inter/) | SIL Open Font License 1.1 (`Resources/Fonts/Inter/OFL.txt`) |
| [JetBrains Mono](https://www.jetbrains.com/lp/mono/) | SIL Open Font License 1.1 (`Resources/Fonts/JetBrainsMono/OFL.txt`) |
| [Lucide](https://lucide.dev) icons | ISC (`Resources/Fonts/Lucide/LICENSE.txt`) |

## Sample assets (Projects/FeatureTest)

| Asset | Source | License |
|-------|--------|---------|
| WaterBottle.glb, Lantern.glb | [Khronos glTF Sample Assets](https://github.com/KhronosGroup/glTF-Sample-Assets) | CC0 1.0 |
| quarry_01_1k.hdr | [Poly Haven](https://polyhaven.com/a/quarry_01) | CC0 1.0 |
| Chime.wav, GroundTiles.png | Generated by `Tools/BuildFeatureTest.py` | Part of this project |
