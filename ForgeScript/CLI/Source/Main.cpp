#include "ForgeScript/ForgeScript.h"
#include "ForgeScript/Compiler/ScriptVariables.h"
#include "ForgeScript/Tools/Formatter.h"
#include "ForgeScript/Tools/LanguageServer.h"
#include "ForgeScript/Tools/ProjectPaths.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
	// NOMINMAX and WIN32_LEAN_AND_MEAN come from BellowsCompileOptions.cmake.
	#include <fcntl.h>
	#include <io.h>
	#include <windows.h>
#endif

// The forgescript command line tool.
//
//   forgescript                      start the interactive prompt
//   forgescript game.forge           run a script
//   forgescript --check game.forge   check a script for mistakes without running it
//   forgescript --check --json game.forge                      the mistakes as JSON, for editors
//   forgescript --check --stdin --name Scripts/game.forge      check text from standard input
//   forgescript --realtime game.forge   run with real time, so "wait 2 seconds" really waits
//   forgescript --test game.forge    run the script, then its 'test "..." ... end' blocks
//   forgescript --settings game.forge   list the top-level settings an engine reads from the script
//
// Exit codes (tools depend on them): 0 no mistakes / ran fine / every test passed, 1 a test failed
// (or, with --check --strict, the script has warnings),
// 64 wrong usage, 65 the script has mistakes, 66 the file could not be opened, 70 the script failed
// while running.

namespace {

	bool ReadFile(const std::filesystem::path& path, std::string& outText)
	{
		return ForgeScript::ReadTextFile(path, outText);
	}

	// "use "helpers"" looks for helpers.forge in 'baseFolder' (see FindUseFolder).
	void InstallFileLoader(ForgeScript::VM& vm, const std::filesystem::path& baseFolder)
	{
		vm.SetModuleLoader([baseFolder](const std::string& path, std::string& outName, std::string& outSource)
		{
			const std::filesystem::path candidate = ForgeScript::ResolveUsePath(baseFolder, path);
			if (!ReadFile(candidate, outSource))
				return false;
			outName = candidate.filename().string();
			return true;
		});
	}

	// The folder this program is in, where the engine's forgescript-api.json is installed.
	std::filesystem::path ProgramFolder(const char* argv0)
	{
		std::error_code error;
#ifdef _WIN32
		wchar_t buffer[32768];
		const DWORD length = GetModuleFileNameW(nullptr, buffer, static_cast<DWORD>(std::size(buffer)));
		if (length > 0 && length < std::size(buffer))
			return std::filesystem::path(std::wstring(buffer, length)).parent_path();
#else
		const std::filesystem::path self = std::filesystem::read_symlink("/proc/self/exe", error);
		if (!error)
			return self.parent_path();
#endif
		return std::filesystem::absolute(argv0, error).parent_path();
	}

	// forgescript-api.json next to this program, as MageCap Bellows installs it; empty when there is none.
	std::filesystem::path InstalledApi(const char* argv0)
	{
		const std::filesystem::path installed = ProgramFolder(argv0) / "forgescript-api.json";
		std::error_code error;
		return std::filesystem::exists(installed, error) ? installed : std::filesystem::path();
	}

	int RunLanguageServer(const std::filesystem::path& apiFile)
	{
#ifdef _WIN32
		// LSP counts bytes, so Windows must not turn \n into \r\n on the way in or out.
		_setmode(_fileno(stdin), _O_BINARY);
		_setmode(_fileno(stdout), _O_BINARY);
#endif
		ForgeScript::LanguageServer::Options options;
		options.ApiFile = apiFile;
		ForgeScript::LanguageServer server(options);
		return server.Run(std::cin, std::cout);
	}

	void PrintUsage()
	{
		std::cout <<
			"ForgeScript " FORGESCRIPT_VERSION "\n"
			"\n"
			"Usage:\n"
			"  forgescript                         start the interactive prompt\n"
			"  forgescript <script.forge>          run a script\n"
			"  forgescript --check <script.forge>  check a script for mistakes\n"
			"      --json                          print the mistakes as JSON\n"
			"      --stdin                         read the script from standard input\n"
			"      --name <path>                   the script's path, for messages and 'use' (with --stdin)\n"
			"      --strict                        count warnings too: exit with 1 when there are any (for CI)\n"
			"  forgescript --lsp                   run as a language server for editors (LSP over stdin/stdout)\n"
			"      --api <file>                    the engine API description, for --lsp and --check\n"
			"                                      (default: forgescript-api.json\n"
			"                                      next to this program)\n"
			"  forgescript --realtime <script>     run using real time for 'wait'\n"
			"  forgescript --test <script.forge>   run the script, then its tests ('test \"name\" ... end')\n"
			"  forgescript --settings <script>     list the script's top-level settings, as an engine reads them\n"
			"  forgescript --format <script.forge> lay the script out the standard way (rewrites the file)\n"
			"      --check                         change nothing; exit with 1 when it needs formatting\n"
			"      --stdin                         read the script from standard input, print the result\n"
			"  forgescript --benchmark <scripts>   run each script 5 times: its instructions and median time\n"
			"  forgescript --profile <script>      run the script, then list where its instructions went\n"
			"      --lines                         also list the busiest lines, with about how long each took\n"
			"      --json                          the profile as JSON (\"format\": 1), with every line, for tools\n"
			"      --output <file>                 write the profile to a file instead of the screen\n"
			"  forgescript --version               show the version\n";
	}

