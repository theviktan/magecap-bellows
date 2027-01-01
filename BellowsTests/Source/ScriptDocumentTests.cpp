#include <doctest/doctest.h>

#include "ScriptDocument.h"
#include "TestUtilities.h"

#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Core/FileSystem.h"
#include "Bellows/Scripting/ForgeScriptBindings.h"
#include "Bellows/Scripting/ScriptEngine.h"
#include "Bellows/Serialization/JsonUtils.h"

#include <ForgeScript/Compiler/Lexer.h>
#include <ForgeScript/VM/VM.h>

#include <algorithm>
#include <cctype>
#include <set>
#include <string>

using namespace Bellows;

namespace {

	bool s_SetupCalled = false;

	void RegisterTestPhrase(ForgeScript::VM& vm)
	{
		s_SetupCalled = true;
		vm.RegisterPhrase("spin (thing) by (amount)", [](ForgeScript::CallContext&) { return ForgeScript::Value(); });
	}

}

TEST_CASE("Script languages come from the file extension")
{
	CHECK(GetScriptLanguage("Scripts/Player.forge") == ScriptLanguage::ForgeScript);
	CHECK(GetScriptLanguage("Scripts/Player.FORGE") == ScriptLanguage::ForgeScript);
	CHECK(GetScriptLanguage("Scripts/player.py") == ScriptLanguage::Python);
	CHECK(GetScriptLanguage("Docs/Guide.md") == ScriptLanguage::None);
	CHECK(GetScriptLanguage("Scripts/forge") == ScriptLanguage::None);

	CHECK(std::string(GetScriptExtension(ScriptLanguage::ForgeScript)) == ".forge");
	CHECK(std::string(GetScriptExtension(ScriptLanguage::Python)) == ".py");
	CHECK(std::string(GetScriptLanguageName(ScriptLanguage::ForgeScript)) == "ForgeScript");

	// Both languages are script assets, so they get the script icon and can be dropped on entities.
	CHECK(AssetManager::GetAssetType("Scripts/Player.forge") == AssetType::Script);
	CHECK(AssetManager::GetAssetType("Scripts/Player.py") == AssetType::Script);
}

TEST_CASE("Script class names are valid identifiers")
{
	CHECK(MakeScriptClassName("player") == "Player");
	CHECK(MakeScriptClassName("main camera 2") == "MainCamera2");
	CHECK(MakeScriptClassName("enemy-spawner_v2") == "EnemySpawnerV2");
	CHECK(MakeScriptClassName("2d hud") == "Script2dHud");
	CHECK(MakeScriptClassName("") == "Script");
	CHECK(MakeScriptClassName("!!!") == "Script");
}

TEST_CASE("New script templates compile in both languages")
{
	for (ScriptTemplate scriptTemplate : { ScriptTemplate::Default, ScriptTemplate::Empty })
	{
		const std::string forge = MakeScriptSource(ScriptLanguage::ForgeScript, scriptTemplate, "Player");
		CHECK(forge.find("when update with delta") != std::string::npos);
		if (scriptTemplate == ScriptTemplate::Default)
			CHECK(forge.find("set speed to 2.0") != std::string::npos);	// A decimal, so the Inspector field takes 2.5
		CHECK(CheckScript(ScriptLanguage::ForgeScript, forge, "Player.forge").empty());

		const std::string python = MakeScriptSource(ScriptLanguage::Python, scriptTemplate, "my player");
		CHECK(python.find("class MyPlayer(bellows.Script):") != std::string::npos);
		CHECK(CheckScript(ScriptLanguage::Python, python, "my_player.py").empty());
	}

	const std::string forge = MakeScriptSource(ScriptLanguage::ForgeScript, ScriptTemplate::Default, "Player");
	CHECK(forge.find("say \"Player is ready\"") != std::string::npos);

	// Braces and quotes would turn the name into code inside a ForgeScript text.
	const std::string tricky = MakeScriptSource(ScriptLanguage::ForgeScript, ScriptTemplate::Default, "{boss} \"one\"");
	CHECK(tricky.find("say \"boss one is ready\"") != std::string::npos);
	CHECK(CheckScript(ScriptLanguage::ForgeScript, tricky, "Boss.forge").empty());

	CHECK(MakeScriptSource(ScriptLanguage::None, ScriptTemplate::Default, "Notes").empty());
}

