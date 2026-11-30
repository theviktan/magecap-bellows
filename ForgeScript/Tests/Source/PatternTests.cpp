#include "TestFramework.h"

#include "ForgeScript/Core/Pattern.h"

#include <string>

// The text-pattern matcher on its own, for what scripts can't easily see: byte offsets, the step
// budget, and texts long enough to overflow a recursive matcher's stack.

namespace {

	ForgeScript::Pattern::Compiled Read(const std::string& pattern)
	{
		ForgeScript::Pattern::Compiled compiled;
		std::string error;
		REQUIRE_MESSAGE(ForgeScript::Pattern::Compile(pattern, compiled, error), error);
		return compiled;
	}

}

TEST_CASE("PatternsJoinPlainTextAndReadEveryPiece")
{
	using namespace ForgeScript::Pattern;
	const Compiled pattern = Read("a<<b <number as n><one of x or yy><maybe s>c");
	REQUIRE(pattern.Pieces.size() == 5);
	CHECK(pattern.Pieces[0].Kind == PieceKind::Literal);
	CHECK(pattern.Pieces[0].Text == "a<b ");
	CHECK(pattern.Pieces[1].Kind == PieceKind::Number);
	CHECK(pattern.Pieces[1].Name == "n");
	CHECK(pattern.Pieces[2].Kind == PieceKind::OneOf);
	CHECK(pattern.Pieces[2].Choices == std::vector<std::string>{ "yy", "x" });
	CHECK(pattern.Pieces[3].Kind == PieceKind::Maybe);
	CHECK(pattern.Pieces[3].Text == "s");
	CHECK(pattern.Pieces[4].Text == "c");
}

TEST_CASE("PatternFitsGiveByteOffsetsOnUtf8Text")
{
	using namespace ForgeScript::Pattern;
	const Compiled pattern = Read("<letters as name> <number as n>");
	Budget budget;
	Fit fit;
	REQUIRE(Search(pattern, "»» Zoë 12", 0, budget, fit) == Outcome::Fits);
	// "»" is two bytes, so the fit starts at byte 5 ("»» " is 5 bytes), and "Zoë" is 4 bytes.
	CHECK(fit.Start == 5);
	CHECK(fit.Pieces[0] == std::pair<size_t, size_t>(5, 9));
	CHECK(fit.Pieces[2] == std::pair<size_t, size_t>(10, 12));
	CHECK(fit.End == 12);
}

TEST_CASE("PatternsOnVeryLongTextNeitherOverflowNorFreeze")
{
	using namespace ForgeScript::Pattern;
	std::string text(1'000'000, 'a');
	text += 'z';

	// A recursive matcher would go a million calls deep on these; this one stays flat.
	Budget budget;
	Fit fit;
	CHECK(MatchWhole(Read("<any>z"), text, budget, fit) == Outcome::Fits);
	budget = {};
	CHECK(MatchWhole(Read("<word>"), text, budget, fit) == Outcome::Fits);
	CHECK(fit.End == text.size());

	// Three <any> pieces with no fit would take about 10^17 steps; the budget stops them.
	budget = {};
	CHECK(MatchWhole(Read("<any><any><any>b"), text, budget, fit) == Outcome::TooLong);
	CHECK(budget.Steps > budget.Limit);
	CHECK(budget.Limit == 10'000'000);
}