	// forgescript --format: 0 when the script is laid out (or already was), 1 when --check finds it
	// isn't, 65 when it can't be formatted, 66 when it can't be read or written.
	int FormatFile(const std::string& fileName, bool fromStdin, bool checkOnly)
	{
		std::string source;
		if (fromStdin)
		{
#ifdef _WIN32
			// The text goes back out byte for byte, keeping its own line breaks.
			_setmode(_fileno(stdin), _O_BINARY);
			_setmode(_fileno(stdout), _O_BINARY);
#endif
			source.assign(std::istreambuf_iterator<char>(std::cin), std::istreambuf_iterator<char>());
		}
		else if (!ReadFile(fileName, source))
		{
			std::cerr << "Could not open '" << fileName << "'." << std::endl;
			return 66;
		}
		const std::string shownName = fromStdin ? (fileName.empty() ? std::string("stdin") : fileName) : fileName;
		const ForgeScript::FormatResult result = ForgeScript::FormatScript(source);
		if (!result.Error.empty())
		{
			std::cerr << shownName;
			if (result.ErrorLine > 0)
				std::cerr << ":" << result.ErrorLine;
			std::cerr << ": " << result.Error << std::endl;
			return 65;
		}
		if (checkOnly)
		{
			if (result.Changed)
			{
				std::cerr << shownName << ": not formatted. Run: forgescript --format " << shownName << std::endl;
				return 1;
			}
			std::cout << shownName << ": already formatted." << std::endl;
			return 0;
		}
		if (fromStdin)
		{
			std::cout << result.Text << std::flush;
			return 0;
		}
		if (!result.Changed)
		{
			std::cout << shownName << ": already formatted." << std::endl;
			return 0;
		}
		// Written next to the script first, then moved over it, so a failed write never leaves half a file.
		const std::filesystem::path path(fileName);
		std::filesystem::path temporary = path;
		temporary += ".formatting";
		{
			std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
			out << result.Text;
			if (!out.flush())
			{
				std::cerr << "Could not write '" << fileName << "'." << std::endl;
				std::error_code ignored;
				std::filesystem::remove(temporary, ignored);
				return 66;
			}
		}
		std::error_code error;
		std::filesystem::rename(temporary, path, error);
		if (error)
		{
			std::cerr << "Could not write '" << fileName << "': " << error.message() << std::endl;
			std::filesystem::remove(temporary, error);
			return 66;
		}
		std::cout << shownName << ": formatted." << std::endl;
		return 0;
	}

	// The profile's table: the functions that ran the most instructions, at most 30, with their share,
	// their calls and where they are.
	std::string ProfileReport(const std::string& scriptName, const std::vector<ForgeScript::ProfileEntry>& entries)
	{
		uint64_t total = 0;
		for (const ForgeScript::ProfileEntry& entry : entries)
			total += entry.Instructions;
		std::ostringstream out;
		out << "Profile of " << scriptName << ": " << total << " instructions in script code\n";
		out << "  instructions       %      calls  function\n";
		const size_t shown = std::min<size_t>(entries.size(), 30);
		for (size_t i = 0; i < shown; i++)
		{
			const ForgeScript::ProfileEntry& entry = entries[i];
			char line[96];
			std::snprintf(line, sizeof(line), "  %12llu  %5.1f%%  %9llu  ", static_cast<unsigned long long>(entry.Instructions),
				total ? 100.0 * static_cast<double>(entry.Instructions) / static_cast<double>(total) : 0.0,
				static_cast<unsigned long long>(entry.Calls));
			out << line << (entry.Function.empty() ? std::string("(top of the script)") : entry.Function) << " (" << entry.File;
			if (entry.Line > 0)
				out << " line " << entry.Line;
			out << ")\n";
		}
		if (entries.size() > shown)
			out << "  ... and " << entries.size() - shown << " more functions\n";
		return out.str();
	}

