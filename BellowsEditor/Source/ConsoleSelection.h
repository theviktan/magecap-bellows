#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace Bellows {

	// Which Console lines are selected, kept by each line's ID. IDs only grow, so a selection holds
	// while new lines arrive, the filter changes or the oldest lines are dropped. 'shown' is always
	// the IDs of the lines on screen, in order: ranges run over those, so a hidden line isn't caught
	// in one.
	class ConsoleSelection
	{
	public:
		// A click on a line: alone it selects just that line and starts a range there; with Ctrl it
		// adds or removes the line; with Shift it selects the lines from the range's start to it (with
		// Ctrl+Shift, adding them to what's selected).
		void Click(uint64_t id, bool ctrl, bool shift, const std::vector<uint64_t>& shown);
		// Dragging, the button still down since the click, over a line: the lines from the clicked one
		// to it, added to what was selected before a Ctrl+click.
		void DragTo(uint64_t id, const std::vector<uint64_t>& shown);
		void SelectAll(const std::vector<uint64_t>& shown);
		void Clear();

		bool IsSelected(uint64_t id) const { return m_Selected.contains(id); }
		// The selected lines among those shown, in order.
		std::vector<uint64_t> GetSelectedShown(const std::vector<uint64_t>& shown) const;
	private:
		// The lines from the anchor to 'id' among those shown, or just 'id' without an anchor shown.
		std::vector<uint64_t> Range(uint64_t id, const std::vector<uint64_t>& shown) const;
	private:
		std::unordered_set<uint64_t> m_Selected;
		std::unordered_set<uint64_t> m_DragBase;	// What a drag adds its range to
		uint64_t m_Anchor = 0;
		bool m_HasAnchor = false;
	};

	// Lines for the clipboard, one per line, a command line after the prompt's ">>> " as it was typed.
	struct ConsoleCopyLine
	{
		std::string_view Text;
		bool IsCommand = false;
	};
	std::string FormatConsoleCopy(const std::vector<ConsoleCopyLine>& lines);

}
