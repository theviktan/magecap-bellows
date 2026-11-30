#pragma once

#include "Bellows/Renderer/SceneRenderer.h"
#include "Bellows/Scene/Components.h"

#include <glm/glm.hpp>

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace Bellows {

	// A TileMap's tiles as sprite quads in world space, kept until something they're built from changes.
	struct TileMapDrawCache
	{
		uint64_t CellsVersion = 0;
		uint64_t TileSetVersion = 0;
		const Texture2D* Texture = nullptr;
		glm::mat4 World { 0.0f };
		glm::vec2 CellSize { 0.0f };
		glm::vec4 Color { 0.0f };
		uint32_t EntityID = 0;
		std::vector<SpriteVertex> Vertices;
	};

	namespace TileMapSystem {

		// Fill and FillCount refuse rectangles of more cells than this.
		constexpr int64_t MaxFillCells = 1'000'000;

		// The map's cell size, or 1 x 1 when it isn't usable.
		glm::vec2 GetCellSize(const TileMapComponent& map);
		// The cell holding a point in the entity's own space (before its transform), and a cell's center there.
		glm::ivec2 LocalToCell(const TileMapComponent& map, glm::vec2 local);
		glm::vec2 CellCenter(const TileMapComponent& map, glm::ivec2 cell);

		// Loads the map's tileset when its path changed, or follows a new one saved under its path (no
		// GPU needed: physics uses this).
		void RefreshTileSet(TileMapComponent& map);
		// RefreshTileSet, and loads the tileset's image when its path changed.
		void Refresh(TileMapComponent& map);
		// The map's image size in pixels, or 0 without one (call Refresh first).
		glm::ivec2 GetImageSize(const TileMapComponent& map);

		// Appends a quad (six vertices) per painted cell whose tile is in the image, in world space.
		void BuildVertices(const TileMapComponent& map, const TileSet& tileSet, glm::ivec2 imageSize, const glm::mat4& world,
			uint32_t entityID, std::vector<SpriteVertex>& out);
		// The map's quads (Refresh first), rebuilt only when the cells, tileset, image, transform, size,
		// color or entity changed. Empty without a tileset or image.
		const std::vector<SpriteVertex>& GetVertices(TileMapComponent& map, const glm::mat4& world, uint32_t entityID);

		// How many cells a rectangle between two corner cells (both included) covers.
		int64_t FillCount(glm::ivec2 a, glm::ivec2 b);
		// Paints every cell of that rectangle with 'tile' (negative empties them). Returns how many cells
		// changed; refuses (0) a rectangle of more than MaxFillCells or reaching out of range.
		size_t Fill(TileCells& cells, glm::ivec2 a, glm::ivec2 b, int tile);

		// The cells as text for a scene file: one line per run of neighboring cells in a row, "x y: t t t"
		// (the run's first cell, then the tiles from there to the right).
		std::vector<std::string> SaveCells(const TileCells& cells);
		// Adds one such run to 'cells'. False, adding nothing, when the line isn't one or reaches out of range.
		bool LoadCellRun(std::string_view line, TileCells& cells);

		// The solid cells merged into few rectangles (x, y of the bottom-left cell, width, height in cells):
		// runs along each row, joined with the identical runs of the rows above them.
		std::vector<glm::ivec4> SolidRectangles(const TileCells& cells, const TileSet& tileSet);

	}

}