TEST_CASE("The ForgeScript outline lists functions, events, kinds and phrases")
{
	const std::string source =
		"# Player\n"
		"set speed to 2  # when this is not an event\n"
		"\n"
		"when update with delta\n"
		"\tsay \"function in text\"\n"
		"end\n"
		"\n"
		"when key pressed with key and shift\n"
		"end\n"
		"\n"
		"when hit by damage\n"
		"end\n"
		"\n"
		"#[\n"
		"function hidden()\n"
		"]#\n"
		"function jump(height)\r\n"
		"\treturn height\r\n"
		"end\n"
		"\n"
		"kind Point\n"
		"\tfunction length()\n"
		"\t\treturn 1\n"
		"\tend\n"
		"end\n"
		"\n"
		"phrase heal (thing) by (amount)\n"
		"end\n";

	const std::vector<ScriptOutlineItem> outline = ParseScriptOutline(ScriptLanguage::ForgeScript, source);
	REQUIRE(outline.size() == 7);

	CHECK(outline[0].ItemKind == ScriptOutlineItem::Kind::Event);
	CHECK(outline[0].Name == "update");
	CHECK(outline[0].Line == 4);
	CHECK(outline[1].Name == "key pressed");
	CHECK(outline[2].Name == "hit");

	CHECK(outline[3].ItemKind == ScriptOutlineItem::Kind::Function);
	CHECK(outline[3].Name == "jump");
	CHECK(outline[3].Line == 17);
	CHECK(outline[3].Depth == 0);

	CHECK(outline[4].ItemKind == ScriptOutlineItem::Kind::Type);
	CHECK(outline[4].Name == "Point");
	CHECK(outline[5].Name == "length");
	CHECK(outline[5].Depth == 1);

	CHECK(outline[6].ItemKind == ScriptOutlineItem::Kind::Phrase);
	CHECK(outline[6].Name == "heal (thing) by (amount)");
}

TEST_CASE("The Python outline lists classes and functions")
{
	const std::string source =
		"import bellows\n"
		"\n"
		"class Player(bellows.Script):\n"
		"    def on_create(self):\n"
		"        pass\n"
		"\n"
		"    async def load(self):\n"
		"        pass\n"
		"\n"
		"def helper():\n"
		"    return 1\n";

	const std::vector<ScriptOutlineItem> outline = ParseScriptOutline(ScriptLanguage::Python, source);
	REQUIRE(outline.size() == 4);
	CHECK(outline[0].ItemKind == ScriptOutlineItem::Kind::Type);
	CHECK(outline[0].Name == "Player");
	CHECK(outline[0].Line == 3);
	CHECK(outline[1].Name == "on_create");
	CHECK(outline[1].Depth == 1);
	CHECK(outline[2].Name == "load");
	CHECK(outline[3].Name == "helper");
	CHECK(outline[3].Depth == 0);

	CHECK(ParseScriptOutline(ScriptLanguage::None, source).empty());
	CHECK(ParseScriptOutline(ScriptLanguage::ForgeScript, "").empty());
}

