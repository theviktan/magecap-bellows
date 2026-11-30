#include "bwpch.h"
#include "Bellows/Scene/TileCells.h"

#include <atomic>

namespace Bellows {

	namespace {

		uint64_t NextVersion()
		{
			static std::atomic<uint64_t> s_Counter = 0;
			return ++s_Counter;
		}

	}

	TileCells::TileCells()
		: m_Version(NextVersion())
	{
	}

	bool TileCells::IsInRange(glm::ivec2 cell)
	{
		return cell.x >= -MaxCoordinate && cell.x <= MaxCoordinate && cell.y >= -MaxCoordinate && cell.y <= MaxCoordinate;
	}

	int TileCells::Get(glm::ivec2 cell) const
	{
		auto it = m_Cells.find({ cell.y, cell.x });
		return it != m_Cells.end() ? it->second : -1;
	}

	bool TileCells::Set(glm::ivec2 cell, int tile)
	{
		if (!IsInRange(cell))
			return false;
		const Key key { cell.y, cell.x };
		if (tile < 0)
		{
			if (m_Cells.erase(key) == 0)
				return false;
		}
		else
		{
			auto [it, added] = m_Cells.try_emplace(key, tile);
			if (!added)
			{
				if (it->second == tile)
					return false;
				it->second = tile;
			}
		}
		m_Version = NextVersion();
		return true;
	}

	void TileCells::Clear()
	{
		if (m_Cells.empty())
			return;
		m_Cells.clear();
		m_Version = NextVersion();
	}

}
