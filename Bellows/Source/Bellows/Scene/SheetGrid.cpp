#include "bwpch.h"
#include "Bellows/Scene/SheetGrid.h"

#include <algorithm>
#include <cstdint>

namespace Bellows {

	SheetGrid SheetGrid::Clamped() const
	{
		SheetGrid grid;
		grid.CellSize = glm::clamp(CellSize, glm::ivec2(1), glm::ivec2(MaxCellSize));
		grid.Margin = glm::clamp(Margin, glm::ivec2(0), glm::ivec2(MaxGap));
		grid.Spacing = glm::clamp(Spacing, glm::ivec2(0), glm::ivec2(MaxGap));
		return grid;
	}

	glm::ivec2 SheetGrid::GetGrid(glm::ivec2 imageSize) const
	{
		// n cells take n * size + (n - 1) * spacing pixels between the margins.
		const SheetGrid grid = Clamped();
		const glm::ivec2 inside = imageSize - 2 * grid.Margin + grid.Spacing;
		const glm::ivec2 step = grid.CellSize + grid.Spacing;
		if (inside.x < step.x || inside.y < step.y)
			return glm::ivec2(0);
		return inside / step;
	}

	int SheetGrid::GetCellCount(glm::ivec2 imageSize, int maxCells) const
	{
		const glm::ivec2 grid = GetGrid(imageSize);
		return static_cast<int>(std::clamp<int64_t>(static_cast<int64_t>(grid.x) * grid.y, 0, std::max(maxCells, 0)));
	}

	std::optional<glm::ivec4> SheetGrid::GetCellRect(int cell, glm::ivec2 imageSize, int maxCells) const
	{
		if (cell < 0 || cell >= GetCellCount(imageSize, maxCells))
			return std::nullopt;
		const SheetGrid grid = Clamped();
		const int columns = GetGrid(imageSize).x;
		const glm::ivec2 position(cell % columns, cell / columns);
		const glm::ivec2 corner = grid.Margin + position * (grid.CellSize + grid.Spacing);
		return glm::ivec4(corner, grid.CellSize);
	}

}
