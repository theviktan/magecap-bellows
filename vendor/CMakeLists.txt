# Third-party dependencies for MageCap Bellows.
#
# Every dependency is a pinned git submodule inside this folder, so a fresh
# clone builds offline after `git submodule update --init --recursive`.
# Third-party code is compiled with its own warning settings and never with
# our warnings-as-errors flags.

set(CMAKE_FOLDER "Vendor")

# --- Vulkan -------------------------------------------------------------------
# Headers come from the pinned submodule; the loader library (vulkan-1.dll, libvulkan.so.1)
# comes with the graphics driver and is opened at run time.
add_subdirectory(Vulkan-Headers EXCLUDE_FROM_ALL)
# Nothing links against the loader: see NvrhiVulkanDispatch.cpp.
add_library(BellowsVulkan INTERFACE)
target_link_libraries(BellowsVulkan INTERFACE Vulkan::Headers)
target_compile_definitions(BellowsVulkan INTERFACE VULKAN_HPP_DISPATCH_LOADER_DYNAMIC=1)
if(WIN32)
	target_compile_definitions(BellowsVulkan INTERFACE VK_USE_PLATFORM_WIN32_KHR)
endif()

# --- GLFW ---------------------------------------------------------------------
set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
set(GLFW_INSTALL OFF CACHE BOOL "" FORCE)
add_subdirectory(glfw EXCLUDE_FROM_ALL)

# GLFW 3.4 (and its master as of Aug 2026), after each frame's messages, reads the active window's
# "GLFW" property as a pointer to its own window data, to let go of Shift and Windows keys Windows
# didn't report released. When two programs' input is linked, the active window can be the other
# program's, whose pointer means nothing here: two copies of an exported game crashed that way
# (Bellows 0.10.0). The submodule stays as it is; the build compiles a copy of win32_window.c that
# skips a window another program owns. BellowsWin32WindowTests checks it.
if(WIN32)
	set(_glfwWindowSource "${CMAKE_CURRENT_SOURCE_DIR}/glfw/src/win32_window.c")
	file(READ "${_glfwWindowSource}" _glfwWindowCode)
	string(REPLACE "\r\n" "\n" _glfwWindowCode "${_glfwWindowCode}")
	set(_glfwActiveWindowCode "    handle = GetActiveWindow();\n    if (handle)\n    {\n        window = GetPropW(handle, L\"GLFW\");\n")
	set(_glfwOwnWindowCode "    handle = GetActiveWindow();\n    if (handle)\n    {\n        // Changed by MageCap Bellows (vendor/CMakeLists.txt): skip another program's window.\n        DWORD owner = 0;\n        GetWindowThreadProcessId(handle, &owner);\n        window = owner == GetCurrentProcessId() ? GetPropW(handle, L\"GLFW\") : NULL;\n")
	string(FIND "${_glfwWindowCode}" "${_glfwActiveWindowCode}" _glfwActiveWindowAt)
	if(_glfwActiveWindowAt EQUAL -1)
		message(FATAL_ERROR "vendor/glfw/src/win32_window.c changed: its active-window code isn't where "
			"vendor/CMakeLists.txt expects it. Check whether GLFW now skips other programs' windows itself, "
			"and update or remove the copy made here.")
	endif()
	string(REPLACE "${_glfwActiveWindowCode}" "${_glfwOwnWindowCode}" _glfwWindowCode "${_glfwWindowCode}")
	# Written to a scratch file and copied only when it differs, so configuring again rebuilds nothing.
	set(_glfwPatchedFolder "${CMAKE_CURRENT_BINARY_DIR}/glfw-patched")
	file(WRITE "${_glfwPatchedFolder}/win32_window.c.new" "${_glfwWindowCode}")
	configure_file("${_glfwPatchedFolder}/win32_window.c.new" "${_glfwPatchedFolder}/win32_window.c" COPYONLY)
	set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_glfwWindowSource}")
	get_target_property(_glfwSources glfw SOURCES)
	list(TRANSFORM _glfwSources REPLACE "^win32_window\\.c$" "${_glfwPatchedFolder}/win32_window.c")
	set_property(TARGET glfw PROPERTY SOURCES ${_glfwSources})
	if(NOT "${_glfwPatchedFolder}/win32_window.c" IN_LIST _glfwSources)
		message(FATAL_ERROR "GLFW's target no longer lists win32_window.c; update vendor/CMakeLists.txt")
	endif()