	// --profile --lines: the 20 busiest lines over every function, after the functions' table. The time
	// is "about": it comes from samples of the real clock (see ProfileEntry::Seconds).
	std::string ProfileLinesReport(const std::vector<ForgeScript::ProfileEntry>& entries)
	{
		struct Place
		{
			const ForgeScript::ProfileEntry* Entry;
			ForgeScript::ProfileLine Line;
		};
		std::vector<Place> places;
		uint64_t total = 0;
		for (const ForgeScript::ProfileEntry& entry : entries)
		{
			total += entry.Instructions;
			for (const ForgeScript::ProfileLine& line : entry.Lines)
				places.push_back({ &entry, line });
		}
		std::stable_sort(places.begin(), places.end(), [](const Place& a, const Place& b) { return a.Line.Instructions > b.Line.Instructions; });
		std::ostringstream out;
		out << "Busiest lines:\n";
		out << "  instructions       %   about ms  line\n";
		const size_t shown = std::min<size_t>(places.size(), 20);
		for (size_t i = 0; i < shown; i++)
		{
			const Place& place = places[i];
			char line[96];
			std::snprintf(line, sizeof(line), "  %12llu  %5.1f%%  %9.1f  ", static_cast<unsigned long long>(place.Line.Instructions),
				total ? 100.0 * static_cast<double>(place.Line.Instructions) / static_cast<double>(total) : 0.0, place.Line.Seconds * 1000.0);
			out << line << place.Entry->File << " line " << place.Line.Line << " ("
				<< (place.Entry->Function.empty() ? std::string("top of the script") : place.Entry->Function) << ")\n";
		}
		if (places.size() > shown)
			out << "  ... and " << places.size() - shown << " more lines\n";
		return out.str();
	}

	// --profile --json: the whole profile for tools. "format" goes up when a field changes meaning, so
	// a tool can say "newer than I read" instead of guessing; new fields may come without it.
	std::string ProfileJson(const std::string& scriptName, const std::vector<ForgeScript::ProfileEntry>& entries)
	{
		uint64_t total = 0;
		double seconds = 0;
		ForgeScript::Json::Array functions;
		for (const ForgeScript::ProfileEntry& entry : entries)
		{
			total += entry.Instructions;
			seconds += entry.Seconds;
			ForgeScript::Json::Array lines;
			for (const ForgeScript::ProfileLine& line : entry.Lines)
			{
				ForgeScript::Json item;
				item.Set("line", line.Line).Set("instructions", static_cast<double>(line.Instructions)).Set("seconds", line.Seconds);
				lines.push_back(std::move(item));
			}
			ForgeScript::Json function;
			function.Set("function", entry.Function).Set("file", entry.File).Set("line", entry.Line)
				.Set("instructions", static_cast<double>(entry.Instructions)).Set("calls", static_cast<double>(entry.Calls))
				.Set("seconds", entry.Seconds).Set("lines", ForgeScript::Json(std::move(lines)));
			functions.push_back(std::move(function));
		}
		ForgeScript::Json profile;
		profile.Set("format", 1).Set("script", scriptName).Set("instructions", static_cast<double>(total)).Set("seconds", seconds)
			.Set("functions", ForgeScript::Json(std::move(functions)));
		return profile.Dump() + "\n";
	}

	struct ProfileOptions
	{
		bool On = false;
		bool Lines = false; // --lines: the busiest lines too
		bool Json = false;  // --json: JSON instead of the tables
		std::string Output; // --output: a file instead of the screen
	};

