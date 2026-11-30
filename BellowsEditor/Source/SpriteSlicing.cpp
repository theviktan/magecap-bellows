#include "SpriteSlicing.h"

#include "SpriteFramesEditing.h"

#include <algorithm>
#include <cmath>

namespace Bellows::SpriteSlicing {

	glm::ivec4 ShownRect(const glm::vec4& region, glm::ivec2 image)
	{
		const glm::ivec4 whole(0, 0, std::max(image.x, 0), std::max(image.y, 0));
		if (!(region.z >= 1.0f) || !(region.w >= 1.0f) || !std::isfinite(region.x) || !std::isfinite(region.y))
			return whole;
		const int x = std::clamp(static_cast<int>(std::round(std::max(region.x, 0.0f))), 0, std::max(image.x - 1, 0));
		const int y = std::clamp(static_cast<int>(std::round(std::max(region.y, 0.0f))), 0, std::max(image.y - 1, 0));
		const int width = std::clamp(static_cast<int>(std::round(std::min(region.z, 1.0e7f))), 1, std::max(image.x - x, 1));
		const int height = std::clamp(static_cast<int>(std::round(std::min(region.w, 1.0e7f))), 1, std::max(image.y - y, 1));
		return glm::ivec4(x, y, width, height);
	}

	SheetGrid GuessGrid(glm::ivec2 image, const glm::vec4& region, float pixelsPerUnit)
	{
		if (image.x <= 0 || image.y <= 0)
			return SheetGrid();
		// A region set to one cell of an even grid (no margin or spacing) says its cell size.
		const glm::ivec4 shown = ShownRect(region, image);
		if (shown != glm::ivec4(0, 0, image.x, image.y) && shown.x % shown.z == 0 && shown.y % shown.w == 0
			&& image.x % shown.z == 0 && image.y % shown.w == 0)
		{
			SheetGrid grid;
			grid.CellSize = glm::ivec2(shown.z, shown.w);
			return grid.Clamped();
		}
		// Pixel art: tiles a world unit across.
		const float rounded = std::round(pixelsPerUnit);
		if (std::isfinite(pixelsPerUnit) && std::abs(pixelsPerUnit - rounded) < 1.0e-3f && rounded >= 2.0f && rounded <= SheetGrid::MaxCellSize)
		{
			const int cell = static_cast<int>(rounded);
			if (image.x % cell == 0 && image.y % cell == 0 && (image.x > cell || image.y > cell))
			{
				SheetGrid grid;
				grid.CellSize = glm::ivec2(cell);
				return grid;
			}
		}
		return SpriteFramesEditing::GuessGrid(image);
	}

	std::optional<glm::ivec4> CellBlock(const SheetGrid& grid, glm::ivec2 image, int first, int last)
	{
		const std::optional<glm::ivec4> a = grid.GetCellRect(first, image, MaxCells);
		const std::optional<glm::ivec4> b = grid.GetCellRect(last, image, MaxCells);
		if (!a || !b)
			return std::nullopt;
		const glm::ivec2 min = glm::min(glm::ivec2(a->x, a->y), glm::ivec2(b->x, b->y));
		const glm::ivec2 max = glm::max(glm::ivec2(a->x + a->z, a->y + a->w), glm::ivec2(b->x + b->z, b->y + b->w));
		return glm::ivec4(min, max - min);
	}

	int CellAt(const SheetGrid& grid, glm::ivec2 image, glm::vec2 point)
	{
		const SheetGrid clamped = grid.Clamped();
		const glm::ivec2 cells = clamped.GetGrid(image);
		if (cells.x <= 0 || cells.y <= 0 || !std::isfinite(point.x) || !std::isfinite(point.y))
			return -1;
		const glm::vec2 pitch = glm::vec2(clamped.CellSize + clamped.Spacing);
		const glm::vec2 local = point - glm::vec2(clamped.Margin);
		if (local.x < 0.0f || local.y < 0.0f)
			return -1;
		const glm::ivec2 index(static_cast<int>(std::floor(local.x / pitch.x)), static_cast<int>(std::floor(local.y / pitch.y)));
		if (index.x >= cells.x || index.y >= cells.y)
			return -1;
		// In the spacing after a cell isn't in it.
		const glm::vec2 inside = local - glm::vec2(index) * pitch;
		if (inside.x >= static_cast<float>(clamped.CellSize.x) || inside.y >= static_cast<float>(clamped.CellSize.y))
			return -1;
		const long long cell = static_cast<long long>(index.y) * cells.x + index.x;
		return cell < MaxCells ? static_cast<int>(cell) : -1;
	}

	glm::ivec4 DraggedRect(glm::vec2 from, glm::vec2 to, glm::ivec2 image)
	{
		const glm::vec2 size = glm::vec2(glm::max(image, glm::ivec2(1)));
		const auto edge = [&](float value, float limit)
		{
			return std::isfinite(value) ? static_cast<int>(std::round(std::clamp(value, 0.0f, limit))) : 0;
		};
		glm::ivec2 min(edge(std::min(from.x, to.x), size.x), edge(std::min(from.y, to.y), size.y));
		glm::ivec2 max(edge(std::max(from.x, to.x), size.x), edge(std::max(from.y, to.y), size.y));
		// At least a pixel, kept inside the image.
		for (int axis = 0; axis < 2; axis++)
		{
			if (max[axis] <= min[axis])
			{
				max[axis] = std::min(min[axis] + 1, static_cast<int>(size[axis]));
				min[axis] = max[axis] - 1;
			}
		}
		return glm::ivec4(min, max - min);
	}

	glm::vec4 ClampBorder(const glm::vec4& border, glm::ivec2 shownSize)
	{
		glm::vec4 result(0.0f);
		for (int i = 0; i < 4; i++)
			result[i] = std::isfinite(border[i]) ? std::round(std::max(border[i], 0.0f)) : 0.0f;
		// Left with right, top with bottom: together no more than the side they split.
		const glm::vec2 size = glm::vec2(glm::max(shownSize, glm::ivec2(0)));
		result.x = std::min(result.x, size.x);
		result.z = std::min(result.z, size.x - result.x);
		result.y = std::min(result.y, size.y);
		result.w = std::min(result.w, size.y - result.y);
		return result;
	}

}