endif()

# --- NVRHI --------------------------------------------------------------------
set(NVRHI_WITH_VULKAN ON CACHE BOOL "" FORCE)
set(NVRHI_WITH_DX11 OFF CACHE BOOL "" FORCE)
set(NVRHI_WITH_DX12 OFF CACHE BOOL "" FORCE)
set(NVRHI_WITH_VALIDATION ON CACHE BOOL "" FORCE)
set(NVRHI_WITH_RTXMU OFF CACHE BOOL "" FORCE)
set(NVRHI_INSTALL OFF CACHE BOOL "" FORCE)
set(NVRHI_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(NVRHI_FETCH_VULKAN_HEADERS OFF CACHE BOOL "" FORCE)
add_subdirectory(nvrhi EXCLUDE_FROM_ALL)
target_sources(nvrhi_vk PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/NvrhiVulkanDispatch.cpp")

# --- GLM ----------------------------------------------------------------------
add_library(BellowsGLM INTERFACE)
target_include_directories(BellowsGLM SYSTEM INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/glm")
target_compile_definitions(BellowsGLM INTERFACE
	GLM_FORCE_DEPTH_ZERO_TO_ONE
	GLM_FORCE_RADIANS
	GLM_ENABLE_EXPERIMENTAL
	GLM_FORCE_SILENT_WARNINGS)

# --- EnTT ---------------------------------------------------------------------
add_library(BellowsEnTT INTERFACE)
target_include_directories(BellowsEnTT SYSTEM INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/entt/src")

# --- spdlog -------------------------------------------------------------------
set(SPDLOG_BUILD_PIC ON CACHE BOOL "" FORCE)
set(SPDLOG_INSTALL OFF CACHE BOOL "" FORCE)
set(SPDLOG_BUILD_EXAMPLE OFF CACHE BOOL "" FORCE)
add_subdirectory(spdlog EXCLUDE_FROM_ALL)

# --- Jolt Physics -------------------------------------------------------------
set(TARGET_UNIT_TESTS OFF CACHE BOOL "" FORCE)
set(TARGET_HELLO_WORLD OFF CACHE BOOL "" FORCE)
set(TARGET_PERFORMANCE_TEST OFF CACHE BOOL "" FORCE)
set(TARGET_SAMPLES OFF CACHE BOOL "" FORCE)
set(TARGET_VIEWER OFF CACHE BOOL "" FORCE)
set(ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
set(ENABLE_ALL_WARNINGS OFF CACHE BOOL "" FORCE)
set(OVERRIDE_CXX_FLAGS OFF CACHE BOOL "" FORCE)
set(INTERPROCEDURAL_OPTIMIZATION OFF CACHE BOOL "" FORCE)
set(FLOATING_POINT_EXCEPTIONS_ENABLED OFF CACHE BOOL "" FORCE)
set(USE_STATIC_MSVC_RUNTIME_LIBRARY OFF CACHE BOOL "" FORCE)
set(ENABLE_OBJECT_STREAM OFF CACHE BOOL "" FORCE)
set(CPP_RTTI_ENABLED ON CACHE BOOL "" FORCE)
set(CPP_EXCEPTIONS_ENABLED ON CACHE BOOL "" FORCE)
set(JPH_USE_DX12 OFF CACHE BOOL "" FORCE)
set(JPH_USE_VK OFF CACHE BOOL "" FORCE)
set(JPH_USE_MTL OFF CACHE BOOL "" FORCE)
set(JPH_USE_CPU_COMPUTE OFF CACHE BOOL "" FORCE)
set(DEBUG_RENDERER_IN_DEBUG_AND_RELEASE OFF CACHE BOOL "" FORCE)
set(PROFILER_IN_DEBUG_AND_RELEASE OFF CACHE BOOL "" FORCE)
add_subdirectory(JoltPhysics/Build EXCLUDE_FROM_ALL)

# --- Box2D (2D physics) ------------------------------------------------------------
# Added below the top level, Box2D leaves out its samples, tests and heavy validation.
add_subdirectory(box2d EXCLUDE_FROM_ALL)

# --- pybind11 (embedded CPython) ------------------------------------------------
set(PYBIND11_FINDPYTHON ON CACHE BOOL "" FORCE)
add_subdirectory(pybind11 EXCLUDE_FROM_ALL)

# --- Dear ImGui (docking) + ImGuizmo -----------------------------------------
add_library(BellowsImGui STATIC
	imgui/imgui.cpp
	imgui/imgui_draw.cpp
	imgui/imgui_tables.cpp
	imgui/imgui_widgets.cpp
	imgui/imgui_demo.cpp
	imgui/backends/imgui_impl_glfw.cpp
	imgui/misc/cpp/imgui_stdlib.cpp
	ImGuizmo/src/ImGuizmo.cpp)
target_include_directories(BellowsImGui SYSTEM PUBLIC
	"${CMAKE_CURRENT_SOURCE_DIR}/imgui"
	"${CMAKE_CURRENT_SOURCE_DIR}/imgui/backends"
	"${CMAKE_CURRENT_SOURCE_DIR}/imgui/misc/cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/ImGuizmo/src")
# IMGUI_USE_WCHAR32: characters past U+FFFF (emoji) typed into text fields are kept as they are,
# instead of being replaced with U+FFFD before the editor sees them.
target_compile_definitions(BellowsImGui PUBLIC IMGUI_DEFINE_MATH_OPERATORS IMGUI_DISABLE_OBSOLETE_FUNCTIONS IMGUI_USE_WCHAR32)
target_link_libraries(BellowsImGui PUBLIC glfw)
target_compile_definitions(BellowsImGui PRIVATE GLFW_INCLUDE_NONE)

# --- Code editor widget (ImGuiColorTextEdit, MIT) ------------------------------
add_library(BellowsTextEditor STATIC ImGuiColorTextEdit/TextEditor.cpp)
target_include_directories(BellowsTextEditor SYSTEM PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/ImGuiColorTextEdit")
target_link_libraries(BellowsTextEditor PUBLIC BellowsImGui)
target_compile_features(BellowsTextEditor PUBLIC cxx_std_17)

# --- Multi-channel signed distance fields for text (msdfgen core, MIT) ---------
# Only the core: glyph outlines come from stb_truetype, so FreeType, Skia and PNG support stay out.
file(GLOB BELLOWS_MSDFGEN_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/msdfgen/core/*.cpp")
add_library(BellowsMsdfgen STATIC ${BELLOWS_MSDFGEN_SOURCES})
target_include_directories(BellowsMsdfgen SYSTEM PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/msdfgen")
target_compile_features(BellowsMsdfgen PUBLIC cxx_std_11)

# --- Navigation meshes and pathfinding (Recast & Detour, zlib) ----------------
# Recast builds navmeshes, Detour finds paths on them, DetourCrowd moves agents along them.
file(GLOB BELLOWS_RECAST_SOURCES CONFIGURE_DEPENDS
	"${CMAKE_CURRENT_SOURCE_DIR}/recastnavigation/Recast/Source/*.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/recastnavigation/Detour/Source/*.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/recastnavigation/DetourCrowd/Source/*.cpp")
add_library(BellowsRecast STATIC ${BELLOWS_RECAST_SOURCES})
target_include_directories(BellowsRecast SYSTEM PUBLIC
	"${CMAKE_CURRENT_SOURCE_DIR}/recastnavigation/Recast/Include"
	"${CMAKE_CURRENT_SOURCE_DIR}/recastnavigation/Detour/Include"
	"${CMAKE_CURRENT_SOURCE_DIR}/recastnavigation/DetourCrowd/Include")
target_compile_features(BellowsRecast PUBLIC cxx_std_11)
set_target_properties(BellowsRecast PROPERTIES POSITION_INDEPENDENT_CODE ON)

# --- Mesh simplification for levels of detail (meshoptimizer, MIT) ----------
file(GLOB BELLOWS_MESHOPTIMIZER_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/meshoptimizer/src/*.cpp")
add_library(BellowsMeshoptimizer STATIC ${BELLOWS_MESHOPTIMIZER_SOURCES})
target_include_directories(BellowsMeshoptimizer SYSTEM PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/meshoptimizer/src")
target_compile_features(BellowsMeshoptimizer PUBLIC cxx_std_11)
set_target_properties(BellowsMeshoptimizer PROPERTIES POSITION_INDEPENDENT_CODE ON)

# --- Texture compression for imported textures (bc7enc_rdo, MIT) -------------
# Only the BC7 encoder, rgbcx (BC1 to BC5) and the BC7 decoder (for tests, which check how close
# compressed textures stay to their pictures); the rest of the repository (its tools, the ISPC encoder
# and its compiler) isn't built.
add_library(BellowsBC7Enc STATIC "${CMAKE_CURRENT_SOURCE_DIR}/bc7enc_rdo/bc7enc.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/bc7enc_rdo/rgbcx.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/bc7enc_rdo/bc7decomp.cpp")
target_include_directories(BellowsBC7Enc SYSTEM PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/bc7enc_rdo")
target_compile_features(BellowsBC7Enc PUBLIC cxx_std_11)
set_target_properties(BellowsBC7Enc PROPERTIES POSITION_INDEPENDENT_CODE ON)

# --- Screen readers (AccessKit's C bindings, MIT OR Apache-2.0) ----------------
# AccessKit is written in Rust: cargo builds its static library from the submodule, so a build needs
# Rust (rustup.rs). Its crates are downloaded once from crates.io, at the versions in its Cargo.lock.
# The release profile is the submodule's except that it leaves out debug information (the library
# shrinks from about 45 MB to about 14 MB) and unwinds on a panic instead of aborting at once, so a
# panic on AccessKit's own thread (the one that talks to Linux's accessibility bus) doesn't end the game
# by itself. Only the static library is built, always in release.
find_program(BELLOWS_CARGO cargo HINTS "$ENV{CARGO_HOME}/bin" "$ENV{USERPROFILE}/.cargo/bin" "$ENV{HOME}/.cargo/bin")
if(NOT BELLOWS_CARGO)
	message(FATAL_ERROR "MageCap Bellows needs Rust to build its screen reader support (AccessKit). Install it from https://rustup.rs, then configure again.")
endif()
set(BELLOWS_ACCESSKIT_DIR "${CMAKE_BINARY_DIR}/accesskit")
if(MSVC)
	set(BELLOWS_ACCESSKIT_LIBRARY "${BELLOWS_ACCESSKIT_DIR}/release/accesskit.lib")
else()
	set(BELLOWS_ACCESSKIT_LIBRARY "${BELLOWS_ACCESSKIT_DIR}/release/libaccesskit.a")
endif()
file(GLOB_RECURSE BELLOWS_ACCESSKIT_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/accesskit-c/src/*.rs")
add_custom_command(
	OUTPUT "${BELLOWS_ACCESSKIT_LIBRARY}"
	COMMAND "${CMAKE_COMMAND}" -E env CARGO_PROFILE_RELEASE_DEBUG=false CARGO_PROFILE_RELEASE_PANIC=unwind
		"${BELLOWS_CARGO}" rustc --release --locked --lib --crate-type staticlib
		--manifest-path "${CMAKE_CURRENT_SOURCE_DIR}/accesskit-c/Cargo.toml" --target-dir "${BELLOWS_ACCESSKIT_DIR}"
	DEPENDS ${BELLOWS_ACCESSKIT_SOURCES} "${CMAKE_CURRENT_SOURCE_DIR}/accesskit-c/Cargo.toml" "${CMAKE_CURRENT_SOURCE_DIR}/accesskit-c/Cargo.lock"
	COMMENT "Building AccessKit (screen readers) with cargo"
	USES_TERMINAL
	VERBATIM)
add_custom_target(BellowsAccessKitBuild DEPENDS "${BELLOWS_ACCESSKIT_LIBRARY}")
add_library(BellowsAccessKit INTERFACE)
add_dependencies(BellowsAccessKit BellowsAccessKitBuild)
target_include_directories(BellowsAccessKit SYSTEM INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/accesskit-c/include")
target_link_libraries(BellowsAccessKit INTERFACE "${BELLOWS_ACCESSKIT_LIBRARY}")
# The system libraries Rust's standard library and AccessKit call (cargo's --print native-static-libs).
if(WIN32)
	target_link_libraries(BellowsAccessKit INTERFACE kernel32 advapi32 ntdll userenv ws2_32 dbghelp bcrypt synchronization
		user32 ole32 oleaut32 uiautomationcore)
	# The library is built against the release C runtime; a Debug build links the debug one in its place,
	# instead of loading both. Nothing allocated on one side is freed on the other (AccessKit frees its own).
	if(MSVC)
		target_link_options(BellowsAccessKit INTERFACE "$<$<CONFIG:Debug>:/NODEFAULTLIB:msvcrt.lib>")
	endif()
else()
	find_package(Threads REQUIRED)
	target_link_libraries(BellowsAccessKit INTERFACE Threads::Threads ${CMAKE_DL_LIBS} m rt util)
endif()

# --- Shader compiler for custom shaders (glslang, BSD-3-Clause and others) -----
# The editor compiles a project's .bshader files to SPIR-V with it; exported games load the compiled
# results from their asset pack. Only the GLSL front end and the SPIR-V back end are built: no HLSL,
# no optimizer (it needs SPIRV-Tools), no command-line tools or tests. RTTI stays on, as in the engine,
# so sanitizer builds (UBSan's vptr checks) can see glslang's types.
set(ENABLE_GLSLANG_BINARIES OFF CACHE BOOL "" FORCE)
set(GLSLANG_TESTS OFF CACHE BOOL "" FORCE)
set(GLSLANG_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
set(BUILD_EXTERNAL OFF CACHE BOOL "" FORCE)
set(ENABLE_HLSL OFF CACHE BOOL "" FORCE)
set(ENABLE_OPT OFF CACHE BOOL "" FORCE)
set(ENABLE_PCH OFF CACHE BOOL "" FORCE)
set(ENABLE_GLSLANG_JS OFF CACHE BOOL "" FORCE)
set(ENABLE_RTTI ON CACHE BOOL "" FORCE)
add_subdirectory(glslang EXCLUDE_FROM_ALL)
foreach(glslangTarget glslang glslang-default-resource-limits GenericCodeGen MachineIndependent OSDependent SPIRV)
	if(TARGET ${glslangTarget})
		set_target_properties(${glslangTarget} PROPERTIES POSITION_INDEPENDENT_CODE ON)
	endif()
endforeach()

# --- Single-header libraries --------------------------------------------------
add_library(BellowsHeaderLibs INTERFACE)
target_include_directories(BellowsHeaderLibs SYSTEM INTERFACE
	"${CMAKE_CURRENT_SOURCE_DIR}/stb"
	"${CMAKE_CURRENT_SOURCE_DIR}/cgltf"
	"${CMAKE_CURRENT_SOURCE_DIR}/json/single_include"
	"${CMAKE_CURRENT_SOURCE_DIR}/miniaudio"
	"${CMAKE_CURRENT_SOURCE_DIR}/tinyexr")

add_library(BellowsFileDialogs INTERFACE)
target_include_directories(BellowsFileDialogs SYSTEM INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/portable-file-dialogs")

add_library(BellowsDoctest INTERFACE)
target_include_directories(BellowsDoctest SYSTEM INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/doctest")

unset(CMAKE_FOLDER)