TEST_CASE("Script checks report the line and column of the first mistake")
{
	SUBCASE("ForgeScript")
	{
		const std::vector<ScriptDiagnostic> problems = CheckScript(ScriptLanguage::ForgeScript, "when update with delta\n\tset x to\nend\n", "Bad.forge");
		REQUIRE(problems.size() == 1);
		CHECK(problems[0].Line == 2);
		CHECK(problems[0].Column > 0);
		CHECK_FALSE(problems[0].Message.empty());
	}

	SUBCASE("Every ForgeScript mistake, sorted by line")
	{
		const std::vector<ScriptDiagnostic> problems = CheckScript(ScriptLanguage::ForgeScript,
			"when update with delta\n\tset x to\nend\n\nwhen created\n\tset y to\nend\n", "Two.forge");
		REQUIRE(problems.size() == 2);
		CHECK(problems[0].Line == 2);
		CHECK(problems[1].Line == 6);
	}

	SUBCASE("ForgeScript warnings, once a script has no mistakes")
	{
		const std::string source = "set max to 10\nsay max(3, 4)\n";
		const std::vector<ScriptDiagnostic> warnings = CheckScript(ScriptLanguage::ForgeScript, source, "Warn.forge");
		REQUIRE(warnings.size() == 1);
		CHECK(warnings[0].IsWarning);
		CHECK(warnings[0].Line == 1);
		CHECK(warnings[0].Message.find("max") != std::string::npos);
		CHECK_FALSE(HasScriptMistakes(warnings));
		CHECK(FormatScriptDiagnostic("Warn.forge", warnings[0]).find("Warn.forge:1:") == 0);
		CHECK(FormatScriptDiagnostic("Warn.forge", warnings[0]).find(": warning: ") != std::string::npos);
		CHECK(FormatScriptDiagnosticsJson("Warn.forge", source, warnings).find(R"("severity":"warning")") != std::string::npos);

		// With a mistake, only the mistake: a broken script isn't checked for warnings.
		const std::vector<ScriptDiagnostic> broken = CheckScript(ScriptLanguage::ForgeScript, source + "set y to\n", "Broken.forge");
		REQUIRE(broken.size() == 1);
		CHECK_FALSE(broken[0].IsWarning);
		CHECK(HasScriptMistakes(broken));
		CHECK(FormatScriptDiagnostic("Broken.forge", broken[0]).find("warning") == std::string::npos);
	}

	SUBCASE("Python")
	{
		const std::vector<ScriptDiagnostic> problems = CheckScript(ScriptLanguage::Python, "import bellows\n\ndef broken(:\n    pass\n", "bad.py");
		REQUIRE(problems.size() == 1);
		CHECK(problems[0].Line == 3);
		CHECK(problems[0].Column > 0);
		CHECK_FALSE(problems[0].Message.empty());
	}

	SUBCASE("Text files are not checked")
	{
		CHECK(CheckScript(ScriptLanguage::None, "def broken(:", "notes.md").empty());
	}
}

TEST_CASE("The ForgeScript check can learn the engine's phrases")
{
	const std::string source = "spin 1 by 3\n";
	SetForgeScriptCheckSetup(nullptr);
	CHECK_FALSE(CheckScript(ScriptLanguage::ForgeScript, source, "Spin.forge").empty());

	s_SetupCalled = false;
	SetForgeScriptCheckSetup(RegisterTestPhrase);
	CHECK(CheckScript(ScriptLanguage::ForgeScript, source, "Spin.forge").empty());
	CHECK(s_SetupCalled);

	SetForgeScriptCheckSetup(nullptr);
	CHECK_FALSE(CheckScript(ScriptLanguage::ForgeScript, source, "Spin.forge").empty());
}

TEST_CASE("The Markdown outline lists headings outside code blocks")
{
	const std::string source =
		"# ForgeScript Language Guide\n"
		"\n"
		"## 1. Your first script\r\n"
		"```forge\n"
		"# a comment, not a heading\n"
		"```\n"
		"### Waiting\n"
		"#hashtag is not a heading\n"
		"####### too deep\n";

	const std::vector<ScriptOutlineItem> outline = ParseMarkdownOutline(source);
	REQUIRE(outline.size() == 3);
	CHECK(outline[0].Name == "ForgeScript Language Guide");
	CHECK(outline[0].Depth == 0);
	CHECK(outline[0].ItemKind == ScriptOutlineItem::Kind::Heading);
	CHECK(outline[1].Name == "1. Your first script");
	CHECK(outline[1].Line == 3);
	CHECK(outline[1].Depth == 1);
	CHECK(outline[2].Name == "Waiting");
	CHECK(outline[2].Line == 7);
	CHECK(outline[2].Depth == 2);
}

TEST_CASE("Entity scripts using the engine API pass the Script Editor's check")
{
	SetForgeScriptCheckSetup(Scripting::RegisterForgeScriptApi);
	const std::string source =
		"set speed to 2\n"
		"\n"
		"when update with delta\n"
		"\tset box to create_entity(\"Box\")\n"
		"\tsay box.name\n"
		"end\n";
	CHECK(CheckScript(ScriptLanguage::ForgeScript, source, "Player.forge").empty());
	SetForgeScriptCheckSetup(nullptr);
}

