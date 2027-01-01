#pragma once

#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ForgeScript { class VM; }

namespace Bellows {

	struct ScriptHandlerInfo;

	// Editor-side knowledge about script files: languages, templates, outlines and syntax checks.
	// Kept free of UI code so it can be unit-tested.

	enum class ScriptLanguage
	{
		None = 0,
		ForgeScript,
		Python
	};

	enum class ScriptTemplate
	{
		Default = 0,	// A ready-to-edit script with the common events
		Empty			// The smallest script that still attaches to an entity
	};

	// The language of a file, from its extension (.forge or .py). None for anything else.
	ScriptLanguage GetScriptLanguage(const std::filesystem::path& path);
	const char* GetScriptLanguageName(ScriptLanguage language);
	// ".forge" or ".py" (empty for None).
	const char* GetScriptExtension(ScriptLanguage language);

	// "my player 2" -> "MyPlayer2". Never empty and never starts with a digit.
	std::string MakeScriptClassName(std::string_view name);

	// The text of a new script. 'name' is the script's display name (usually the file stem).
	std::string MakeScriptSource(ScriptLanguage language, ScriptTemplate scriptTemplate, std::string_view name);

	// One navigable definition in a script, shown in the Script Editor's outline.
	struct ScriptOutlineItem
	{
		enum class Kind
		{
			Function = 0,	// ForgeScript "function", Python "def"
			Event,			// ForgeScript "when ..."
			Type,			// ForgeScript "kind", Python "class"
			Phrase,			// ForgeScript "phrase ..."
			Heading			// Markdown "# ..." in guides
		};

		Kind ItemKind = Kind::Function;
		std::string Name;
		size_t Line = 0;		// 1-based
		int Depth = 0;			// Indentation level: methods inside a kind or class are 1
	};

	std::vector<ScriptOutlineItem> ParseScriptOutline(ScriptLanguage language, std::string_view source);
	// The headings of a Markdown document (the guides opened from the Help menu). Depth is the level minus one.
	std::vector<ScriptOutlineItem> ParseMarkdownOutline(std::string_view source);

	// The words the Script Editor colors in ForgeScript. Every word ForgeScript's lexer reserves is in exactly
	// one of the three lists (a test checks it against Lexer::GetKeywords), so a new keyword is colored from
	// the start.
	struct ScriptHighlightWords
	{
		std::span<const char* const> Keywords;		// Words that control the flow of a program or start a statement
		std::span<const char* const> Declarations;	// Words that define something: shown in the declaration color
		std::span<const char* const> Identifiers;	// Built-in values and functions
	};
	const ScriptHighlightWords& GetForgeScriptHighlightWords();

	// A value's name in a call or a map's key, such as 'parent' in create_entity("Sword", parent: self), is a
	// name even when it's a ForgeScript word (ForgeScript 2.0.2), so the Script Editor colors it as one. The
	// editor's highlighter looks at one token at a time, left to right, skipping spaces, text and comments:
	// give this each token's start, the rest of its line from there (only ASCII matters), and 'afterOpen'
	// (false at each line's start, kept between calls). It gives the length of a value's name starting there,
	// or 0: a word right after '(', '{' or ',' and before ':'.
	size_t ForgeScriptValueNameAt(std::string_view rest, bool& afterOpen);