	int RunFile(const std::string& fileName, bool realtime, const ProfileOptions& profile = ProfileOptions())
	{
		std::string source;
		if (!ReadFile(fileName, source))
		{
			std::cerr << "Could not open '" << fileName << "'." << std::endl;
			return 66;
		}

		ForgeScript::VM vm;
		std::filesystem::path path(fileName);
		InstallFileLoader(vm, ForgeScript::FindUseFolder(fileName));

		bool hadError = false;
		vm.SetErrorHandler([&hadError](const ForgeScript::ScriptError& error)
		{
			hadError = true;
			std::cerr << error.ToString() << std::endl;
		});

		if (profile.On)
			vm.StartProfile();
		ForgeScript::LoadResult result = vm.Load(source, path.filename().string());
		if (!result.Success)
			return 70;

		// Keep the "game loop" going while scripts are waiting.
		constexpr double step = 1.0 / 60.0;
		constexpr double maxSeconds = 60.0 * 60.0;
		auto last = std::chrono::steady_clock::now();
		while ((vm.GetTaskCount() > 0 || vm.HasWorkerWork()) && vm.GetTime() < maxSeconds)
		{
			if (realtime)
			{
				std::this_thread::sleep_for(std::chrono::milliseconds(16));
				auto now = std::chrono::steady_clock::now();
				double elapsed = std::chrono::duration<double>(now - last).count();
				last = now;
				vm.Update(elapsed);
			}
			else
			{
				vm.Update(step);
			}
		}
		if (profile.On)
		{
			const std::string scriptName = ForgeScript::PathToUtf8(path.filename());
			const std::vector<ForgeScript::ProfileEntry> entries = vm.TakeProfile();
			std::string report;
			if (profile.Json)
				report = ProfileJson(scriptName, entries);
			else
			{
				report = ProfileReport(scriptName, entries);
				if (profile.Lines)
					report += ProfileLinesReport(entries);
			}
			if (profile.Output.empty())
				std::cout << report << std::flush;
			else
			{
				std::ofstream out(ForgeScript::PathFromUtf8(profile.Output), std::ios::binary | std::ios::trunc);
				out << report;
				if (!out.flush())
				{
					std::cerr << "Could not write '" << profile.Output << "'." << std::endl;
					return 66;
				}
				std::cout << "Profile written to " << profile.Output << std::endl;
			}
		}
		return hadError ? 70 : 0;
	}

	// forgescript --benchmark: runs each script five times, each in a new VM with game time stepping by
	// 1/60 second, and prints one line per script: the instructions it executed (the same on every
	// machine, so tests can compare them) and the median wall time (which isn't). 70 when a script
	// fails or doesn't do the same count every run, 66 when one can't be read.
	int RunBenchmarks(const std::vector<std::string>& fileNames)
	{
		constexpr int c_Runs = 5;
		int exitCode = 0;
		for (const std::string& fileName : fileNames)
		{
			std::string source;
			if (!ReadFile(fileName, source))
			{
				std::cerr << "Could not open '" << fileName << "'." << std::endl;
				return 66;
			}
			const std::filesystem::path path(fileName);
			std::vector<double> milliseconds;
			uint64_t instructions = 0;
			bool failed = false;
			for (int run = 0; run < c_Runs && !failed; run++)
			{
				ForgeScript::VMConfig config;
				config.CountInstructions = true;
				ForgeScript::VM vm(config);
				InstallFileLoader(vm, ForgeScript::FindUseFolder(fileName));
				vm.SetErrorHandler([&failed](const ForgeScript::ScriptError& error)
				{
					failed = true;
					std::cerr << error.ToString() << std::endl;
				});
				// What the script says isn't part of the measurement.
				vm.SetPrintHandler([](const std::string&) {});
				const auto start = std::chrono::steady_clock::now();
				if (!vm.Load(source, ForgeScript::PathToUtf8(path.filename())).Success)
				{
					failed = true;
					break;
				}
				while ((vm.GetTaskCount() > 0 || vm.HasWorkerWork()) && vm.GetTime() < 60.0 * 60.0)
					vm.Update(1.0 / 60.0);
				milliseconds.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
				if (run > 0 && vm.GetInstructionsRun() != instructions)
				{
					std::cerr << fileName << ": ran " << vm.GetInstructionsRun() << " instructions, but " << instructions <<
						" the first time. A benchmark must do the same work every run (use random_seed)." << std::endl;
					failed = true;
				}
				instructions = vm.GetInstructionsRun();
			}
			if (failed)
			{
				exitCode = 70;
				continue;
			}
			std::sort(milliseconds.begin(), milliseconds.end());
			char time[32];
			std::snprintf(time, sizeof(time), "%.1f", milliseconds[milliseconds.size() / 2]);
			std::cout << ForgeScript::PathToUtf8(path.filename()) << " instructions " << instructions << " median " << time << " ms" << std::endl;
		}
		return exitCode;
	}

