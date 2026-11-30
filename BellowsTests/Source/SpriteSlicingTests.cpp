#include <doctest/doctest.h>

#include "SpriteSlicing.h"

#include <limits>

using namespace Bellows;

TEST_CASE("The sprite slicer shows a region held inside the image, or all of it")
{
	const glm::ivec2 image(64, 32);
	CHECK(SpriteSlicing::ShownRect(glm::vec4(0.0f), image) == glm::ivec4(0, 0, 64, 32));
	CHECK(SpriteSlicing::ShownRect({ 16, 0, 0, 16 }, image) == glm::ivec4(0, 0, 64, 32));	// No width: all of it
	CHECK(SpriteSlicing::ShownRect({ 16, 16, 16, 16 }, image) == glm::ivec4(16, 16, 16, 16));
	CHECK(SpriteSlicing::ShownRect({ 15.6f, 0.4f, 16.2f, 15.8f }, image) == glm::ivec4(16, 0, 16, 16));	// Whole pixels
	CHECK(SpriteSlicing::ShownRect({ 60, 20, 16, 16 }, image) == glm::ivec4(60, 20, 4, 12));		// Cut at the edges
	CHECK(SpriteSlicing::ShownRect({ 100, 100, 8, 8 }, image) == glm::ivec4(63, 31, 1, 1));		// Past the image
	CHECK(SpriteSlicing::ShownRect({ std::numeric_limits<float>::quiet_NaN(), 0, 8, 8 }, image) == glm::ivec4(0, 0, 64, 32));
	CHECK(SpriteSlicing::ShownRect({ 0, 0, 1.0e30f, 1.0e30f }, image) == glm::ivec4(0, 0, 64, 32));
}

TEST_CASE("The sprite slicer guesses a sheet's grid from the region, then the sprite's pixels per unit")
{
	// The region is a cell of an even grid: its size is the grid's.
	CHECK(SpriteSlicing::GuessGrid({ 96, 64 }, { 32, 32, 32, 32 }, 100.0f).CellSize == glm::ivec2(32, 32));
	// Not aligned to its own size: the pixels per unit (16 px tiles) decide.
	CHECK(SpriteSlicing::GuessGrid({ 64, 112 }, { 5, 5, 16, 16 }, 16.0f).CellSize == glm::ivec2(16, 16));
	CHECK(SpriteSlicing::GuessGrid({ 64, 112 }, glm::vec4(0.0f), 16.0f).CellSize == glm::ivec2(16, 16));
	// The pixels per unit don't divide the image, or it's one cell: the Sprite Frames guess (a strip of squares).
	CHECK(SpriteSlicing::GuessGrid({ 64, 16 }, glm::vec4(0.0f), 100.0f).CellSize == glm::ivec2(16, 16));
	CHECK(SpriteSlicing::GuessGrid({ 16, 16 }, glm::vec4(0.0f), 16.0f).CellSize == glm::ivec2(16, 16));
	CHECK(SpriteSlicing::GuessGrid({ 50, 30 }, glm::vec4(0.0f), 16.0f).CellSize == glm::ivec2(50, 30));
	CHECK(SpriteSlicing::GuessGrid({ 64, 64 }, glm::vec4(0.0f), 15.5f).CellSize == glm::ivec2(64, 64));	// Not whole pixels
	CHECK(SpriteSlicing::GuessGrid({ 0, 0 }, glm::vec4(0.0f), 16.0f) == SheetGrid());
}

TEST_CASE("The sprite slicer picks cells and blocks of cells, and rectangles on whole pixels")
{
	SheetGrid grid;
	grid.CellSize = { 16, 16 };
	const glm::ivec2 image(64, 48);	// 4 x 3 cells
	CHECK(SpriteSlicing::CellAt(grid, image, { 0.0f, 0.0f }) == 0);
	CHECK(SpriteSlicing::CellAt(grid, image, { 17.0f, 1.0f }) == 1);
	CHECK(SpriteSlicing::CellAt(grid, image, { 63.9f, 47.9f }) == 11);
	CHECK(SpriteSlicing::CellAt(grid, image, { 64.0f, 0.0f }) == -1);
	CHECK(SpriteSlicing::CellAt(grid, image, { -1.0f, 0.0f }) == -1);

	// Margin and spacing are in no cell.
	SheetGrid spaced = grid;
	spaced.Margin = { 2, 2 };
	spaced.Spacing = { 2, 2 };
	CHECK(SpriteSlicing::CellAt(spaced, { 72, 72 }, { 1.0f, 1.0f }) == -1);
	CHECK(SpriteSlicing::CellAt(spaced, { 72, 72 }, { 2.0f, 2.0f }) == 0);
	CHECK(SpriteSlicing::CellAt(spaced, { 72, 72 }, { 18.5f, 5.0f }) == -1);
	CHECK(SpriteSlicing::CellAt(spaced, { 72, 72 }, { 20.0f, 5.0f }) == 1);

	CHECK(SpriteSlicing::CellBlock(grid, image, 5, 5) == glm::ivec4(16, 16, 16, 16));
	CHECK(SpriteSlicing::CellBlock(grid, image, 0, 5) == glm::ivec4(0, 0, 32, 32));
	CHECK(SpriteSlicing::CellBlock(grid, image, 10, 1) == glm::ivec4(16, 0, 32, 48));	// Either way round
	CHECK(SpriteSlicing::CellBlock(grid, image, 3, 8) == glm::ivec4(0, 0, 64, 48));	// Corners on opposite sides
	CHECK_FALSE(SpriteSlicing::CellBlock(grid, image, 0, 12));
	CHECK_FALSE(SpriteSlicing::CellBlock(grid, image, -1, 0));

	CHECK(SpriteSlicing::DraggedRect({ 3.4f, 5.6f }, { 20.6f, 10.2f }, image) == glm::ivec4(3, 6, 18, 4));
	CHECK(SpriteSlicing::DraggedRect({ 20.0f, 10.0f }, { 4.0f, 2.0f }, image) == glm::ivec4(4, 2, 16, 8));	// Either way
	CHECK(SpriteSlicing::DraggedRect({ 5.0f, 5.0f }, { 5.1f, 5.2f }, image) == glm::ivec4(5, 5, 1, 1));		// At least a pixel
	CHECK(SpriteSlicing::DraggedRect({ -10.0f, -10.0f }, { 100.0f, 100.0f }, image) == glm::ivec4(0, 0, 64, 48));
	CHECK(SpriteSlicing::DraggedRect({ 64.0f, 48.0f }, { 70.0f, 50.0f }, image) == glm::ivec4(63, 47, 1, 1));	// Kept inside
}

TEST_CASE("A sliced sprite's border stays whole pixels inside the part shown")
{
	CHECK(SpriteSlicing::ClampBorder({ 4, 4, 4, 4 }, { 16, 16 }) == glm::vec4(4, 4, 4, 4));
	CHECK(SpriteSlicing::ClampBorder({ 3.6f, -2.0f, 4.4f, 0.0f }, { 16, 16 }) == glm::vec4(4, 0, 4, 0));
	CHECK(SpriteSlicing::ClampBorder({ 12, 0, 12, 0 }, { 16, 16 }) == glm::vec4(12, 0, 4, 0));		// Left first, right gets the rest
	CHECK(SpriteSlicing::ClampBorder({ 40, 40, 0, 0 }, { 16, 8 }) == glm::vec4(16, 8, 0, 0));
	CHECK(SpriteSlicing::ClampBorder({ std::numeric_limits<float>::infinity(), 2, 2, 2 }, { 16, 16 }) == glm::vec4(0, 2, 2, 2));
}
