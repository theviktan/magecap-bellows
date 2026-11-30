#include "TilePainting.h"

#include "Bellows/Scene/TileMapSystem.h"

#include <cmath>
#include <cstdlib>

namespace Bellows {

	const char* TileToolName(TileTool tool)
	{
		switch (tool)
		{
			case TileTool::Select:		return "Select";
			case TileTool::Paint:		return "Paint";
			case TileTool::Erase:		return "Erase";
			case TileTool::Rectangle:	return "Rectangle";
			case TileTool::Pick:		return "Pick";
		}
		return "Select";
	}

	namespace TilePainting {

		std::vector<glm::ivec2> CellsOnLine(glm::ivec2 from, glm::ivec2 to)
		{
			// Bresenham's line: one cell per step along the longer axis.
			std::vector<glm::ivec2> cells;
			const int64_t dx = std::llabs(static_cast<int64_t>(to.x) - from.x), dy = -std::llabs(static_cast<int64_t>(to.y) - from.y);
			const int stepX = from.x < to.x ? 1 : -1, stepY = from.y < to.y ? 1 : -1;
			cells.reserve(static_cast<size_t>(std::max(dx, -dy)) + 1);
			int64_t error = dx + dy;
			glm::ivec2 cell = from;
			while (true)
			{
				cells.push_back(cell);
				if (cell == to)
					break;
				const int64_t twice = 2 * error;
				if (twice >= dy)
				{
					error += dy;
					cell.x += stepX;
				}
				if (twice <= dx)
				{
					error += dx;
					cell.y += stepY;
				}
			}
			return cells;
		}

		std::pair<glm::vec3, glm::vec3> ViewportRay(const glm::mat4& viewProjection, glm::vec2 point)
		{
			// Clip space is Y-up with depth 0 (near) to 1 (far); the viewport's Y grows downward.
			const glm::vec2 ndc(point.x * 2.0f - 1.0f, 1.0f - point.y * 2.0f);
			const glm::mat4 inverse = glm::inverse(viewProjection);
			glm::vec4 nearPoint = inverse * glm::vec4(ndc, 0.0f, 1.0f);
			glm::vec4 farPoint = inverse * glm::vec4(ndc, 1.0f, 1.0f);
			nearPoint /= nearPoint.w;
			farPoint /= farPoint.w;
			const glm::vec3 direction = glm::vec3(farPoint - nearPoint);
			const float length = glm::length(direction);
			return { glm::vec3(nearPoint), length > 0.0f ? direction / length : glm::vec3(0.0f, 0.0f, -1.0f) };
		}

		std::optional<glm::vec2> RayToPlane(const glm::mat4& world, glm::vec3 origin, glm::vec3 direction)
		{
			const glm::mat4 toLocal = glm::inverse(world);
			const glm::vec3 localOrigin = glm::vec3(toLocal * glm::vec4(origin, 1.0f));
			const glm::vec3 localDirection = glm::vec3(toLocal * glm::vec4(direction, 0.0f));
			if (!std::isfinite(localOrigin.x + localOrigin.y + localOrigin.z) || std::abs(localDirection.z) < 1e-6f)
				return std::nullopt;
			const float distance = -localOrigin.z / localDirection.z;
			if (!std::isfinite(distance) || distance < 0.0f)
				return std::nullopt;
			return glm::vec2(localOrigin + localDirection * distance);
		}

	}

	void TileStroke::SetTerrain(const Ref<TileSet>& tileSet, int terrain)
	{
		const bool usable = tileSet && terrain >= 0 && static_cast<size_t>(terrain) < tileSet->GetTerrains().size();
		m_TileSet = usable ? tileSet : nullptr;
		m_Terrain = usable ? terrain : -1;
	}

	void TileStroke::Cancel()
	{
		m_Active = false;
		SetTerrain(nullptr, -1);
	}

	void TileStroke::Begin(TileTool tool, int tile, glm::ivec2 cell, TileCells& cells)
	{
		m_Active = tool == TileTool::Paint || tool == TileTool::Erase || tool == TileTool::Rectangle;
		m_Tool = tool;
		m_Tile = tool == TileTool::Erase ? -1 : tile;
		m_Start = m_Last = cell;
		m_Changed = false;
		if (m_Active && tool != TileTool::Rectangle)
			Apply(cell, cells);
	}

	void TileStroke::MoveTo(glm::ivec2 cell, TileCells& cells)
	{
		if (!m_Active || cell == m_Last)
			return;
		if (m_Tool != TileTool::Rectangle)
		{
			// The line's first cell was changed by the step before.
			const std::vector<glm::ivec2> line = TilePainting::CellsOnLine(m_Last, cell);
			for (size_t i = 1; i < line.size(); i++)
				Apply(line[i], cells);
		}
		m_Last = cell;
	}

	bool TileStroke::End(TileCells& cells)
	{
		if (!m_Active)
			return false;
		m_Active = false;
		if (m_Tool == TileTool::Rectangle && !IsRectangleTooBig())
		{
			if (m_Terrain >= 0)
			{
				std::vector<glm::ivec2> rectangle;
				const glm::ivec2 min = glm::min(m_Start, m_Last), max = glm::max(m_Start, m_Last);
				for (int y = min.y; y <= max.y; y++)
				{
					for (int x = min.x; x <= max.x; x++)
						rectangle.emplace_back(x, y);
				}
				m_Changed |= TileMapSystem::PaintTerrain(cells, *m_TileSet, rectangle, m_Tile < 0 ? -1 : m_Terrain) > 0;
			}
			else
				m_Changed |= TileMapSystem::Fill(cells, m_Start, m_Last, m_Tile) > 0;
		}
		SetTerrain(nullptr, -1);
		return m_Changed;
	}

	bool TileStroke::IsRectangleTooBig() const
	{
		return TileMapSystem::FillCount(m_Start, m_Last) > TileMapSystem::MaxFillCells;
	}

	void TileStroke::Apply(glm::ivec2 cell, TileCells& cells)
	{
		if (m_Terrain >= 0)
		{
			const glm::ivec2 one[] = { cell };
			m_Changed |= TileMapSystem::PaintTerrain(cells, *m_TileSet, one, m_Tile < 0 ? -1 : m_Terrain) > 0;
		}
		else
			m_Changed |= cells.Set(cell, m_Tile);
	}

}