TEST_CASE("Check results are formatted for tools like forgescript --check")
{
	ScriptDiagnostic diagnostic;
	diagnostic.Message = "Expected a value here, but the line ended.";
	diagnostic.Line = 2;
	diagnostic.Column = 8;
	CHECK(FormatScriptDiagnostic("Scripts/Bad.forge", diagnostic) == "Scripts/Bad.forge:2:8: Expected a value here, but the line ended.");

	const std::string source = "when created\r\n\tset x to\r\nend\n";
	const Json json = Json::parse(FormatScriptDiagnosticsJson("Scripts/Bad.forge", source, { diagnostic }));
	CHECK(json["file"] == "Scripts/Bad.forge");
	REQUIRE(json["diagnostics"].size() == 1);
	const Json& item = json["diagnostics"][0];
	CHECK(item["line"] == 2);
	CHECK(item["column"] == 8);
	CHECK(item["endColumn"] == 10);		// "\tset x to" is 9 characters; the line ending is not counted
	CHECK(item["severity"] == "error");
	CHECK(item["message"] == diagnostic.Message);

	const Json clean = Json::parse(FormatScriptDiagnosticsJson("Scripts/Good.forge", "say 1\n", {}));
	CHECK(clean["diagnostics"].empty());
}

TEST_CASE("A ForgeScript mistake that names its fix carries it, in the JSON as forgescript --check --json writes it")
{
	// A block without its 'end': the checker offers to add it.
	const std::string source = "when created\n\tsay \"hi\"\n";
	const std::vector<ScriptDiagnostic> diagnostics = CheckScript(ScriptLanguage::ForgeScript, source, "Scripts/Fix.forge");
	REQUIRE(diagnostics.size() == 1);
	REQUIRE(diagnostics[0].Fix);
	const ScriptFix& fix = *diagnostics[0].Fix;
	CHECK(fix.Title == "Add the missing 'end'");

	const Json json = Json::parse(FormatScriptDiagnosticsJson("Scripts/Fix.forge", source, diagnostics));
	REQUIRE(json["diagnostics"].size() == 1);
	const Json& item = json["diagnostics"][0]["fix"];
	CHECK(item["title"] == fix.Title);
	CHECK(item["line"] == fix.Line);
	CHECK(item["column"] == fix.Column);
	CHECK(item["endLine"] == fix.EndLine);
	CHECK(item["endColumn"] == fix.EndColumn);
	CHECK(item["newText"] == fix.NewText);

	// Made, the fix leaves a script with no mistakes.
	const std::string fixed = ApplyScriptFix(source, fix);
	INFO(fixed);
	CHECK_FALSE(HasScriptMistakes(CheckScript(ScriptLanguage::ForgeScript, fixed, "Scripts/Fix.forge")));

	// A mistake without one has no "fix".
	const std::vector<ScriptDiagnostic> plain = CheckScript(ScriptLanguage::ForgeScript, "when created\n\tset x to\nend\n", "Scripts/Plain.forge");
	REQUIRE_FALSE(plain.empty());
	CHECK_FALSE(plain[0].Fix);
	CHECK_FALSE(Json::parse(FormatScriptDiagnosticsJson("Scripts/Plain.forge", "x", plain))["diagnostics"][0].contains("fix"));

	// Edits past the end of a line or the file are held to them.
	ScriptFix far { "Append", 9, 9, 9, 9, "!" };
	CHECK(ApplyScriptFix("ab", far) == "ab!");
	ScriptFix replace { "Replace", 1, 2, 1, 3, "X" };
	CHECK(ApplyScriptFix("abc\ndef", replace) == "aXc\ndef");
}

