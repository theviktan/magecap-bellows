#pragma once

#include "Bellows/Renderer/Texture.h"
#include "Bellows/Scene/SheetGrid.h"
#include "Bellows/Scene/TileSet.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <functional>

namespace Bellows::UI {

	struct TileGridResult
	{
		int Hovered = -1;	// The cell under the mouse, or -1
		int Clicked = -1;	// The cell clicked this frame, or -1
	};

	// Draws marks over one visible cell, given its screen rectangle (into the window's draw list).
	using CellDecorator = std::function<void(int cell, glm::vec2 min, glm::vec2 max)>;

	// An image drawn sharp as the grid of its cells, 'scale' screen pixels per image pixel, with the
	// 'selected' cell outlined; 'decorate' (may be empty) marks cells.
	TileGridResult CellGrid(const char* id, const SheetGrid& grid, int maxCells, const Texture2D& texture, float scale, int selected,
		const CellDecorator& decorate);

	// How a tile grid shows which tiles collide: solid tiles get a blue corner badge, one-way platform
	// tiles a teal bar along their top edge.
	enum class SolidMarks : uint8_t
	{
		Badge,			// The marks alone, the tiles' colors untouched (for choosing tiles to paint with)
		TintAndBadge,	// Tinted too, so they stand out (for choosing what tiles do)
	};

	// A tileset's image drawn sharp as the grid of its tiles, 'scale' screen pixels per image pixel, with
	// the 'selected' tile outlined.
	TileGridResult TileGrid(const char* id, const TileSet& tileSet, const Texture2D& texture, float scale, int selected, SolidMarks marks);

	// The scale a tile grid fits in 'available' pixels at: the largest whole number up to 8 (pixel art
	// stays even), or less than 1 when the image doesn't fit even at 1. A height of 0 or less means
	// only the width counts (the grid can scroll down).
	float FitTileGridScale(glm::vec2 imageSize, glm::vec2 available);

}
