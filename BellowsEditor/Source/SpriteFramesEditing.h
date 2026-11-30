#pragma once

#include "Bellows/Scene/SheetGrid.h"
#include "Bellows/Scene/SpriteFrames.h"

#include <glm/glm.hpp>

#include <cstddef>
#include <string>

// What the Sprite Frames editor does to clips, apart from its UI.
namespace Bellows::SpriteFramesEditing {

	// The grid a sprite sheet of 'imageSize' pixels most likely has: a row (or column) of square frames
	// when one side is a whole number of times the other, otherwise the whole image as one frame.
	SheetGrid GuessGrid(glm::ivec2 imageSize);

	// A clip of every cell of a sheet, in order.
	SpriteClip ClipFromSheet(std::string name, std::string texture, const SheetGrid& grid, glm::ivec2 imageSize);

	// Appends the cells from 'first' to 'last' (either way round, both included) as frames, up to
	// SpriteClip::MaxFrames.
	void AddCells(SpriteClip& clip, int first, int last);

	// Moves a frame to 'to' (both held inside the clip).
	void MoveFrame(SpriteClip& clip, size_t from, size_t to);

}
