# Checks every ForgeScript example in the docs with 'forgescript --check' and the engine API, so a
# guide never teaches code the checker refuses, nor gives its own function a built-in's name. Run by ctest:
#   cmake -DFORGESCRIPT=<forgescript> -DAPI=<forgescript-api.json> -DOUT=<scratch folder>
#         -DDOCS=<file|file|...> -P DocExamples.cmake
#
# An example is a block that starts with a ```forge line and ends with a ``` line. Examples with a
# 'use' line, or a 'start worker' line, are left out: the scripts they use exist only in the reader's
# project. An example with
# its own tests (a 'test "..."' line, as in the Cookbook) is also run with 'forgescript --test', so
# what it teaches is what it does, and every example must already be laid out as 'forgescript
# --format' lays it out.

cmake_minimum_required(VERSION 3.24)

file(REMOVE_RECURSE "${OUT}")
file(MAKE_DIRECTORY "${OUT}")

set(checked 0)
set(tested 0)
set(failures "")
string(REPLACE "|" ";" DOCS "${DOCS}")
foreach(doc IN LISTS DOCS)
	file(READ "${doc}" text)
	string(REPLACE "\r\n" "\n" text "${text}")
	get_filename_component(docName "${doc}" NAME)
	get_filename_component(docStem "${doc}" NAME_WE)
	set(rest "${text}")
	set(offset 0)
	while(TRUE)
		string(FIND "${rest}" "```forge\n" start)
		if(start EQUAL -1)
			break()
		endif()
		# The line the example starts on, for the message.
		math(EXPR before "${offset} + ${start}")
		string(SUBSTRING "${text}" 0 ${before} head)
		string(REGEX MATCHALL "\n" breaks "${head}")
		list(LENGTH breaks line)
		math(EXPR line "${line} + 1")

		math(EXPR codeStart "${start} + 9")
		string(SUBSTRING "${rest}" ${codeStart} -1 rest)
		math(EXPR offset "${offset} + ${codeStart}")
		string(FIND "${rest}" "\n```" end)
		if(end EQUAL -1)
			list(APPEND failures "${docName}:${line}: the example has no closing ```")
			break()
		endif()
		math(EXPR codeLength "${end} + 1")
		string(SUBSTRING "${rest}" 0 ${codeLength} code)
		math(EXPR skip "${end} + 4")
		string(SUBSTRING "${rest}" ${skip} -1 rest)
		math(EXPR offset "${offset} + ${skip}")

		if(code MATCHES "(^|\n)[ \t]*use \"" OR code MATCHES "start worker \"")
			continue()
		endif()
		set(file "${OUT}/${docStem}_${line}.forge")
		file(WRITE "${file}" "${code}")
		execute_process(COMMAND "${FORGESCRIPT}" --check --api "${API}" "${file}"
			RESULT_VARIABLE exitCode OUTPUT_VARIABLE out ERROR_VARIABLE err)
		math(EXPR checked "${checked} + 1")
		if(NOT exitCode EQUAL 0)
			string(STRIP "${out}${err}" said)
			list(APPEND failures "${docName}:${line}: ${said}")
			continue()
		endif()
		# An example must not take or hide a built-in or engine name: when Bellows adds a name an example
		# already uses, this fails in that change, not later in a reader's game (audit S-15).
		if("${out}${err}" MATCHES "takes the name of the built-in|hides the built-in")
			string(STRIP "${out}${err}" said)
			list(APPEND failures "${docName}:${line}: uses a built-in or engine name for its own:\n${said}")
			continue()
		endif()
		# A Cookbook recipe is code to copy into a game, so it must have no warning at all: a new warning
		# that fires on one (a checker change, or a new engine name) shows up in the change that causes it.
		# The other guides show some warnings on purpose, to teach them. One warning is expected: "Nothing
		# listens for" an event a recipe triggers for the game's other scripts, which, like the scripts
		# a 'use' example reads, exist only in the reader's project.
		if(docName STREQUAL "Cookbook.md")
			execute_process(COMMAND "${FORGESCRIPT}" --check --strict --api "${API}" "${file}"
				RESULT_VARIABLE exitCode OUTPUT_VARIABLE out ERROR_VARIABLE err)
			if(NOT exitCode EQUAL 0)
				string(REGEX REPLACE "[^\n]*: warning: Nothing listens for '[^\n]*\n?" "" others "${out}${err}")
				string(REGEX REPLACE "[^\n]*: no mistakes found[^\n]*\n?" "" others "${others}")
				string(STRIP "${others}" others)
				if(NOT others STREQUAL "")
					string(STRIP "${out}${err}" said)
					list(APPEND failures "${docName}:${line}: a recipe must have no warnings:\n${said}")
					continue()
				endif()
			endif()
		endif()
		# Each example is laid out the way 'forgescript --format' lays it out, so the docs teach one style.
		execute_process(COMMAND "${FORGESCRIPT}" --format --check "${file}"
			RESULT_VARIABLE exitCode OUTPUT_VARIABLE out ERROR_VARIABLE err)
		if(NOT exitCode EQUAL 0)
			list(APPEND failures "${docName}:${line}: not laid out the way forgescript --format lays it out")
			continue()
		endif()
		if(code MATCHES "(^|\n)test \"")
			execute_process(COMMAND "${FORGESCRIPT}" --test "${file}"
				RESULT_VARIABLE exitCode OUTPUT_VARIABLE out ERROR_VARIABLE err)
			math(EXPR tested "${tested} + 1")
			if(NOT exitCode EQUAL 0)
				string(STRIP "${out}${err}" said)
				list(APPEND failures "${docName}:${line}: its tests fail:\n${said}")
			endif()
		endif()
	endwhile()
endforeach()

if(checked LESS 50)
	message(FATAL_ERROR "Only ${checked} examples were found; the docs or this test's patterns have moved")
endif()
if(failures)
	list(JOIN failures "\n" all)
	message(FATAL_ERROR "Examples in the docs that forgescript --check refuses:\n${all}")
endif()
message(STATUS "${checked} examples in the docs pass forgescript --check, and the tests of ${tested} of them pass")
