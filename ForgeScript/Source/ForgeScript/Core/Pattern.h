#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Text patterns (ForgeScript 1.9.0): plain text that matches itself, with pieces in < > such as
// <number as amount>. This is the matcher behind text.matches, parts, find_pattern, find_all,
// replace_pattern and split_pattern. It knows nothing about the VM: it works on UTF-8 text and gives
// back byte offsets.
namespace ForgeScript::Pattern {

	enum class PieceKind
	{
		Literal,     // Text that must be there exactly.
		Number,      // 12, -3, 4.5
		WholeNumber, // 12, -3
		Digits,      // 0 to 9, one or more
		Word,        // letters, digits and _, one or more
		Letters,     // letters, one or more (any character past ASCII counts as a letter)
		Space,       // spaces and tabs, one or more
		Any,         // any text, as little as fits, maybe none
		OneOf,       // one of Choices, the longest that fits first
		Maybe        // Text, or nothing
	};

	struct Piece
	{
		PieceKind Kind = PieceKind::Literal;
		std::string Text;                 // Literal and Maybe
		std::vector<std::string> Choices; // OneOf, longest first
		std::string Name;                 // Empty when the piece isn't named
	};

	struct Compiled
	{
		std::vector<Piece> Pieces;
	};

	// Reads a pattern. False with a message for the person writing it when the pattern is wrong.
	bool Compile(std::string_view pattern, Compiled& outPattern, std::string& outError);

	// Where a fit is, and where each piece of it is (one entry per piece, byte offsets into the text).
	struct Fit
	{
		size_t Start = 0;
		size_t End = 0;
		std::vector<std::pair<size_t, size_t>> Pieces;
	};

	enum class Outcome
	{
		Fits,
		NoFit,
		TooLong // The step budget ran out: the pattern would take too long on this text.
	};

	// Shared by every match of one script call, so one call can't run for ever.
	struct Budget
	{
		size_t Steps = 0;
		size_t Limit = 10'000'000;
	};

	// Does the whole of text fit? An empty text can fit (for example "<maybe s>").
	Outcome MatchWhole(const Compiled& pattern, std::string_view text, Budget& budget, Fit& outFit);

	// The first fit of at least one character that starts at byte 'from' or later.
	Outcome Search(const Compiled& pattern, std::string_view text, size_t from, Budget& budget, Fit& outFit);

	// The list of pieces, for error messages.
	const char* PieceList();

}