	// Runs the script, then each of its tests in order: PASS or FAIL with the reason, then a summary.
	int RunTests(const std::string& fileName)
	{
		std::string source;
		if (!ReadFile(fileName, source))
		{
			std::cerr << "Could not open '" << fileName << "'." << std::endl;
			return 66;
		}

		ForgeScript::VM vm;
		std::filesystem::path path(fileName);
		InstallFileLoader(vm, ForgeScript::FindUseFolder(fileName));
		// Until the tests start, errors are the script's own and are shown as when it runs.
		bool testing = false;
		vm.SetErrorHandler([&testing](const ForgeScript::ScriptError& error)
		{
			if (!testing)
				std::cerr << error.ToString() << std::endl;
		});

		ForgeScript::LoadResult result = vm.Load(source, path.filename().string());
		if (!result.Success)
			return 70;

		const std::vector<std::string> names = vm.GetTestNames(result.LoadedModule);
		if (names.empty())
		{
			std::cout << "No tests in " << path.filename().string() << ". Write one like:\n"
				"test \"adding works\"\n\texpect 1 + 1 is 2\nend" << std::endl;
			return 0;
		}

		testing = true;
		size_t failed = 0;
		for (size_t i = 0; i < names.size(); i++)
		{
			std::string failure;
			if (vm.RunTest(result.LoadedModule, i, failure))
			{
				std::cout << "PASS " << names[i] << std::endl;
				continue;
			}
			failed++;
			std::cout << "FAIL " << names[i] << std::endl;
			std::istringstream lines(failure);
			for (std::string line; std::getline(lines, line);)
				std::cout << "    " << line << std::endl;
		}
		std::cout << "\n" << names.size() << (names.size() == 1 ? " test: " : " tests: ") << names.size() - failed << " passed, "
			<< failed << " failed." << std::endl;
		return failed > 0 ? 1 : 0;
	}

	std::string JsonString(const std::string& text)
	{
		std::string out = "\"";
		for (unsigned char c : text)
		{
			switch (c)
			{
				case '"':  out += "\\\""; break;
				case '\\': out += "\\\\"; break;
				case '\n': out += "\\n"; break;
				case '\r': out += "\\r"; break;
				case '\t': out += "\\t"; break;
				default:
					if (c < 0x20)
					{
						char escaped[8];
						std::snprintf(escaped, sizeof(escaped), "\\u%04x", c);
						out += escaped;
					}
					else
					{
						out += static_cast<char>(c);
					}
			}
		}
		return out + "\"";
	}

	// The same shape as "BellowsEditor --check-script --json", so editors read both tools alike:
	// { "file": ..., "diagnostics": [ { "line", "column", "endColumn", "severity", "message", "fix"? } ] }.
	// endColumn is one past the end of the mistake's line, since the checker reports where it starts.
	// Warnings come after the mistakes, with "severity":"warning"; they never change the exit code.
	std::string MistakesToJson(const std::string& fileName, const std::string& source, const std::vector<ForgeScript::CompileError>& mistakes,
		const std::vector<ForgeScript::CompileError>& warnings)
	{
		std::vector<size_t> lineLengths;
		size_t start = 0;
		while (true)
		{
			const size_t end = source.find('\n', start);
			const size_t lineEnd = end == std::string::npos ? source.size() : end;
			size_t length = lineEnd - start;
			if (length > 0 && source[lineEnd - 1] == '\r')
				length--;
			lineLengths.push_back(length);
			if (end == std::string::npos)
				break;
			start = end + 1;
		}

		std::string json = "{\"file\":" + JsonString(fileName) + ",\"diagnostics\":[";
		for (size_t i = 0; i < mistakes.size() + warnings.size(); i++)
		{
			const bool warning = i >= mistakes.size();
			const ForgeScript::CompileError& mistake = warning ? warnings[i - mistakes.size()] : mistakes[i];
			const size_t line = static_cast<size_t>(std::max(mistake.Line, 0));
			const size_t column = static_cast<size_t>(std::max(mistake.Column, 0));
			const size_t lineLength = line > 0 && line <= lineLengths.size() ? lineLengths[line - 1] : 0;
			if (i > 0)
				json += ",";
			json += "{\"line\":" + std::to_string(line) + ",\"column\":" + std::to_string(column) +
				",\"endColumn\":" + std::to_string(std::max(lineLength + 1, column + 1)) +
				",\"severity\":\"" + (warning ? "warning" : "error") + "\",\"message\":" + JsonString(mistake.Message);
			// A change the message names exactly, for an editor's quick-fix button (columns are 1-based bytes,
			// the end not included; equal ends insert "newText").
			if (mistake.HasFix())
				json += ",\"fix\":{\"title\":" + JsonString(mistake.FixTitle) + ",\"line\":" + std::to_string(mistake.FixLine) +
					",\"column\":" + std::to_string(mistake.FixColumn) + ",\"endLine\":" + std::to_string(mistake.FixEndLine) +
					",\"endColumn\":" + std::to_string(mistake.FixEndColumn) + ",\"newText\":" + JsonString(mistake.FixText) + "}";
			json += "}";
		}
		return json + "]}";
	}

