#pragma once

#include <glm/glm.hpp>

#include <optional>

namespace Bellows {

	// How an image is cut into equal cells (a tileset's tiles, a sprite sheet's frames): cells numbered
	// from 0 left to right, then top to bottom, with an empty margin around the image's edge and
	// spacing between neighbors.
	struct SheetGrid
	{
		static constexpr int MaxCellSize = 4096;	// Pixels
		static constexpr int MaxGap = 4096;			// Pixels of margin or spacing

		glm::ivec2 CellSize { 16, 16 };		// 1 to MaxCellSize pixels
		glm::ivec2 Margin { 0, 0 };			// x: left and right, y: top and bottom
		glm::ivec2 Spacing { 0, 0 };

		// The same grid with every value held to its range.
		SheetGrid Clamped() const;

		// Columns and rows of whole cells in an image of 'imageSize' pixels.
		glm::ivec2 GetGrid(glm::ivec2 imageSize) const;
		// The number of cells, at most 'maxCells'.
		int GetCellCount(glm::ivec2 imageSize, int maxCells) const;
		// A cell's pixels in the image (x, y from its top-left, width, height), or nothing when the
		// image has no such cell (or it's 'maxCells' or more).
		std::optional<glm::ivec4> GetCellRect(int cell, glm::ivec2 imageSize, int maxCells) const;

		bool operator==(const SheetGrid&) const = default;
	};

}
