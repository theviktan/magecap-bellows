#pragma once

#include <glm/glm.hpp>

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <utility>

namespace Bellows {

	// The painted cells of a TileMap: a tile number for each cell that has one. Cells are kept in rows
	// from the bottom (y, then x), so a saved scene lists them in the same order every time.
	class TileCells
	{
	public:
		// Cells run from -MaxCoordinate to MaxCoordinate on each axis.
		static constexpr int MaxCoordinate = 1'000'000;
		using Key = std::pair<int, int>;	// (y, x)

		TileCells();

		static bool IsInRange(glm::ivec2 cell);

		// The cell's tile, or -1 when it's empty or out of range.
		int Get(glm::ivec2 cell) const;
		// Puts 'tile' in the cell; a negative tile empties it. False when nothing changed (the same tile
		// already, or a cell out of range).
		bool Set(glm::ivec2 cell, int tile);
		bool Erase(glm::ivec2 cell) { return Set(cell, -1); }
		void Clear();

		size_t Count() const { return m_Cells.size(); }
		bool IsEmpty() const { return m_Cells.empty(); }
		// Row by row from the bottom; each element is ((y, x), tile).
		std::map<Key, int>::const_iterator begin() const { return m_Cells.begin(); }
		std::map<Key, int>::const_iterator end() const { return m_Cells.end(); }

		// Different after every change (and for every set of cells made), so what's built from the cells
		// (their tiles drawn, their collision shapes) knows when to build again.
		uint64_t GetVersion() const { return m_Version; }

		bool operator==(const TileCells& other) const { return m_Cells == other.m_Cells; }
	private:
		std::map<Key, int> m_Cells;
		uint64_t m_Version = 0;
	};

	// Something a component builds at run time and keeps (drawn vertices, say). A copy of the component
	// (the scene copied for play, a duplicate) starts without it and builds its own, so copies never
	// share it. 'T' may be incomplete where the component is declared.
	template<typename T>
	class ComponentCache
	{
	public:
		ComponentCache() = default;
		ComponentCache(const ComponentCache&) {}
		ComponentCache& operator=(const ComponentCache&) { m_Value.reset(); return *this; }
		ComponentCache(ComponentCache&&) noexcept = default;
		ComponentCache& operator=(ComponentCache&&) noexcept = default;

		T* Get() const { return m_Value.get(); }
		T& GetOrCreate()
		{
			if (!m_Value)
				m_Value = std::make_shared<T>();
			return *m_Value;
		}
	private:
		std::shared_ptr<T> m_Value;
	};

}