	// How Enter indents in the Script Editor, like Godot's editor. 'textBeforeCursor' is the script up to
	// the cursor, so its last line is the one Enter ends.
	struct ScriptNewLineIndent
	{
		std::optional<std::string> LineIndent;	// A new indent for the line Enter ends ('end' or 'else' moved out)
		std::string NextIndent;					// The new line's indent
	};
	// ForgeScript: one tab deeper after a line that opens a block (when, function, if ... then, for each,
	// else ...) or a bracket, by the compiler's own rule; a line starting with 'end', 'else', 'otherwise',
	// 'catch', 'finally', a match's 'is' or a closing bracket is moved to the level of the line that opened
	// its block. Python: four spaces deeper after a line ending with ':' or an opening bracket, and one
	// level out after return, pass, break, continue and raise. Otherwise the new line keeps the indent.
	ScriptNewLineIndent GetNewLineIndent(ScriptLanguage language, std::string_view textBeforeCursor);
	// Whether typing 'typed' (a closing bracket or a quote) at 'column' of 'line' steps over the same character
	// already after the cursor instead of adding one, as editors do for the closer they put in when its
	// opener was typed. Only when another would leave the line with more closers than openers (or an odd
	// number of that quote), so "print(foo(|)" plus ')' still adds the one 'foo(' needs.
	bool ShouldTypeOver(std::u32string_view line, size_t column, char32_t typed);

	// A change a diagnostic's message names exactly, for a quick-fix button: replace Line:Column up to
	// EndLine:EndColumn (1-based bytes, the end not included; equal ends insert) with NewText.
	struct ScriptFix
	{
		std::string Title;		// "Change 'helth' to 'health'"
		size_t Line = 0;
		size_t Column = 0;
		size_t EndLine = 0;
		size_t EndColumn = 0;
		std::string NewText;
	};

	// A mistake found without running the script, or a warning: something allowed but probably not
	// meant, which never stops the script.
	struct ScriptDiagnostic
	{
		std::string Message;
		size_t Line = 0;		// 1-based; 0 when unknown
		size_t Column = 0;		// 1-based; 0 when unknown
		bool IsWarning = false;
		std::optional<ScriptFix> Fix;	// ForgeScript only, and only for a mistake in the checked script itself
	};
	// The source with a fix made.
	std::string ApplyScriptFix(std::string_view source, const ScriptFix& fix);
	bool HasScriptMistakes(const std::vector<ScriptDiagnostic>& diagnostics);

	// "Scripts/Player.forge:12:5: message", or "...:5: warning: message", the format of
	// `forgescript --check` (tools parse it).
	std::string FormatScriptDiagnostic(const std::string& fileName, const ScriptDiagnostic& diagnostic);
	// The same mistakes as JSON for editors and tools, the shape of `forgescript --check --json`:
	// { "file": ..., "diagnostics": [ { "line", "column", "endColumn", "severity", "message", "fix"? } ] }.
	// endColumn is one past the last character of the line, since the checker reports where a mistake starts;
	// severity is "error" or "warning". "fix" is { "title", "line", "column", "endLine", "endColumn",
	// "newText" }, as ScriptFix.
	std::string FormatScriptDiagnosticsJson(const std::string& fileName, std::string_view source, const std::vector<ScriptDiagnostic>& diagnostics);

	// Compiles the script without running it and reports its mistakes: every one ForgeScript can find
	// (sorted by line, including 'use' scripts that cannot be found), or Python's first. A ForgeScript
	// script without mistakes gets its warnings instead, as `forgescript --check` does.
	// Python needs the script engine to be initialized; without it Python scripts are not checked.
	std::vector<ScriptDiagnostic> CheckScript(ScriptLanguage language, std::string_view source, const std::string& fileName);

	// Called on the virtual machine used for checking ForgeScript, so it knows the engine's
	// functions and phrases. Set by whoever registers the engine API (by default: nothing extra).
	using ForgeScriptCheckSetup = void(*)(ForgeScript::VM& vm);
	void SetForgeScriptCheckSetup(ForgeScriptCheckSetup setup);

	// The Inspector's warning on a script not marked Run While Paused whose UI event handlers wait
	// (ScriptClassInfo::WaitingUIHandlers): those waits hold while the game is paused, which a pause
	// menu doesn't want. Empty when there are none.
	std::string FormatPauseWaitWarning(const std::vector<ScriptHandlerInfo>& handlers);

	// The setup the editor and `BellowsEditor --check-script` use: the engine API, and 'use' scripts
	// read from the project's asset folder (AssetManager's), exactly like the game does.
	void SetUpEngineForgeScriptCheck(ForgeScript::VM& vm);

}
