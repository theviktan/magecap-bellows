#pragma once

#include "Bellows/Scene/SheetGrid.h"

#include <glm/glm.hpp>

#include <optional>

// What the Inspector's sprite slicer does to a Sprite Renderer's Region and Border, apart from its UI.
// Rectangles are image pixels: x, y from the image's top-left, width, height.
namespace Bellows::SpriteSlicing {

	// At most this many cells are drawn and picked from (a 4096 x 4096 image cut into 16 px cells).
	constexpr int MaxCells = 65536;

	// The part of the image a Region shows: the whole image when its width or height is 0, else the
	// region in whole pixels, held inside the image.
	glm::ivec4 ShownRect(const glm::vec4& region, glm::ivec2 image);

	// The grid the slicer starts with for an image: the region's own size when the region is a cell of
	// such a grid; else cells of 'pixelsPerUnit' pixels when the image divides into them (pixel-art
	// tiles); else the Sprite Frames editor's guess (a strip of square frames, or one cell).
	SheetGrid GuessGrid(glm::ivec2 image, const glm::vec4& region, float pixelsPerUnit);

	// The rectangle covering the block of cells between two cells (corners either way round), or
	// nothing when either isn't a cell of the image.
	std::optional<glm::ivec4> CellBlock(const SheetGrid& grid, glm::ivec2 image, int first, int last);

	// The cell at a point of the image (pixels, from the top-left), or -1 (in the margin or spacing,
	// or outside).
	int CellAt(const SheetGrid& grid, glm::ivec2 image, glm::vec2 point);

	// The rectangle dragged between two points of the image: their corners moved to the nearest pixel
	// edges, held inside the image, at least one pixel wide and high.
	glm::ivec4 DraggedRect(glm::vec2 from, glm::vec2 to, glm::ivec2 image);

	// A sliced sprite's border (left, top, right, bottom) held to the shown rectangle: whole pixels, none
	// negative, opposite sides not overlapping.
	glm::vec4 ClampBorder(const glm::vec4& border, glm::ivec2 shownSize);

}