TEST_CASE("The Script Editor's check reads scripts pulled in with use, from the asset folder")
{
	const std::filesystem::path assets = BellowsTests::GetTestOutputDirectory() / "CheckUse" / "Assets";
	REQUIRE(FileSystem::WriteTextFile(assets / "Scripts" / "Helpers.forge", "phrase spin (thing) by (amount)\n\treturn amount\nend\n"));
	AssetManager::SetAssetDirectory(assets);
	SetForgeScriptCheckSetup(SetUpEngineForgeScriptCheck);

	const std::string source = "use \"Scripts/Helpers\"\nspin 1 by 3\n";
	CHECK(CheckScript(ScriptLanguage::ForgeScript, source, "Main.forge").empty());

	// An edited helper is read again on the next check, not taken from a cache.
	REQUIRE(FileSystem::WriteTextFile(assets / "Scripts" / "Helpers.forge", "phrase turn (thing) by (amount)\n\treturn amount\nend\n"));
	CHECK_FALSE(CheckScript(ScriptLanguage::ForgeScript, source, "Main.forge").empty());

	const std::vector<ScriptDiagnostic> missing = CheckScript(ScriptLanguage::ForgeScript, "say 1\nuse \"Scripts/Missing\"\n", "Main.forge");
	REQUIRE(missing.size() == 1);
	CHECK(missing[0].Line == 2);

	SetForgeScriptCheckSetup(nullptr);
	AssetManager::SetAssetDirectory({});
}

TEST_CASE("The Inspector warns about a pause menu whose handlers wait")
{
	CHECK(FormatPauseWaitWarning({}).empty());
	const std::string one = FormatPauseWaitWarning({ { "\"Resume\" is clicked", 4 } });
	CHECK(one.find("'when \"Resume\" is clicked' (line 4) waits.") == 0);
	CHECK(one.find("turn on Run While Paused") != std::string::npos);
	CHECK(FormatPauseWaitWarning({ { "clicked", 2 }, { "cancelled", 9 } }).find("(line 2) and 1 other handler wait.") != std::string::npos);
	CHECK(FormatPauseWaitWarning({ { "clicked", 2 }, { "cancelled", 9 }, { "changed", 12 } }).find("and 2 other handlers wait.") != std::string::npos);

	// What the Inspector reads, for a real ForgeScript pause menu.
	const std::filesystem::path assets = BellowsTests::GetTestOutputDirectory() / "PauseWarning";
	REQUIRE(FileSystem::WriteTextFile(assets / "Scripts/Menu.forge",
		"when \"Quit\" is clicked\n\tquit()\nend\n\nwhen \"Resume\" is clicked\n\twait 0.2 seconds\n\tresume the game\nend\n"));
	AssetManager::SetAssetDirectory(assets);
	ScriptClassInfo info;
	REQUIRE(ScriptEngine::GetClassInfo("Scripts/Menu.forge", "", info));
	AssetManager::SetAssetDirectory({});
	REQUIRE(info.WaitingUIHandlers.size() == 1);
	CHECK(FormatPauseWaitWarning(info.WaitingUIHandlers).find("'when \"Resume\" is clicked' (line 5) waits.") == 0);
}

TEST_CASE("Enter indents ForgeScript: deeper after a block's first line, and 'end' and 'else' move out")
{
	auto next = [](std::string_view text) { return GetNewLineIndent(ScriptLanguage::ForgeScript, text).NextIndent; };
	auto line = [](std::string_view text) { return GetNewLineIndent(ScriptLanguage::ForgeScript, text).LineIndent; };

	// A block's first line: the new line goes one tab deeper.
	CHECK(next("when created") == "\t");
	CHECK(next("function check(a, b)") == "\t");
	CHECK(next("when created\n\tif health is below 10 then") == "\t\t");
	CHECK(next("when created\n\tfor each crate in crates") == "\t\t");
	CHECK(next("when updated\n\twhile timer is above 0") == "\t\t");
	// A line inside a block keeps its indent; so does a block opened and closed on one line.
	CHECK(next("when created\n\tsay \"Hello\"") == "\t");
	CHECK(next("when created\n\tif ready then say \"go\" end") == "\t");
	CHECK(next("set score to 0") == "");
	// A line of text with a block word inside quotes or a comment opens nothing.
	CHECK(next("say \"when created\"") == "");
	CHECK(next("set x to 1   # if this then that") == "");
	// A bracket left open on the line: the next line goes deeper, and its closing bracket comes back.
	CHECK(next("set items to [") == "\t");
	CHECK(line("set items to [\n\t\"rope\",\n\t]") == std::optional<std::string>(""));

	// 'end' typed one level too deep moves out to its block's line; the new line stays there.
	const ScriptNewLineIndent end = GetNewLineIndent(ScriptLanguage::ForgeScript, "when created\n\tsay \"Hi\"\n\tend");
	CHECK(end.LineIndent == std::optional<std::string>(""));
	CHECK(end.NextIndent == "");
	CHECK_FALSE(line("when created\n\tsay \"Hi\"\nend").has_value());

	// 'else', 'otherwise' and 'catch' move out to their block's line, and the new line goes in again.
	const ScriptNewLineIndent otherwise = GetNewLineIndent(ScriptLanguage::ForgeScript, "when created\n\tif ready then\n\t\tsay \"go\"\n\t\telse");
	CHECK(otherwise.LineIndent == std::optional<std::string>("\t"));
	CHECK(otherwise.NextIndent == "\t\t");
	CHECK(next("try\n\tfail \"no\"\ncatch problem") == "\t");
	// "else" ending its block on the same line goes back to the block's level.
	CHECK(next("if ready then\n\tsay 1\nelse say 2 end") == "");
	// An 'end' in an event's name is part of the name, as the compiler reads it (ForgeScript 1.11.0), so it
	// closes nothing.
	CHECK(next("when path end with who") == "\t");
	CHECK(next("when created\n\ttrigger game end") == "\t");
}

