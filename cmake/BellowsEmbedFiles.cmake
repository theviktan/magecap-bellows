# Writes a C++ source that holds files' bytes, for code that needs them at run time without shipping
# them beside the program (the shader compiler reads the engine's shader sources this way).
#
# Run as a script: cmake -DOUTPUT=<file.cpp> -DBASE_DIR=<dir> -DFUNCTION=<name> -DFILES_LIST=<list file> -P BellowsEmbedFiles.cmake
# The source defines, in namespace Bellows,
#   std::string_view <FUNCTION>(std::string_view name)
# which gives a file's text by its path relative to BASE_DIR (with /), or an empty view.
# Bytes are written as numbers, not string literals, so no compiler's literal length limit applies.

# The files may come as a list file (one path a line) instead, which is how the build passes them.
if(FILES_LIST)
	file(STRINGS "${FILES_LIST}" FILES)
endif()

if(NOT OUTPUT OR NOT BASE_DIR OR NOT FUNCTION)
	message(FATAL_ERROR "BellowsEmbedFiles.cmake needs OUTPUT, BASE_DIR and FUNCTION")
endif()

# With -DHASH_ONLY=ON it writes only std::string_view <FUNCTION>(), a SHA-256 of the files' names and
# bytes: what code that doesn't carry the files (the engine) can compare against what compiled with them.
if(HASH_ONLY)
	set(all "")
	foreach(file ${FILES})
		file(RELATIVE_PATH name "${BASE_DIR}" "${file}")
		file(READ "${file}" text HEX)
		string(APPEND all "${name}:${text};")
	endforeach()
	string(SHA256 hash "${all}")
	set(body "// Made by cmake/BellowsEmbedFiles.cmake; don't change it by hand.\n#include <string_view>\n\nnamespace Bellows {\n\n")
	string(APPEND body "\tstd::string_view ${FUNCTION}()\n\t{\n\t\treturn \"${hash}\";\n\t}\n\n}\n")
	if(EXISTS "${OUTPUT}")
		file(READ "${OUTPUT}" previous)
		if(previous STREQUAL body)
			return()
		endif()
	endif()
	file(WRITE "${OUTPUT}" "${body}")
	return()
endif()

set(body "// Made by cmake/BellowsEmbedFiles.cmake; don't change it by hand.\n")
string(APPEND body "#include <array>\n#include <cstddef>\n#include <string_view>\n\nnamespace Bellows {\n\n\tnamespace {\n\n")
set(table "")
set(index 0)
foreach(file ${FILES})
	file(RELATIVE_PATH name "${BASE_DIR}" "${file}")
	file(READ "${file}" hex HEX)
	string(LENGTH "${hex}" hexLength)
	math(EXPR size "${hexLength} / 2")
	string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," bytes "${hex}")
	string(REGEX REPLACE "((0x[0-9a-f][0-9a-f],){32})" "\\1\n\t\t\t" bytes "${bytes}")
	string(APPEND body "\t\tconstexpr unsigned char c_File${index}[] = {\n\t\t\t${bytes}0x00 };\n")
	string(APPEND table "\t\t\t{ \"${name}\", std::string_view(reinterpret_cast<const char*>(c_File${index}), ${size}) },\n")
	math(EXPR index "${index} + 1")
endforeach()

string(APPEND body "\n\t\tstruct EmbeddedFile\n\t\t{\n\t\t\tstd::string_view Name;\n\t\t\tstd::string_view Text;\n\t\t};\n\n")
string(APPEND body "\t\tconst EmbeddedFile c_Files[] = {\n${table}\t\t};\n\n\t}\n\n")
string(APPEND body "\tstd::string_view ${FUNCTION}(std::string_view name)\n\t{\n")
string(APPEND body "\t\tfor (const EmbeddedFile& file : c_Files)\n\t\t{\n\t\t\tif (file.Name == name)\n\t\t\t\treturn file.Text;\n\t\t}\n")
string(APPEND body "\t\treturn {};\n\t}\n\n}\n")

# Only rewrite a changed file, so a build that changed no shader doesn't recompile it.
if(EXISTS "${OUTPUT}")
	file(READ "${OUTPUT}" previous)
	if(previous STREQUAL body)
		return()
	endif()
endif()
file(WRITE "${OUTPUT}" "${body}")
