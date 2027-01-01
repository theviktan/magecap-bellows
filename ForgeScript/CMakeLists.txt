# ForgeScript - the natural-language scripting language of MageCap Bellows.
#
# The language core (compiler, virtual machine, standard library) has no engine dependencies:
# it only uses the C++ standard library. The engine binds to it from Bellows/Source/Bellows/Scripting.

file(GLOB_RECURSE FORGESCRIPT_SOURCES CONFIGURE_DEPENDS
	"${CMAKE_CURRENT_SOURCE_DIR}/Source/ForgeScript/*.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/Source/ForgeScript/*.h")

add_library(ForgeScript STATIC ${FORGESCRIPT_SOURCES})
target_include_directories(ForgeScript PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/Source")
# The version is set in ForgeScript.h; every target that uses the library sees the same one. CMake
# reads it when it configures, so a change to the header must make it configure again.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/Source/ForgeScript/ForgeScript.h")
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/Source/ForgeScript/ForgeScript.h" FORGESCRIPT_VERSION_LINE
	REGEX "#define FORGESCRIPT_VERSION \"[0-9]+\\.[0-9]+\\.[0-9]+\"")
string(REGEX MATCH "[0-9]+\\.[0-9]+\\.[0-9]+" FORGESCRIPT_VERSION "${FORGESCRIPT_VERSION_LINE}")
if(NOT FORGESCRIPT_VERSION)
	message(FATAL_ERROR "Could not read FORGESCRIPT_VERSION from ForgeScript.h")
endif()
target_compile_definitions(ForgeScript PUBLIC FORGESCRIPT_VERSION="${FORGESCRIPT_VERSION}")
bellows_set_compile_options(ForgeScript)
set_target_properties(ForgeScript PROPERTIES FOLDER "ForgeScript")

# forgescript: run scripts, check them for mistakes, or try code in the interactive prompt.
add_executable(ForgeScriptCLI CLI/Source/Main.cpp)
set_target_properties(ForgeScriptCLI PROPERTIES OUTPUT_NAME forgescript FOLDER "ForgeScript")
target_link_libraries(ForgeScriptCLI PRIVATE ForgeScript)
bellows_set_compile_options(ForgeScriptCLI)
# On Windows, forgescript.exe shows the ForgeScript icon (Icons/ForgeScript.ico) in Explorer and the taskbar.
bellows_add_app_icon(ForgeScriptCLI "${CMAKE_CURRENT_SOURCE_DIR}/Icons/ForgeScript.ico")

# A small stand-in engine that shows embedding without the rest of Bellows.
add_executable(ForgeScriptEngineExample Examples/EngineIntegration/Main.cpp)
set_target_properties(ForgeScriptEngineExample PROPERTIES FOLDER "ForgeScript")
target_link_libraries(ForgeScriptEngineExample PRIVATE ForgeScript)
bellows_set_compile_options(ForgeScriptEngineExample)

