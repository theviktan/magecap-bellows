#include <doctest/doctest.h>

#include "ConsoleSelection.h"

#include <vector>

using namespace Bellows;

TEST_CASE("Console lines are selected by click, Ctrl+click, Shift+click and drag, among those shown")
{
	const std::vector<uint64_t> shown = { 3, 4, 5, 7, 9, 10 };	// 6 and 8 are hidden by a filter
	ConsoleSelection selection;
	CHECK(selection.GetSelectedShown(shown).empty());

	selection.Click(4, false, false, shown);
	CHECK(selection.GetSelectedShown(shown) == std::vector<uint64_t> { 4 });
	selection.Click(9, false, true, shown);
	CHECK(selection.GetSelectedShown(shown) == std::vector<uint64_t> { 4, 5, 7, 9 });
	CHECK_FALSE(selection.IsSelected(8));
	// Shift+click again goes from the same start, either way.
	selection.Click(3, false, true, shown);
	CHECK(selection.GetSelectedShown(shown) == std::vector<uint64_t> { 3, 4 });

	selection.Click(10, true, false, shown);
	CHECK(selection.GetSelectedShown(shown) == std::vector<uint64_t> { 3, 4, 10 });
	selection.Click(4, true, false, shown);
	CHECK(selection.GetSelectedShown(shown) == std::vector<uint64_t> { 3, 10 });
	// Ctrl+Shift adds a range from the last Ctrl+click.
	selection.Click(7, true, true, shown);
	CHECK(selection.GetSelectedShown(shown) == std::vector<uint64_t> { 3, 4, 5, 7, 10 });

	// A plain click starts again; dragging selects from it to the line under the mouse, either way.
	selection.Click(5, false, false, shown);
	selection.DragTo(9, shown);
	CHECK(selection.GetSelectedShown(shown) == std::vector<uint64_t> { 5, 7, 9 });
	selection.DragTo(3, shown);
	CHECK(selection.GetSelectedShown(shown) == std::vector<uint64_t> { 3, 4, 5 });

	// A Ctrl+drag keeps what was selected before it.
	selection.Click(10, true, false, shown);
	selection.DragTo(9, shown);
	CHECK(selection.GetSelectedShown(shown) == std::vector<uint64_t> { 3, 4, 5, 9, 10 });

	// The selection outlives a filter: lines hidden now aren't copied but stay selected.
	const std::vector<uint64_t> filtered = { 4, 9 };
	CHECK(selection.GetSelectedShown(filtered) == std::vector<uint64_t> { 4, 9 });
	CHECK(selection.IsSelected(3));

	// A click on a line that isn't shown (gone since) does nothing.
	selection.Click(42, false, false, shown);
	CHECK(selection.GetSelectedShown(shown) == std::vector<uint64_t> { 3, 4, 5, 9, 10 });

	selection.SelectAll(shown);
	CHECK(selection.GetSelectedShown(shown) == shown);
	selection.Clear();
	CHECK(selection.GetSelectedShown(shown).empty());
	selection.DragTo(7, shown);	// No click first: nothing to drag from
	CHECK(selection.GetSelectedShown(shown).empty());
	selection.Click(7, false, true, shown);	// Shift with nothing selected yet selects the line
	CHECK(selection.GetSelectedShown(shown) == std::vector<uint64_t> { 7 });
}

TEST_CASE("Copied Console lines are one per line, commands after the prompt")
{
	CHECK(FormatConsoleCopy({}).empty());
	CHECK(FormatConsoleCopy({ { "1 + 1", true }, { "2", false } }) == ">>> 1 + 1\n2");
	CHECK(FormatConsoleCopy({ { "Traceback (most recent call last):", false }, { "  File \"<console>\", line 1", false } })
		== "Traceback (most recent call last):\n  File \"<console>\", line 1");
}
