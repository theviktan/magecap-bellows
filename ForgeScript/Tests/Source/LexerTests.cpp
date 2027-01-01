#include "TestFramework.h"

#include "ForgeScript/Compiler/Lexer.h"
#include "ForgeScript/Compiler/Phrase.h"

#include <algorithm>

using namespace ForgeScript;

namespace {

	std::vector<TokenType> Types(const std::string& source)
	{
		Lexer lexer(source);
		std::vector<TokenType> types;
		for (const Token& token : lexer.Tokenize())
			types.push_back(token.Type);
		return types;
	}

}

TEST_CASE("LexerKeywordsAndNames")
{
	std::vector<TokenType> types = Types("set health to 10");
	std::vector<TokenType> expected = { TokenType::Set, TokenType::Identifier, TokenType::To, TokenType::Number, TokenType::Newline, TokenType::Eof };
	CHECK(types == expected);
}

TEST_CASE("LexerNumbers")
{
	Lexer lexer("12 3.5 1_000 0xff 2e3");
	std::vector<Token> tokens = lexer.Tokenize();
	CHECK_EQ(tokens[0].Number, 12.0);
	CHECK_EQ(tokens[1].Number, 3.5);
	CHECK_EQ(tokens[2].Number, 1000.0);
	CHECK_EQ(tokens[3].Number, 255.0);
	CHECK_EQ(tokens[4].Number, 2000.0);
}

TEST_CASE("LexerTextAndInterpolation")
{
	Lexer lexer("\"Hi {name}!\"");
	std::vector<Token> tokens = lexer.Tokenize();
	CHECK(tokens[0].Type == TokenType::Interpolation);
	CHECK_EQ(tokens[0].Text, std::string("Hi "));
	CHECK(tokens[1].Type == TokenType::Identifier);
	CHECK(tokens[2].Type == TokenType::String);
	CHECK_EQ(tokens[2].Text, std::string("!"));
}

TEST_CASE("LexerPossessive")
{
	std::vector<TokenType> types = Types("player's health");
	CHECK(types[0] == TokenType::Identifier);
	CHECK(types[1] == TokenType::Possessive);
	CHECK(types[2] == TokenType::Identifier);
}

TEST_CASE("LexerNewlinesInsideBracketsAreIgnored")
{
	std::vector<TokenType> types = Types("[1,\n2,\n3]");
	CHECK_EQ(std::count(types.begin(), types.end(), TokenType::Newline), 1);
	CHECK(types[types.size() - 2] == TokenType::Newline);
}

TEST_CASE("LexerNewlinesInsideFunctionsInsideBrackets")
{
	// list.map(function(x) <newline> return x <newline> end)
	std::vector<TokenType> types = Types("f(function(x)\nsay x\nreturn {a:\n1}\nend)");
	CHECK_EQ(std::count(types.begin(), types.end(), TokenType::Newline), 4);
}

TEST_CASE("LexerCommentsAndErrors")
{
	std::vector<TokenType> types = Types("# a comment\n#[ block\ncomment ]# say 1");
	CHECK(types[0] == TokenType::Identifier);

	Lexer bad("'single quotes'");
	std::vector<Token> tokens = bad.Tokenize();
	CHECK(tokens[0].Type == TokenType::Error);
	CHECK_CONTAINS(tokens[0].Text, "double quotes");

	Lexer unterminated("\"no end");
	CHECK(unterminated.Tokenize()[0].Type == TokenType::Error);
}

TEST_CASE("LexerLineNumbers")
{
	Lexer lexer("a\n\nb");
	std::vector<Token> tokens = lexer.Tokenize();
	CHECK_EQ(tokens[0].Line, 1);
	CHECK_EQ(tokens[2].Line, 3);
}

TEST_CASE("PhrasePatterns")
{
	PhrasePattern pattern;
	std::string error;
	CHECK(ParsePhrasePattern("move (thing) toward (target) by (amount)", pattern, error));
	CHECK_EQ(pattern.MangledName(), std::string("move _ toward _ by _"));
	CHECK_EQ(pattern.SlotCount(), static_cast<size_t>(3));
	CHECK_EQ(pattern.SlotNames[1], std::string("target"));

	CHECK(!ParsePhrasePattern("(x) first", pattern, error));
	CHECK(!ParsePhrasePattern("move (a) (b)", pattern, error));
	CHECK(!ParsePhrasePattern("move (a", pattern, error));

	PhraseTable table;
	CHECK(ParsePhrasePattern("say (message)", pattern, error));
	CHECK(table.Add(pattern));
	CHECK(!table.Add(pattern));
	CHECK(table.IsHeadWord("say"));
	CHECK(!table.IsHeadWord("move"));
}

TEST_CASE("LexerInlineIfInsideBracketsHasNoEnd")
{
	// The 'if' picks a value, so the newline after the list item ends nothing and is skipped,
	// while a real 'if' block inside a function in brackets keeps its newlines.
	std::vector<TokenType> picked = Types("say [1 if yes otherwise 2,\n3]");
	CHECK(std::count(picked.begin(), picked.end(), TokenType::Newline) == 1);
	std::vector<TokenType> block = Types("say [function(x) if x then\nreturn 1\nend end]");
	CHECK(std::count(block.begin(), block.end(), TokenType::Newline) == 3);
}

