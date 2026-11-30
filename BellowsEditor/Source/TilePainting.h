#pragma once

#include "Bellows/Core/Base.h"
#include "Bellows/Scene/TileCells.h"
#include "Bellows/Scene/TileSet.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

namespace Bellows {

	// What a press in the viewport does to the selected TileMap.
	enum class TileTool : uint8_t
	{
		Select = 0,		// Nothing: the viewport selects and moves entities as usual
		Paint,			// Puts the chosen tile in each cell the mouse passes over
		Erase,			// Empties each cell the mouse passes over
		Rectangle,		// Fills the rectangle dragged out with the chosen tile (empties it with Shift)
		Pick,			// Chooses the tile of the cell clicked, then goes back to Paint
	};

	const char* TileToolName(TileTool tool);

	namespace TilePainting {

		// The cells on a line from one cell to another, both included, each one next to the one before
		// (sideways, up or down, or across a corner): a fast drag paints without gaps.
		std::vector<glm::ivec2> CellsOnLine(glm::ivec2 from, glm::ivec2 to);

		// The ray from the camera through a point of the viewport ('point' from 0 at the top-left to 1 at
		// the bottom-right), in world space: its origin on the near plane and its unit direction.
		std::pair<glm::vec3, glm::vec3> ViewportRay(const glm::mat4& viewProjection, glm::vec2 point);

		// Where a ray meets the X-Y plane of an entity placed by 'world', in the entity's own space.
		// Nothing when the ray runs along the plane or the plane is behind it.
		std::optional<glm::vec2> RayToPlane(const glm::mat4& world, glm::vec3 origin, glm::vec3 direction);

	}

	// One press, drag and release of a tile tool on a TileMap's cells.
	class TileStroke
	{
	public:
		// Makes the next stroke paint a terrain of 'tileSet' instead of a tile: each cell it reaches joins
		// the terrain (Erase and a negative tile empty it instead) and it and its terrain neighbors pick
		// the tiles that fit. A terrain of -1 (the default, and after every stroke) paints tiles.
		void SetTerrain(const Ref<TileSet>& tileSet, int terrain);
		// Starts at 'cell' with 'tile' (negative empties cells). Paint and Erase change the cell right
		// away; Rectangle waits for End. Select and Pick don't make strokes.
		void Begin(TileTool tool, int tile, glm::ivec2 cell, TileCells& cells);
		// The mouse is over 'cell' now: Paint and Erase change every cell from the last one to it.
		void MoveTo(glm::ivec2 cell, TileCells& cells);
		// Ends the stroke (Rectangle fills its rectangle now). True when any cell changed, so it's worth
		// an undo step.
		bool End(TileCells& cells);
		void Cancel();

		bool IsActive() const { return m_Active; }
		// The terrain this stroke paints, or -1 for a tile.
		int GetTerrain() const { return m_Terrain; }
		TileTool GetTool() const { return m_Tool; }
		int GetTile() const { return m_Tile; }
		// The rectangle so far, by its corner cells (for its preview).
		std::pair<glm::ivec2, glm::ivec2> GetRectangle() const { return { m_Start, m_Last }; }
		// True when Rectangle's rectangle is too big to fill at once.
		bool IsRectangleTooBig() const;
	private:
		void Apply(glm::ivec2 cell, TileCells& cells);
	private:
		bool m_Active = false;
		TileTool m_Tool = TileTool::Select;
		int m_Tile = -1;
		Ref<TileSet> m_TileSet;
		int m_Terrain = -1;
		glm::ivec2 m_Start { 0 };
		glm::ivec2 m_Last { 0 };
		bool m_Changed = false;
	};

}