TEST_CASE("Enter indents Python: deeper after ':', one level out after return")
{
	auto next = [](std::string_view text) { return GetNewLineIndent(ScriptLanguage::Python, text).NextIndent; };
	CHECK(next("class Spinner(bellows.Script):") == "    ");
	CHECK(next("class Spinner(bellows.Script):\n    def on_update(self, delta: float) -> None:") == "        ");
	CHECK(next("        if self.speed > 0:   # spinning") == "            ");
	CHECK(next("        self.angle += 1") == "        ");
	CHECK(next("        print(\"time: 3\")") == "        ");
	CHECK(next("        print(\"#done:\")") == "        ");
	CHECK(next("        values = [") == "            ");
	CHECK(next("            return self.angle") == "        ");
	CHECK(next("        pass") == "    ");
	CHECK(next("x = 1") == "");
	CHECK_FALSE(GetNewLineIndent(ScriptLanguage::Python, "    else:").LineIndent.has_value());
}

TEST_CASE("Enter keeps the indent in other text files")
{
	const ScriptNewLineIndent notes = GetNewLineIndent(ScriptLanguage::None, "# Notes\n  - first:");
	CHECK(notes.NextIndent == "  ");
	CHECK_FALSE(notes.LineIndent.has_value());
}

TEST_CASE("Typing a closing bracket or quote steps over the one already there only when it isn't needed")
{
	// "def f(self|)": the ')' after the cursor is the editor's; typing ')' steps over it.
	CHECK(ShouldTypeOver(U"def f(self)", 10, U')'));
	// "print(foo(|)": 'foo(' still needs its own ')'.
	CHECK_FALSE(ShouldTypeOver(U"print(foo()", 10, U')'));
	CHECK(ShouldTypeOver(U"print(foo())", 11, U')'));
	CHECK(ShouldTypeOver(U"set items to [1, 2]", 18, U']'));
	CHECK(ShouldTypeOver(U"say \"hi\"", 7, U'"'));
	// An odd quote count means the one after the cursor starts text of its own.
	CHECK_FALSE(ShouldTypeOver(U"say \"hi\" + \"", 7, U'"'));
	// Nothing to step over: a different character, the end of the line, or a letter.
	CHECK_FALSE(ShouldTypeOver(U"f(x)", 2, U')'));
	CHECK_FALSE(ShouldTypeOver(U"f(x)", 4, U')'));
	CHECK_FALSE(ShouldTypeOver(U"abc", 1, U'b'));
}

