#include "SpriteFramesEditing.h"

#include <algorithm>
#include <utility>

namespace Bellows::SpriteFramesEditing {

	SheetGrid GuessGrid(glm::ivec2 imageSize)
	{
		SheetGrid grid;
		const glm::ivec2 size = glm::max(imageSize, glm::ivec2(1));
		if (size.x > size.y && size.x % size.y == 0)
			grid.CellSize = glm::ivec2(size.y);
		else if (size.y > size.x && size.y % size.x == 0)
			grid.CellSize = glm::ivec2(size.x);
		else
			grid.CellSize = size;
		return grid.Clamped();
	}

	SpriteClip ClipFromSheet(std::string name, std::string texture, const SheetGrid& grid, glm::ivec2 imageSize)
	{
		SpriteClip clip;
		clip.Name = std::move(name);
		clip.Texture = std::move(texture);
		clip.Grid = grid.Clamped();
		const int count = clip.Grid.GetCellCount(imageSize, static_cast<int>(SpriteClip::MaxFrames));
		if (count > 0)
			AddCells(clip, 0, count - 1);
		return clip;
	}

	void AddCells(SpriteClip& clip, int first, int last)
	{
		if (first < 0 && last < 0)
			return;
		first = std::max(first, 0);
		last = std::max(last, 0);
		const int step = last >= first ? 1 : -1;
		for (int cell = first;; cell += step)
		{
			if (clip.Frames.size() >= SpriteClip::MaxFrames)
				break;
			SpriteFrame frame;
			frame.Cell = cell;
			clip.Frames.push_back(frame);
			if (cell == last)
				break;
		}
	}

	void MoveFrame(SpriteClip& clip, size_t from, size_t to)
	{
		if (clip.Frames.empty())
			return;
		from = std::min(from, clip.Frames.size() - 1);
		to = std::min(to, clip.Frames.size() - 1);
		if (from == to)
			return;
		SpriteFrame frame = std::move(clip.Frames[from]);
		clip.Frames.erase(clip.Frames.begin() + static_cast<std::ptrdiff_t>(from));
		clip.Frames.insert(clip.Frames.begin() + static_cast<std::ptrdiff_t>(to), std::move(frame));
	}

}