	struct CheckOptions
	{
		std::string FileName;   // as given; may be empty with --stdin
		std::filesystem::path ApiFile;   // the engine API description; empty: the language only
		bool ApiGiven = false;           // --api was given, so a file that can't be read is a mistake
		bool Json = false;
		bool FromStdin = false;
		bool Strict = false;             // --strict: a warning fails the check too, for CI
	};

	int CheckScript(const CheckOptions& options)
	{
		std::string source;
		if (options.FromStdin)
		{
			source.assign(std::istreambuf_iterator<char>(std::cin), std::istreambuf_iterator<char>());
		}
		else if (!ReadFile(options.FileName, source))
		{
			std::cerr << "Could not open '" << options.FileName << "'." << std::endl;
			return 66;
		}

		const std::string fileName = options.FileName.empty() ? std::string("stdin") : options.FileName;
		// The language server's own checks, so the editor and --check always agree: the engine's phrases
		// and functions from forgescript-api.json, and "use" resolved from the checked file's place, even
		// when its text came from standard input.
		ForgeScript::LanguageServer::Options serverOptions;
		serverOptions.ApiFile = options.ApiFile;
		const ForgeScript::LanguageServer checker(serverOptions);
		if (options.ApiGiven && !checker.GetApiError().empty())
		{
			std::cerr << checker.GetApiError() << "." << std::endl;
			return 66;
		}
		const std::filesystem::path path(fileName);
		const std::vector<ForgeScript::CompileError> mistakes = checker.FindMistakesIn(path, source);
		// Warnings only for a script without mistakes, as in the language server: fix those first.
		const std::vector<ForgeScript::CompileError> warnings = mistakes.empty() ?
			checker.FindWarningsIn(path, source) : std::vector<ForgeScript::CompileError>();

		if (options.Json)
		{
			std::cout << MistakesToJson(fileName, source, mistakes, warnings) << std::endl;
		}
		else
		{
			for (const ForgeScript::CompileError& mistake : mistakes)
				std::cerr << mistake.ToString() << std::endl;
			for (const ForgeScript::CompileError& warning : warnings)
			{
				// The mistakes' layout with "warning: " after the place, as C compilers write it.
				ForgeScript::CompileError shown = warning;
				shown.Message = "warning: " + shown.Message;
				std::cerr << shown.ToString() << std::endl;
			}
			if (mistakes.empty() && (!options.Strict || warnings.empty()))
				std::cout << fileName << ": no mistakes found." << std::endl;
			else if (mistakes.empty())
				std::cout << fileName << ": no mistakes found, but " << warnings.size() << (warnings.size() == 1 ? " warning" : " warnings") <<
					", and --strict counts warnings." << std::endl;
		}
		if (!mistakes.empty())
			return 65;
		return options.Strict && !warnings.empty() ? 1 : 0;
	}

	bool NeedsMoreInput(const std::string& message)
	{
		return message.find("is missing its 'end'") != std::string::npos ||
			message.find("missing its closing") != std::string::npos ||
			message.find("but the line ended") != std::string::npos;
	}

	// A number as a script would write it: 2.5, 3, -4.
	std::string SettingNumber(double number)
	{
		char text[32];
		std::snprintf(text, sizeof(text), "%.15g", number);
		return text;
	}

