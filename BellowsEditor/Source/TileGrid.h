#pragma once

#include "Bellows/Renderer/Texture.h"
#include "Bellows/Scene/TileSet.h"

#include <glm/glm.hpp>

#include <cstdint>

namespace Bellows::UI {

	struct TileGridResult
	{
		int Hovered = -1;	// The tile under the mouse, or -1
		int Clicked = -1;	// The tile clicked this frame, or -1
	};

	// How a tile grid shows which tiles are solid.
	enum class SolidMarks : uint8_t
	{
		Badge,			// A corner badge, the tiles' colors untouched (for choosing tiles to paint with)
		TintAndBadge,	// Tinted too, so they stand out (for choosing which tiles are solid)
	};

	// A tileset's image drawn sharp as the grid of its tiles, 'scale' screen pixels per image pixel, with
	// the 'selected' tile outlined.
	TileGridResult TileGrid(const char* id, const TileSet& tileSet, const Texture2D& texture, float scale, int selected, SolidMarks marks);

	// The scale a tile grid fits in 'available' pixels at: the largest whole number up to 8 (pixel art
	// stays even), or less than 1 when the image doesn't fit even at 1. A height of 0 or less means
	// only the width counts (the grid can scroll down).
	float FitTileGridScale(glm::vec2 imageSize, glm::vec2 available);

}