// The Contracts' "Script Editor highlight lists" row: the lists follow ForgeScript's lexer. Every word it
// reserves is colored, in one color only, so a keyword added to the language can't go uncolored.
TEST_CASE("The Script Editor colors every ForgeScript keyword, each in one color")
{
	const ScriptHighlightWords& words = GetForgeScriptHighlightWords();
	auto countIn = [](std::span<const char* const> list, const std::string& word)
	{
		return std::count_if(list.begin(), list.end(), [&word](const char* w) { return word == w; });
	};

	const std::vector<std::string> keywords = ForgeScript::Lexer::GetKeywords();
	REQUIRE_FALSE(keywords.empty());
	for (const std::string& keyword : keywords)
	{
		INFO("ForgeScript keyword: " << keyword);
		CHECK(countIn(words.Keywords, keyword) + countIn(words.Declarations, keyword) + countIn(words.Identifiers, keyword) == 1);
	}

	// Worker scripts' words aren't reserved by the lexer, but they're colored as keywords, as VS Code colors them.
	for (const char* word : { "tell", "reply", "says", "worker" })
	{
		INFO("Worker word: " << std::string(word));
		CHECK(countIn(words.Keywords, word) == 1);
	}

	// No word is in a list twice or in two lists, the lexer's or not.
	std::set<std::string> seen;
	for (std::span<const char* const> list : { words.Keywords, words.Declarations, words.Identifiers })
		for (const char* word : list)
		{
			INFO("Highlight word: " << std::string(word));
			CHECK(seen.insert(word).second);
		}
}

namespace {

	// The value names of one line, found the way the Script Editor's highlighter walks it: a token at a
	// time, skipping spaces, text and comments, giving ForgeScriptValueNameAt each token's start.
	std::vector<std::pair<size_t, size_t>> ValueNamesOf(std::string_view line)
	{
		std::vector<std::pair<size_t, size_t>> names;
		bool afterOpen = false;
		size_t i = 0;
		while (i < line.size())
		{
			const char c = line[i];
			if (c == ' ' || c == '\t')
			{
				i++;
			}
			else if (line.substr(i, 2) == "#[")
			{
				const size_t close = line.find("]#", i + 2);
				i = close == std::string_view::npos ? line.size() : close + 2;
			}
			else if (c == '#')
			{
				break;
			}
			else if (c == '"')
			{
				for (i++; i < line.size() && line[i] != '"'; i++)
				{
					if (line[i] == '\\')
						i++;
				}
				i++;
			}
			else if (const size_t length = ForgeScriptValueNameAt(line.substr(i), afterOpen); length > 0)
			{
				names.emplace_back(i, length);
				i += length;
			}
			else
			{
				// The highlighter takes a whole word, or one character.
				size_t next = i + 1;
				if (std::isalpha(static_cast<unsigned char>(c)) || c == '_')
				{
					while (next < line.size() && (std::isalnum(static_cast<unsigned char>(line[next])) || line[next] == '_'))
						next++;
				}
				i = next;
			}
		}
		return names;
	}

}

TEST_CASE("The Script Editor colors a value's name in a call as a name, even a ForgeScript word")
{
	// ForgeScript 2.0.2: 'parent', 'to', 'start' and 'end' name values (create_entity("Sword", parent: self)).
	using Names = std::vector<std::pair<size_t, size_t>>;
	CHECK(ValueNamesOf("set sword to create_entity(\"Sword\", parent: self)") == Names { { 36, 6 } });
	CHECK(ValueNamesOf("set r to find_path(start: a, end: b)") == Names { { 19, 5 }, { 29, 3 } });
	CHECK(ValueNamesOf("set m to {if: 1, to : 2}") == Names { { 10, 2 }, { 17, 2 } });
	CHECK(ValueNamesOf("attack(goblin, crit: 5)") == Names { { 15, 4 } });
	// Elsewhere the words keep their color: not after '(', '{' or ',', in text, in a comment, or without ':'.
	CHECK(ValueNamesOf("set x to 1 if ready otherwise 2").empty());
	CHECK(ValueNamesOf("say \"(to: x)\"").empty());
	CHECK(ValueNamesOf("say 1  # f(to: x)").empty());
	CHECK(ValueNamesOf("f(#[ a note ]# to: x)") == Names { { 15, 2 } });
	CHECK(ValueNamesOf("f(to, end)").empty());
	CHECK(ValueNamesOf("f(function(x) if x then say 1 else: say 2 end)").empty());

	// The token-by-token form the highlighter calls.
	bool afterOpen = false;
	CHECK(ForgeScriptValueNameAt("(", afterOpen) == 0);
	CHECK(afterOpen);
	CHECK(ForgeScriptValueNameAt("end: b)", afterOpen) == 3);
	CHECK_FALSE(afterOpen);
	CHECK(ForgeScriptValueNameAt("end: b)", afterOpen) == 0);
}