	// forgescript --settings: one line per setting FindScriptVariables finds, the way an engine reads
	// them for its Inspector, like "player.forge:2: speed = 2.5 (number)". It doesn't check the script
	// for mistakes; an engine checks first and shows no settings for a script with mistakes.
	// 0 when the script was read, 66 when it couldn't be.
	int ListSettings(const std::string& fileName)
	{
		const std::filesystem::path path = ForgeScript::PathFromUtf8(fileName);
		std::string source;
		if (!ReadFile(path, source))
		{
			std::cerr << "Could not open '" << fileName << "'." << std::endl;
			return 66;
		}
		using Kind = ForgeScript::ScriptVariable::ValueKind;
		const std::string shownName = ForgeScript::PathToUtf8(path.filename());
		const std::vector<ForgeScript::ScriptVariable> settings = ForgeScript::FindScriptVariables(source);
		for (const ForgeScript::ScriptVariable& setting : settings)
		{
			const double* c = setting.Components;
			std::string value;
			std::string kind;
			switch (setting.Kind)
			{
				case Kind::Number:      value = SettingNumber(setting.Number); kind = "number"; break;
				case Kind::WholeNumber: value = SettingNumber(setting.Number); kind = "whole number"; break;
				case Kind::Text:
				{
					value = "\"";
					for (char ch : setting.Text)
					{
						if (ch == '"' || ch == '\\')
							value += '\\';
						if (ch == '\n')
							value += "\\n";
						else if (ch == '\t')
							value += "\\t";
						else
							value += ch;
					}
					value += "\"";
					kind = "text";
					break;
				}
				case Kind::Boolean:     value = setting.Boolean ? "true" : "false"; kind = "boolean"; break;
				case Kind::Vector2:     value = "vector(" + SettingNumber(c[0]) + ", " + SettingNumber(c[1]) + ")"; kind = "vector"; break;
				case Kind::Vector3:     value = "vector(" + SettingNumber(c[0]) + ", " + SettingNumber(c[1]) + ", " + SettingNumber(c[2]) + ")"; kind = "vector"; break;
				case Kind::Color:
					value = "[" + SettingNumber(c[0]) + ", " + SettingNumber(c[1]) + ", " + SettingNumber(c[2]) + ", " + SettingNumber(c[3]) + "]";
					kind = "color";
					break;
				case Kind::Entity:      value = "nothing"; kind = "Entity"; break;
			}
			std::cout << shownName << ":" << setting.Line << ": " << setting.Name << " = " << value << " (" << kind;
			if (!setting.Type.empty())
				std::cout << ", as " << setting.Type;
			std::cout << ")" << std::endl;
		}
		if (settings.empty())
			std::cout << shownName << ": no settings found." << std::endl;
		return 0;
	}

	int RunPrompt()
	{
		ForgeScript::VM vm;
		InstallFileLoader(vm, std::filesystem::current_path());
		vm.SetErrorHandler([](const ForgeScript::ScriptError& error) { std::cerr << error.ToString() << std::endl; });
		ForgeScript::Module* module = vm.CreateModule("prompt");

		std::cout << "ForgeScript " FORGESCRIPT_VERSION " - type code and press Enter. Type 'quit' to leave." << std::endl;
		ForgeScript::CompileOptions options;
		options.Repl = true;

		std::string buffer;
		std::string line;
		while (true)
		{
			std::cout << (buffer.empty() ? "forgescript> " : "  ...> ") << std::flush;
			if (!std::getline(std::cin, line))
				break;
			if (buffer.empty() && (line == "quit" || line == "exit"))
				break;

			buffer += line + "\n";
			ForgeScript::CompileError error;
			if (!vm.Check(buffer, "prompt", error) && NeedsMoreInput(error.Message))
				continue;

			vm.RunInModule(module, buffer, "prompt", options);
			buffer.clear();
			// Let short waits finish so the prompt feels responsive.
			for (int i = 0; i < 600 && vm.GetTaskCount() > 0; i++)
				vm.Update(1.0 / 60.0);
		}
		std::cout << std::endl;
		return 0;
	}

}