if(BELLOWS_BUILD_TESTS)
	file(GLOB FORGESCRIPT_TEST_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/Tests/Source/*.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/Tests/Source/*.h")
	add_executable(ForgeScriptTests ${FORGESCRIPT_TEST_SOURCES})
	set_target_properties(ForgeScriptTests PROPERTIES FOLDER "ForgeScript")
	target_link_libraries(ForgeScriptTests PRIVATE ForgeScript BellowsDoctest)
	target_compile_definitions(ForgeScriptTests PRIVATE FORGESCRIPT_TEST_SCRIPTS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/Tests/Scripts")
	bellows_set_compile_options(ForgeScriptTests)

	add_test(NAME ForgeScriptTests COMMAND ForgeScriptTests)
	add_test(NAME ForgeScriptEngineExample COMMAND ForgeScriptEngineExample)
	add_test(NAME ForgeScriptCheckCommand
		COMMAND ${CMAKE_COMMAND} -DFORGESCRIPT=$<TARGET_FILE:ForgeScriptCLI> -DFOLDER=${CMAKE_CURRENT_SOURCE_DIR}/Tests/CLI
			-P ${CMAKE_CURRENT_SOURCE_DIR}/Tests/CLI/CheckCommand.cmake)
	add_test(NAME ForgeScriptBenchmarks
		COMMAND ${CMAKE_COMMAND} -DFORGESCRIPT=$<TARGET_FILE:ForgeScriptCLI> -DFOLDER=${CMAKE_CURRENT_SOURCE_DIR}/Benchmarks
			-P ${CMAKE_CURRENT_SOURCE_DIR}/Benchmarks/Benchmarks.cmake)
	add_test(NAME ForgeScriptLspCommand
		COMMAND ${CMAKE_COMMAND} -DFORGESCRIPT=$<TARGET_FILE:ForgeScriptCLI> -DFOLDER=${CMAKE_CURRENT_SOURCE_DIR}/Tests/LSP
			-P ${CMAKE_CURRENT_SOURCE_DIR}/Tests/LSP/LspCommand.cmake)

	# The docs' examples, checked against the engine API (only in the full MageCap Bellows tree).
	set(FORGESCRIPT_DOC_API "${CMAKE_SOURCE_DIR}/Resources/forgescript-api.json")
	if(EXISTS "${FORGESCRIPT_DOC_API}")
		file(GLOB FORGESCRIPT_DOCS CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/docs/ForgeScript/*.md")
		list(APPEND FORGESCRIPT_DOCS "${CMAKE_SOURCE_DIR}/docs/ScriptingAPI.md" "${CMAKE_CURRENT_SOURCE_DIR}/README.md")
		list(JOIN FORGESCRIPT_DOCS "|" FORGESCRIPT_DOC_LIST)
		add_test(NAME ForgeScriptDocExamples
			COMMAND ${CMAKE_COMMAND} -DFORGESCRIPT=$<TARGET_FILE:ForgeScriptCLI> -DAPI=${FORGESCRIPT_DOC_API}
				-DOUT=${CMAKE_CURRENT_BINARY_DIR}/DocExamples "-DDOCS=${FORGESCRIPT_DOC_LIST}"
				-P ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Docs/DocExamples.cmake)

		# docs/ForgeScript/EngineAPI.md, the API for ForgeScript only, is made from the API description and
		# ScriptingAPI.md by Tools/MakeForgeScriptApiDoc.py; it must be made again when either changes.
		add_test(NAME ForgeScriptEngineApiDoc
			COMMAND "${Python_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/Tools/MakeForgeScriptApiDoc.py" --check)
		set_tests_properties(ForgeScriptEngineApiDoc PROPERTIES PASS_REGULAR_EXPRESSION "ENGINE API DOC UP TO DATE")

		# Every script in the repository, against the same engine API: none may use a built-in or engine
		# name for its own (so a new engine name shows up in the change that adds it).
		file(GLOB_RECURSE FORGESCRIPT_REPO_SCRIPTS CONFIGURE_DEPENDS
			"${CMAKE_SOURCE_DIR}/Projects/*.forge" "${CMAKE_CURRENT_SOURCE_DIR}/Tests/Scripts/*.forge"
			"${CMAKE_CURRENT_SOURCE_DIR}/Benchmarks/*.forge")
		list(JOIN FORGESCRIPT_REPO_SCRIPTS "|" FORGESCRIPT_REPO_SCRIPT_LIST)
		add_test(NAME ForgeScriptEngineNames
			COMMAND ${CMAKE_COMMAND} -DFORGESCRIPT=$<TARGET_FILE:ForgeScriptCLI> -DAPI=${FORGESCRIPT_DOC_API}
				"-DSCRIPTS=${FORGESCRIPT_REPO_SCRIPT_LIST}" -P ${CMAKE_CURRENT_SOURCE_DIR}/Tests/Docs/ScriptNames.cmake)
	endif()
endif()
