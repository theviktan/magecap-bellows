# MageCap Bellows unit and integration tests (doctest).

file(GLOB_RECURSE TEST_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/Source/*.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/Source/*.h")

# Editor logic without UI (the agent server, asset file operations, UI templates, settings, the project list, script languages, checks, ForgeScript help, the game window session) is compiled in and tested directly.
set(EDITOR_LOGIC_SOURCES
	"${PROJECT_SOURCE_DIR}/BellowsEditor/Source/AgentServer.cpp"
	"${PROJECT_SOURCE_DIR}/BellowsEditor/Source/AgentServer.h"
	"${PROJECT_SOURCE_DIR}/BellowsEditor/Source/AssetFiles.cpp"
	"${PROJECT_SOURCE_DIR}/BellowsEditor/Source/AssetFiles.h"
	"${PROJECT_SOURCE_DIR}/BellowsEditor/Source/AssetThumbnails.cpp"
	"${PROJECT_SOURCE_DIR}/BellowsEditor/Source/AssetThumbnails.h"
	"${PROJECT_SOURCE_DIR}/BellowsEditor/Source/CommandSearch.cpp"
	"${PROJECT_SOURCE_DIR}/BellowsEditor/Source/CommandSearch.h"
	"${PROJECT_SOURCE_DIR}/BellowsEditor/Source/ConsoleSelection.cpp"
	"${PROJECT_SOURCE_DIR}/BellowsEditor/Source/ConsoleSelection.h"
	"${PROJECT_SOURCE_DIR}/BellowsEditor/Source/EditorCamera.cpp"
	"${PROJECT_SOURCE_DIR}/BellowsEditor/Source/EditorCamera.h"
	"${PROJECT_SOURCE_DIR}/BellowsEditor/Source/EditorSettings.cpp"
	"${PROJECT_SOURCE_DIR}/BellowsEditor/Source/EditorSettings.h"
	"${PROJECT_SOURCE_DIR}/BellowsEditor/Source/ForgeScriptAssist.cpp"
	"${PROJECT_SOURCE_DIR}/BellowsEditor/Source/ForgeScriptAssist.h"
	"${PROJECT_SOURCE_DIR}/BellowsEditor/Source/GameWindowSession.cpp"
	"${PROJECT_SOURCE_DIR}/BellowsEditor/Source/GameWindowSession.h"
	"${PROJECT_SOURCE_DIR}/BellowsEditor/Source/EffectLayers.cpp"
	"${PROJECT_SOURCE_DIR}/BellowsEditor/Source/EffectLayers.h"
	"${PROJECT_SOURCE_DIR}/BellowsEditor/Source/HierarchyLogic.cpp"
	"${PROJECT_SOURCE_DIR}/BellowsEditor/Source/HierarchyLogic.h"
	"${PROJECT_SOURCE_DIR}/BellowsEditor/Source/ScriptDebugger.cpp"
	"${PROJECT_SOURCE_DIR}/BellowsEditor/Source/ScriptDebugger.h"
	"${PROJECT_SOURCE_DIR}/BellowsEditor/Source/ProjectList.cpp"
	"${PROJECT_SOURCE_DIR}/BellowsEditor/Source/ProjectList.h"
	"${PROJECT_SOURCE_DIR}/BellowsEditor/Source/ScriptDocument.cpp"
	"${PROJECT_SOURCE_DIR}/BellowsEditor/Source/ScriptDocument.h"
	"${PROJECT_SOURCE_DIR}/BellowsEditor/Source/SpriteFramesEditing.cpp"
	"${PROJECT_SOURCE_DIR}/BellowsEditor/Source/SpriteFramesEditing.h"
	"${PROJECT_SOURCE_DIR}/BellowsEditor/Source/PathEditing.cpp"
	"${PROJECT_SOURCE_DIR}/BellowsEditor/Source/PathEditing.h"
	"${PROJECT_SOURCE_DIR}/BellowsEditor/Source/SpriteSlicing.cpp"
	"${PROJECT_SOURCE_DIR}/BellowsEditor/Source/SpriteSlicing.h"
	"${PROJECT_SOURCE_DIR}/BellowsEditor/Source/TerrainSculpting.cpp"
	"${PROJECT_SOURCE_DIR}/BellowsEditor/Source/TerrainSculpting.h"
	"${PROJECT_SOURCE_DIR}/BellowsEditor/Source/TilePainting.cpp"
	"${PROJECT_SOURCE_DIR}/BellowsEditor/Source/TilePainting.h"
	"${PROJECT_SOURCE_DIR}/BellowsEditor/Source/UITemplates.cpp"
	"${PROJECT_SOURCE_DIR}/BellowsEditor/Source/UITemplates.h"
	"${PROJECT_SOURCE_DIR}/BellowsEditor/Source/UIThemeEditing.cpp"
	"${PROJECT_SOURCE_DIR}/BellowsEditor/Source/UIThemeEditing.h"
	"${PROJECT_SOURCE_DIR}/BellowsEditor/Source/UpdateChecker.cpp"
	"${PROJECT_SOURCE_DIR}/BellowsEditor/Source/UpdateChecker.h"
	"${PROJECT_SOURCE_DIR}/BellowsEditor/Source/View2D.cpp"
	"${PROJECT_SOURCE_DIR}/BellowsEditor/Source/View2D.h"
	"${PROJECT_SOURCE_DIR}/BellowsEditor/Source/VoxelSculpting.cpp"
	"${PROJECT_SOURCE_DIR}/BellowsEditor/Source/VoxelSculpting.h")

add_executable(BellowsTests ${TEST_SOURCES} ${EDITOR_LOGIC_SOURCES})
target_include_directories(BellowsTests PRIVATE "${PROJECT_SOURCE_DIR}/BellowsEditor/Source")
target_link_libraries(BellowsTests PRIVATE Bellows BellowsShaderCompiler BellowsDoctest ForgeScript BellowsBC7Enc)
bellows_set_compile_options(BellowsTests)
bellows_copy_python_runtime(BellowsTests)
target_compile_definitions(BellowsTests PRIVATE BELLOWS_SOURCE_DIR="${PROJECT_SOURCE_DIR}")

add_test(NAME BellowsUnitTests COMMAND BellowsTests --test-case-exclude=*[gpu]* WORKING_DIRECTORY "${BELLOWS_OUTPUT_DIR}")
add_test(NAME BellowsGpuTests COMMAND BellowsTests --test-case=*[gpu]* WORKING_DIRECTORY "${BELLOWS_OUTPUT_DIR}")

# Windows only: GLFW must never read another program's window as its own (Bellows 0.10.1). The
# program runs itself again as the other program, so it is a test of its own, not a unit test.
if(WIN32)
	add_executable(BellowsWin32WindowTests Win32/ForeignActiveWindowTest.cpp)
	target_link_libraries(BellowsWin32WindowTests PRIVATE glfw)
	target_compile_definitions(BellowsWin32WindowTests PRIVATE GLFW_INCLUDE_NONE)
	bellows_set_compile_options(BellowsWin32WindowTests)
	add_test(NAME BellowsWin32WindowTests COMMAND BellowsWin32WindowTests WORKING_DIRECTORY "${BELLOWS_OUTPUT_DIR}")
	set_tests_properties(BellowsWin32WindowTests PROPERTIES PASS_REGULAR_EXPRESSION "WIN32 WINDOW TESTS PASSED" TIMEOUT 60)
endif()

# The editor's automation API, driven end to end by a Python script in a headless editor.
if(TARGET BellowsEditor)
	add_test(NAME BellowsEditorAutomationTests
		COMMAND BellowsEditor --headless --no-agent-server --width 1280 --height 720
			--run-script "${CMAKE_CURRENT_SOURCE_DIR}/Scripts/EditorAutomationTest.py" --exit
		WORKING_DIRECTORY "${BELLOWS_OUTPUT_DIR}")
	set_tests_properties(BellowsEditorAutomationTests PROPERTIES
		ENVIRONMENT "BELLOWS_CONFIG_DIR=${CMAKE_BINARY_DIR}/TestEditorConfig"
		TIMEOUT 600)
endif()

# The complete scripting API, exercised by Projects/FeatureTest in the runtime and in editor play mode.
add_test(NAME BellowsFeatureTest
	COMMAND BellowsRuntime --project "${PROJECT_SOURCE_DIR}/Projects/FeatureTest" --headless --width 640 --height 360 --frames 5000
	WORKING_DIRECTORY "${BELLOWS_OUTPUT_DIR}")
# The pass message is required too: a scene without its test runner would otherwise just run out of frames.
set_tests_properties(BellowsFeatureTest PROPERTIES
	ENVIRONMENT "BELLOWS_FEATURE_TEST=1;BELLOWS_USER_DATA_DIR=${CMAKE_BINARY_DIR}/TestUserData"
	PASS_REGULAR_EXPRESSION "FEATURE TEST PASSED"
	FAIL_REGULAR_EXPRESSION "FEATURE TEST FAILED;Traceback;script error"
	TIMEOUT 900)

# The 2D engine at work in Projects/FeatureTest2D: FeatureTest2D.forge and FeatureTest2D.py.
add_test(NAME BellowsFeatureTest2D
	COMMAND BellowsRuntime --project "${PROJECT_SOURCE_DIR}/Projects/FeatureTest2D" --headless --width 640 --height 360 --frames 5000
	WORKING_DIRECTORY "${BELLOWS_OUTPUT_DIR}")
set_tests_properties(BellowsFeatureTest2D PROPERTIES
	ENVIRONMENT "BELLOWS_FEATURE_TEST=1;BELLOWS_USER_DATA_DIR=${CMAKE_BINARY_DIR}/TestUserData"
	PASS_REGULAR_EXPRESSION "FEATURE TEST 2D PASSED"
	FAIL_REGULAR_EXPRESSION "FEATURE TEST 2D FAILED;Traceback;script error"
	TIMEOUT 900)

# Nothing we push carries an AI label or a content-credentials stamp (AGENTS.md, rule 7).
add_test(NAME RepositoryNoAiStamps
	COMMAND "${Python_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/Tools/CheckNoAiStamps.py"
	WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
set_tests_properties(RepositoryNoAiStamps PROPERTIES PASS_REGULAR_EXPRESSION "NO AI STAMPS FOUND")
add_test(NAME RepositoryNoAiStampsSelfTest
	COMMAND "${Python_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/Tools/CheckNoAiStamps.py" --self-test)
set_tests_properties(RepositoryNoAiStampsSelfTest PROPERTIES PASS_REGULAR_EXPRESSION "SELF-TEST PASSED")

# docs/Roadmap.md's feature checklist: every planned feature has a release and a status.
add_test(NAME RoadmapChecklist
	COMMAND "${Python_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/Tools/CheckRoadmap.py")
set_tests_properties(RoadmapChecklist PROPERTIES PASS_REGULAR_EXPRESSION "ROADMAP CHECKLIST OK")
add_test(NAME RoadmapChecklistSelfTest
	COMMAND "${Python_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/Tools/CheckRoadmap.py" --self-test)
set_tests_properties(RoadmapChecklistSelfTest PROPERTIES PASS_REGULAR_EXPRESSION "SELF-TEST PASSED")

# update.json, which the editor's update check reads, is written by this tool for each release.
add_test(NAME UpdateManifestSelfTest
	COMMAND "${Python_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/Tools/WriteUpdateManifest.py" --self-test)
set_tests_properties(UpdateManifestSelfTest PROPERTIES PASS_REGULAR_EXPRESSION "SELF-TEST PASSED")

# The update server (a Cloudflare Worker) against a stand-in for GitHub, when Node.js is installed.
find_program(BELLOWS_NODE_EXECUTABLE node)
if(BELLOWS_NODE_EXECUTABLE)
	add_test(NAME UpdateServerTests
		COMMAND "${BELLOWS_NODE_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/Tools/UpdateServer/worker.test.mjs")
	set_tests_properties(UpdateServerTests PROPERTIES PASS_REGULAR_EXPRESSION "WORKER TESTS PASSED")
endif()

# A release package holds everything its programs load: package the build, then run the package.
if(TARGET BellowsEditor AND TARGET ForgeScriptCLI)
	add_test(NAME BellowsPackageTest
		COMMAND "${Python_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/Scripts/PackageTest.py" --build-dir "${CMAKE_BINARY_DIR}"
		WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}")
	set_tests_properties(BellowsPackageTest PROPERTIES
		PASS_REGULAR_EXPRESSION "PACKAGE TEST PASSED"
		FAIL_REGULAR_EXPRESSION "PACKAGE TEST FAILED;FAIL:"
		TIMEOUT 1200)
endif()

if(TARGET BellowsEditor)
	add_test(NAME BellowsEditorFeatureTest
		COMMAND BellowsEditor --headless --no-agent-server --width 960 --height 540 --project "${PROJECT_SOURCE_DIR}/Projects/FeatureTest"
			--run-script "${CMAKE_CURRENT_SOURCE_DIR}/Scripts/EditorFeatureTest.py" --exit
		WORKING_DIRECTORY "${BELLOWS_OUTPUT_DIR}")
	set_tests_properties(BellowsEditorFeatureTest PROPERTIES
		ENVIRONMENT "BELLOWS_FEATURE_TEST=1;BELLOWS_CONFIG_DIR=${CMAKE_BINARY_DIR}/TestEditorConfig;BELLOWS_USER_DATA_DIR=${CMAKE_BINARY_DIR}/TestUserData"
		TIMEOUT 900)
	add_test(NAME BellowsEditorFeatureTest2D
		COMMAND BellowsEditor --headless --no-agent-server --width 960 --height 540 --project "${PROJECT_SOURCE_DIR}/Projects/FeatureTest2D"
			--run-script "${CMAKE_CURRENT_SOURCE_DIR}/Scripts/EditorFeatureTest.py" --exit
		WORKING_DIRECTORY "${BELLOWS_OUTPUT_DIR}")
	set_tests_properties(BellowsEditorFeatureTest2D PROPERTIES
		ENVIRONMENT "BELLOWS_FEATURE_TEST=1;BELLOWS_CONFIG_DIR=${CMAKE_BINARY_DIR}/TestEditorConfig;BELLOWS_USER_DATA_DIR=${CMAKE_BINARY_DIR}/TestUserData"
		TIMEOUT 900)
endif()