int main(int argc, char** argv)
{
	if (argc == 1)
		return RunPrompt();

	bool realtime = false;
	bool check = false;
	bool test = false;
	bool format = false;
	bool benchmark = false;
	bool settings = false;
	bool nameGiven = false;
	ProfileOptions profile;
	std::vector<std::string> files;
	bool lsp = false;
	std::filesystem::path apiFile;
	bool apiGiven = false;
	CheckOptions checkOptions;
	std::string file;
	for (int i = 1; i < argc; i++)
	{
		if (std::strcmp(argv[i], "--version") == 0)
		{
			std::cout << "ForgeScript " FORGESCRIPT_VERSION << std::endl;
			return 0;
		}
		if (std::strcmp(argv[i], "--help") == 0 || std::strcmp(argv[i], "-h") == 0)
		{
			PrintUsage();
			return 0;
		}
		if (std::strcmp(argv[i], "--realtime") == 0)
			realtime = true;
		else if (std::strcmp(argv[i], "--check") == 0)
			check = true;
		else if (std::strcmp(argv[i], "--test") == 0)
			test = true;
		else if (std::strcmp(argv[i], "--format") == 0)
			format = true;
		else if (std::strcmp(argv[i], "--benchmark") == 0)
			benchmark = true;
		else if (std::strcmp(argv[i], "--settings") == 0)
			settings = true;
		else if (std::strcmp(argv[i], "--profile") == 0)
			profile.On = true;
		else if (std::strcmp(argv[i], "--lines") == 0)
			profile.Lines = true;
		else if (std::strcmp(argv[i], "--output") == 0)
		{
			if (i + 1 >= argc)
			{
				std::cerr << "--output needs a file name after it, like: --output profile.txt" << std::endl;
				return 64;
			}
			profile.Output = argv[++i];
		}
		else if (std::strcmp(argv[i], "--lsp") == 0)
			lsp = true;
		else if (std::strcmp(argv[i], "--api") == 0)
		{
			if (i + 1 >= argc)
			{
				std::cerr << "--api needs the path of forgescript-api.json after it." << std::endl;
				return 64;
			}
			apiFile = argv[++i];
			apiGiven = true;
		}
		else if (std::strcmp(argv[i], "--json") == 0)
			checkOptions.Json = true;
		else if (std::strcmp(argv[i], "--stdin") == 0)
			checkOptions.FromStdin = true;
		else if (std::strcmp(argv[i], "--strict") == 0)
			checkOptions.Strict = true;
		else if (std::strcmp(argv[i], "--name") == 0)
		{
			if (i + 1 >= argc)
			{
				std::cerr << "--name needs the script's path after it, like: --name Scripts/player.forge" << std::endl;
				return 64;
			}
			file = argv[++i];
			nameGiven = true;
		}
		else if (std::strncmp(argv[i], "--", 2) == 0)
		{
			std::cerr << "Unknown option '" << argv[i] << "'." << std::endl;
			PrintUsage();
			return 64;
		}
		else
		{
			file = argv[i];
			files.push_back(argv[i]);
		}
	}

	if (settings)
	{
		if (check || test || format || benchmark || profile.On || profile.Lines || !profile.Output.empty() || lsp || realtime ||
			apiGiven || checkOptions.Json || checkOptions.FromStdin || checkOptions.Strict || nameGiven || files.size() != 1)
		{
			std::cerr << "--settings takes one script and nothing else, like: forgescript --settings player.forge" << std::endl;
			return 64;
		}
		return ListSettings(file);
	}
	if (profile.On || profile.Lines || !profile.Output.empty())
	{
		if (!profile.On || check || test || format || benchmark || lsp || apiGiven || checkOptions.FromStdin || checkOptions.Strict ||
			files.size() != 1 || (checkOptions.Json && profile.Lines))
		{
			std::cerr << "--profile takes one script, and --lines, --json and --output only go with --profile, like: "
				"forgescript --profile game.forge --lines (--json holds every line already)" << std::endl;
			return 64;
		}
		profile.Json = checkOptions.Json;
		return RunFile(file, realtime, profile);
	}
	if (benchmark)
	{
		if (check || test || format || lsp || realtime || apiGiven || checkOptions.Json || checkOptions.FromStdin || files.empty())
		{
			std::cerr << "--benchmark takes only the scripts to measure, like: forgescript --benchmark calls.forge lists.forge" << std::endl;
			return 64;
		}
		return RunBenchmarks(files);
	}

	if (format)
	{
		if (lsp || test || realtime || apiGiven || checkOptions.Json)
		{
			std::cerr << "--format works on its own, with --check or --stdin (and --name)." << std::endl;
			return 64;
		}
		if (file.empty() && !checkOptions.FromStdin)
		{
			PrintUsage();
			return 64;
		}
		return FormatFile(file, checkOptions.FromStdin, check);
	}
	if (lsp)
	{
		if (check || !file.empty())
		{
			std::cerr << "--lsp takes its scripts from the editor; use it without --check or a file name." << std::endl;
			return 64;
		}
		return RunLanguageServer(apiGiven ? apiFile : InstalledApi(argv[0]));
	}
	if (apiGiven && !check)
	{
		std::cerr << "--api works together with --lsp or --check." << std::endl;
		return 64;
	}
	checkOptions.ApiFile = apiGiven ? apiFile : InstalledApi(argv[0]);
	checkOptions.ApiGiven = apiGiven;
	if ((checkOptions.Json || checkOptions.FromStdin) && !check)
	{
		std::cerr << "--json and --stdin work together with --check." << std::endl;
		return 64;
	}
	if (checkOptions.Strict && (!check || format))
	{
		std::cerr << "--strict works together with --check, like: forgescript --check --strict game.forge" << std::endl;
		return 64;
	}
	if (test && (check || realtime))
	{
		std::cerr << "--test runs on its own: use it without --check or --realtime." << std::endl;
		return 64;
	}
	if (check)
	{
		checkOptions.FileName = file;
		if (file.empty() && !checkOptions.FromStdin)
		{
			PrintUsage();
			return 64;
		}
		return CheckScript(checkOptions);
	}
	if (file.empty())
	{
		PrintUsage();
		return 64;
	}
	if (test)
		return RunTests(file);
	return RunFile(file, realtime);
}
