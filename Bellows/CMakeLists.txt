# MageCap Bellows core engine (static library).

file(GLOB_RECURSE BELLOWS_SOURCES CONFIGURE_DEPENDS
	"${CMAKE_CURRENT_SOURCE_DIR}/Source/*.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/Source/*.h")

add_library(Bellows STATIC ${BELLOWS_SOURCES})
source_group(TREE "${CMAKE_CURRENT_SOURCE_DIR}/Source" FILES ${BELLOWS_SOURCES})
# The build's commit (cmake/BellowsBuildInfo.cmake).
target_sources(Bellows PRIVATE "${PROJECT_BINARY_DIR}/Generated/BuildInfo.cpp")

target_include_directories(Bellows PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/Source")
target_precompile_headers(Bellows PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/Source/bwpch.h")

find_package(Threads REQUIRED)

target_link_libraries(Bellows
	PUBLIC
		BellowsGLM
		BellowsEnTT
		BellowsImGui
		BellowsHeaderLibs
		BellowsVulkan
		nvrhi_vk
		nvrhi
		glfw
		spdlog::spdlog
		Jolt
		box2d
		pybind11::embed
		ForgeScript
		BellowsMsdfgen
		BellowsRecast
		BellowsMeshoptimizer
		BellowsBC7Enc
		Threads::Threads
		${CMAKE_DL_LIBS}
	PRIVATE
		BellowsAccessKit)

if(WIN32)
	target_link_libraries(Bellows PUBLIC ws2_32 bcrypt winhttp)
endif()

target_compile_definitions(Bellows PUBLIC
	BW_VERSION="${BELLOWS_VERSION_TEXT}"
	$<$<NOT:$<CONFIG:Dist>>:BW_ENABLE_ASSERTS>
	$<$<CONFIG:Dist>:BW_DIST>)

bellows_set_compile_options(Bellows)

# The Python runtime the engine was built against; used when no bundled runtime ships with the game.
execute_process(
	COMMAND "${Python_EXECUTABLE}" -c "import sys; print(sys.base_prefix)"
	OUTPUT_VARIABLE BELLOWS_PYTHON_HOME
	OUTPUT_STRIP_TRAILING_WHITESPACE)
file(TO_CMAKE_PATH "${BELLOWS_PYTHON_HOME}" BELLOWS_PYTHON_HOME)
target_compile_definitions(Bellows PRIVATE BELLOWS_PYTHON_HOME="${BELLOWS_PYTHON_HOME}")
set(BELLOWS_PYTHON_HOME "${BELLOWS_PYTHON_HOME}" CACHE INTERNAL "")

# Third-party implementation units are compiled without our strict warnings.
set_source_files_properties(
	"${CMAKE_CURRENT_SOURCE_DIR}/Source/Bellows/Vendor/VendorImplementations.cpp"
	PROPERTIES COMPILE_OPTIONS "$<IF:$<CXX_COMPILER_ID:MSVC>,/W0,-w>"
	SKIP_PRECOMPILE_HEADERS ON)

# --- Shaders ------------------------------------------------------------------
file(GLOB BELLOWS_SHADER_SOURCES CONFIGURE_DEPENDS
	"${CMAKE_CURRENT_SOURCE_DIR}/Shaders/*.vert"
	"${CMAKE_CURRENT_SOURCE_DIR}/Shaders/*.frag"
	"${CMAKE_CURRENT_SOURCE_DIR}/Shaders/*.comp")

bellows_compile_shaders(BellowsShaders
	OUTPUT_DIR "${BELLOWS_OUTPUT_DIR}/Shaders"
	INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/Shaders/Include"
	SOURCES ${BELLOWS_SHADER_SOURCES})
add_dependencies(Bellows BellowsShaders)

# --- Custom shaders -----------------------------------------------------------
# A .bshader is compiled into these shaders' custom paths (#ifdef BELLOWS_CUSTOM), so their sources and
# includes go into the shader compiler, and the engine keeps a hash of them: compiled custom shaders in
# the import cache and in exported packs are named by it, and a changed engine shader names new ones.
set(BELLOWS_CUSTOM_SHADER_FILES
	"${CMAKE_CURRENT_SOURCE_DIR}/Shaders/Mesh.vert"
	"${CMAKE_CURRENT_SOURCE_DIR}/Shaders/MeshSkinned.vert"
	"${CMAKE_CURRENT_SOURCE_DIR}/Shaders/DepthNormal.frag"
	"${CMAKE_CURRENT_SOURCE_DIR}/Shaders/PBR.frag"
	"${CMAKE_CURRENT_SOURCE_DIR}/Shaders/Shadow.vert"
	"${CMAKE_CURRENT_SOURCE_DIR}/Shaders/ShadowSkinned.vert"
	"${CMAKE_CURRENT_SOURCE_DIR}/Shaders/Shadow.frag"
	"${CMAKE_CURRENT_SOURCE_DIR}/Shaders/ScreenEffect.frag"
	"${CMAKE_CURRENT_SOURCE_DIR}/Shaders/Sprite.vert"
	"${CMAKE_CURRENT_SOURCE_DIR}/Shaders/Sprite.frag"
	"${CMAKE_CURRENT_SOURCE_DIR}/Shaders/SpriteID.frag"

	"${CMAKE_CURRENT_SOURCE_DIR}/Shaders/Particle.vert"
	"${CMAKE_CURRENT_SOURCE_DIR}/Shaders/GpuParticle.vert"
	"${CMAKE_CURRENT_SOURCE_DIR}/Shaders/Particle.frag"
	"${CMAKE_CURRENT_SOURCE_DIR}/Shaders/GpuParticleEmit.comp"
	"${CMAKE_CURRENT_SOURCE_DIR}/Shaders/GpuParticleUpdate.comp")
file(GLOB BELLOWS_SHADER_INCLUDES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/Shaders/Include/*.glsl")
list(APPEND BELLOWS_CUSTOM_SHADER_FILES ${BELLOWS_SHADER_INCLUDES})
list(JOIN BELLOWS_CUSTOM_SHADER_FILES "\n" BELLOWS_CUSTOM_SHADER_LINES)
file(WRITE "${PROJECT_BINARY_DIR}/Generated/CustomShaderFiles.txt" "${BELLOWS_CUSTOM_SHADER_LINES}\n")

set(BELLOWS_SHADER_HASH_SOURCE "${PROJECT_BINARY_DIR}/Generated/EngineShaderHash.cpp")
add_custom_command(
	OUTPUT "${BELLOWS_SHADER_HASH_SOURCE}"
	COMMAND "${CMAKE_COMMAND}" "-DOUTPUT=${BELLOWS_SHADER_HASH_SOURCE}" "-DBASE_DIR=${CMAKE_CURRENT_SOURCE_DIR}/Shaders"
		-DFUNCTION=GetEngineShaderHash -DHASH_ONLY=ON "-DFILES_LIST=${PROJECT_BINARY_DIR}/Generated/CustomShaderFiles.txt"
		-P "${PROJECT_SOURCE_DIR}/cmake/BellowsEmbedFiles.cmake"
	DEPENDS ${BELLOWS_CUSTOM_SHADER_FILES} "${PROJECT_SOURCE_DIR}/cmake/BellowsEmbedFiles.cmake"
	COMMENT "Hashing the engine's mesh shaders"
	VERBATIM)
target_sources(Bellows PRIVATE "${BELLOWS_SHADER_HASH_SOURCE}")

# The shader compiler (glslang): only the editor and the tests link it, so exported games carry
# compiled custom shaders, not the compiler.
set(BELLOWS_SHADER_SOURCES_EMBEDDED "${PROJECT_BINARY_DIR}/Generated/EngineShaderSources.cpp")
add_custom_command(
	OUTPUT "${BELLOWS_SHADER_SOURCES_EMBEDDED}"
	COMMAND "${CMAKE_COMMAND}" "-DOUTPUT=${BELLOWS_SHADER_SOURCES_EMBEDDED}" "-DBASE_DIR=${CMAKE_CURRENT_SOURCE_DIR}/Shaders"
		-DFUNCTION=GetEngineShaderSource "-DFILES_LIST=${PROJECT_BINARY_DIR}/Generated/CustomShaderFiles.txt"
		-P "${PROJECT_SOURCE_DIR}/cmake/BellowsEmbedFiles.cmake"
	DEPENDS ${BELLOWS_CUSTOM_SHADER_FILES} "${PROJECT_SOURCE_DIR}/cmake/BellowsEmbedFiles.cmake"
	COMMENT "Embedding the engine's shaders with custom paths in the shader compiler"
	VERBATIM)
add_library(BellowsShaderCompiler STATIC
	"${CMAKE_CURRENT_SOURCE_DIR}/ShaderCompiler/ShaderCompiler.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/ShaderCompiler/ShaderCompiler.h"
	"${BELLOWS_SHADER_SOURCES_EMBEDDED}")
target_include_directories(BellowsShaderCompiler PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/ShaderCompiler")
target_link_libraries(BellowsShaderCompiler PUBLIC Bellows PRIVATE glslang::glslang glslang::glslang-default-resource-limits)
bellows_set_compile_options(BellowsShaderCompiler)

# --- Resources ----------------------------------------------------------------
# Engine resources (fonts, icons, the Python package) are mirrored next to the executables.
add_custom_target(BellowsResources ALL
	COMMAND "${CMAKE_COMMAND}" -E copy_directory "${PROJECT_SOURCE_DIR}/Resources" "${BELLOWS_OUTPUT_DIR}/Resources"
	COMMAND "${CMAKE_COMMAND}" -E copy_directory "${PROJECT_SOURCE_DIR}/Python" "${BELLOWS_OUTPUT_DIR}/Python"
	COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${PROJECT_SOURCE_DIR}/ThirdPartyNotices.md" "${BELLOWS_OUTPUT_DIR}/ThirdPartyNotices.md"
	COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${PROJECT_SOURCE_DIR}/LICENSE" "${BELLOWS_OUTPUT_DIR}/LICENSE"
	COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${PROJECT_SOURCE_DIR}/NOTICE" "${BELLOWS_OUTPUT_DIR}/NOTICE"
	# forgescript --lsp looks for the engine API description next to the program.
	COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${PROJECT_SOURCE_DIR}/Resources/forgescript-api.json" "${BELLOWS_OUTPUT_DIR}/forgescript-api.json"
	# ForgeScript's icon lives with the language; the editor shows it on .forge files.
	COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${PROJECT_SOURCE_DIR}/ForgeScript/Icons/ForgeScript.png" "${BELLOWS_OUTPUT_DIR}/Resources/Icons/ForgeScript.png"
	COMMENT "Copying engine resources")
set_target_properties(BellowsResources PROPERTIES FOLDER "Shaders")
add_dependencies(Bellows BellowsResources)