TEST_CASE("LexerLongText")
{
	Lexer lexer("set a to \"\"\"\n\tone \"two\"\n\t  three\n\t\"\"\"\nsay a\n");
	std::vector<Token> tokens = lexer.Tokenize();
	REQUIRE(tokens.size() >= 6);
	CHECK(tokens[3].Type == TokenType::String);
	CHECK_EQ(tokens[3].Text, std::string("one \"two\"\n  three"));
	// Lines after the text are counted right.
	CHECK_EQ(std::string(tokens[5].Lexeme), std::string("say"));
	CHECK_EQ(tokens[5].Line, 5);

	// "{ }" inside long text splits it like other text, and the indentation goes from every part.
	Lexer parts("say \"\"\"\n    a {1} b\n    c {2}\n    \"\"\"\n");
	std::vector<Token> partTokens = parts.Tokenize();
	REQUIRE(partTokens.size() >= 6);
	CHECK(partTokens[1].Type == TokenType::Interpolation);
	CHECK_EQ(partTokens[1].Text, std::string("a "));
	CHECK(partTokens[3].Type == TokenType::Interpolation);
	CHECK_EQ(partTokens[3].Text, std::string(" b\nc "));
	CHECK(partTokens[5].Type == TokenType::String);
	CHECK_EQ(partTokens[5].Text, std::string(""));

	// Files saved with Windows line ends give the same text.
	Lexer windows("set a to \"\"\"\r\n\tone\r\n\ttwo\r\n\t\"\"\"\r\n");
	std::vector<Token> windowsTokens = windows.Tokenize();
	REQUIRE(windowsTokens.size() >= 4);
	CHECK_EQ(windowsTokens[3].Text, std::string("one\ntwo"));

	// A missing end is one clear mistake, not a cascade.
	Lexer open("say \"\"\"never closed\nsay 1\n");
	std::vector<Token> openTokens = open.Tokenize();
	REQUIRE(openTokens.size() >= 2);
	CHECK(openTokens[1].Type == TokenType::Error);
	CHECK_CONTAINS(openTokens[1].Text, "missing its closing \"\"\" quotes");
}

// 1.11.0 (Dec 16 2026): the words of an event's name are names, as the compiler's EventName reads them, so
// 'when path end' or 'trigger game end' closes no block in any tool that counts blocks from the tokens.
TEST_CASE("LexerEventNamesHoldPlainWords")
{
	using T = TokenType;
	CHECK(Types("when path end with who\n") == std::vector<T>{ T::When, T::Identifier, T::Identifier, T::With, T::Identifier, T::Newline, T::Eof });
	CHECK(Types("wait for game end\n") == std::vector<T>{ T::Wait, T::For, T::Identifier, T::Identifier, T::Newline, T::Eof });
	CHECK(Types("trigger repeat done\n") == std::vector<T>{ T::Trigger, T::Identifier, T::Identifier, T::Newline, T::Eof });
	CHECK(Types("tell planner if ready\n") == std::vector<T>{ T::Identifier, T::Identifier, T::Identifier, T::Identifier, T::Newline, T::Eof });
	CHECK(Types("reply end of day\n") == std::vector<T>{ T::Identifier, T::Identifier, T::Of, T::Identifier, T::Newline, T::Eof });
	CHECK(Types("when \"Exit\" is end\n") == std::vector<T>{ T::When, T::String, T::Is, T::Identifier, T::Newline, T::Eof });
	// The name stops at 'do', 'then', 'with' and 'by', so a one-line handler still has its own 'end'.
	CHECK(Types("when tick do say 1 end\n") == std::vector<T>{ T::When, T::Identifier, T::Do, T::Identifier, T::Number, T::End, T::Newline, T::Eof });
	// Elsewhere the words keep their meaning: 'when my' watches a field, and 'tell' or 'reply' not at a
	// statement's start is a name.
	CHECK(Types("if x then say 1 end\n") == std::vector<T>{ T::If, T::Identifier, T::Then, T::Identifier, T::Number, T::End, T::Newline, T::Eof });
	CHECK(Types("when my health changes\n")[1] == T::My);
	CHECK(Types("say reply end\n") == std::vector<T>{ T::Identifier, T::Identifier, T::End, T::Newline, T::Eof });
}

// 2.0.2 (Jan 1 2027): inside '( )' and '{ }' a keyword right before ':' is a name (a value's name in a
// call, or a map's key), so an 'end:' closes no block in any tool that counts blocks from the tokens.
TEST_CASE("LexerKeywordsBeforeAColonInBracketsAreNames")
{
	using T = TokenType;
	CHECK(Types("f(start: 1, end: 2)\n") == std::vector<T>{ T::Identifier, T::LeftParen, T::Identifier, T::Colon, T::Number, T::Comma,
		T::Identifier, T::Colon, T::Number, T::RightParen, T::Newline, T::Eof });
	CHECK(Types("set m to {if: 1}\n") == std::vector<T>{ T::Set, T::Identifier, T::To, T::LeftBrace, T::Identifier, T::Colon, T::Number,
		T::RightBrace, T::Newline, T::Eof });
	CHECK(Types("g([{to: 1}])\n")[4] == T::Identifier);
	// Without a ':' after them, or outside brackets, the words keep their meaning.
	CHECK(Types("f(not done, nothing)\n") == std::vector<T>{ T::Identifier, T::LeftParen, T::Not, T::Identifier, T::Comma, T::Nothing,
		T::RightParen, T::Newline, T::Eof });
	CHECK(Types("say [not done]\n")[2] == T::Not);
	// Only right after '(', '{' or ',': a Python-style 'else:' in a function value written in a call keeps its keyword.
	const std::vector<T> inCall = Types("f(function(x) if x then say 1 else: say 2 end)\n");
	CHECK(std::find(inCall.begin(), inCall.end(), T::Else) != inCall.end());
}
