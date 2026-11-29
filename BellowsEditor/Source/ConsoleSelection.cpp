#include "ConsoleSelection.h"

#include <algorithm>

namespace Bellows {

	std::vector<uint64_t> ConsoleSelection::Range(uint64_t id, const std::vector<uint64_t>& shown) const
	{
		const auto to = std::find(shown.begin(), shown.end(), id);
		const auto from = m_HasAnchor ? std::find(shown.begin(), shown.end(), m_Anchor) : shown.end();
		if (to == shown.end())
			return {};
		if (from == shown.end())
			return { id };
		const auto [first, last] = std::minmax(from, to);
		return std::vector<uint64_t>(first, last + 1);
	}

	void ConsoleSelection::Click(uint64_t id, bool ctrl, bool shift, const std::vector<uint64_t>& shown)
	{
		if (std::find(shown.begin(), shown.end(), id) == shown.end())
			return;

		if (shift)
		{
			const std::vector<uint64_t> range = Range(id, shown);
			if (!ctrl)
				m_Selected.clear();
			m_Selected.insert(range.begin(), range.end());
			if (!m_HasAnchor)
			{
				m_Anchor = id;
				m_HasAnchor = true;
			}
			// A drag from here goes on from the same start.
			m_DragBase = ctrl ? m_Selected : std::unordered_set<uint64_t>();
			return;
		}

		if (ctrl)
		{
			m_DragBase = m_Selected;
			m_DragBase.erase(id);
			if (!m_Selected.erase(id))
				m_Selected.insert(id);
		}
		else
		{
			m_DragBase.clear();
			m_Selected = { id };
		}
		m_Anchor = id;
		m_HasAnchor = true;
	}

	void ConsoleSelection::DragTo(uint64_t id, const std::vector<uint64_t>& shown)
	{
		if (!m_HasAnchor)
			return;
		const std::vector<uint64_t> range = Range(id, shown);
		if (range.empty())
			return;
		m_Selected = m_DragBase;
		m_Selected.insert(range.begin(), range.end());
	}

	void ConsoleSelection::SelectAll(const std::vector<uint64_t>& shown)
	{
		m_Selected = std::unordered_set<uint64_t>(shown.begin(), shown.end());
		m_DragBase.clear();
		m_HasAnchor = !shown.empty();
		m_Anchor = shown.empty() ? 0 : shown.front();
	}

	void ConsoleSelection::Clear()
	{
		m_Selected.clear();
		m_DragBase.clear();
		m_HasAnchor = false;
		m_Anchor = 0;
	}

	std::vector<uint64_t> ConsoleSelection::GetSelectedShown(const std::vector<uint64_t>& shown) const
	{
		std::vector<uint64_t> selected;
		for (uint64_t id : shown)
		{
			if (m_Selected.contains(id))
				selected.push_back(id);
		}
		return selected;
	}

	std::string FormatConsoleCopy(const std::vector<ConsoleCopyLine>& lines)
	{
		std::string text;
		for (size_t i = 0; i < lines.size(); i++)
		{
			if (i > 0)
				text += '\n';
			if (lines[i].IsCommand)
				text += ">>> ";
			text += lines[i].Text;
		}
		return text;
	}

}
