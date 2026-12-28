#pragma once

#include "Bellows/Renderer/SceneRenderer.h"
#include "Bellows/Scene/Components.h"

#include <glm/glm.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Bellows {

	// A TileMap's tiles as sprite quads in world space, kept until something they're built from changes.
	struct TileMapDrawCache
	{
		uint64_t CellsVersion = 0;
		uint64_t TileSetVersion = 0;
		std::weak_ptr<const Texture2D> Texture;	// Watched, not compared by address: a freed texture's can come back
		glm::mat4 World { 0.0f };
		glm::vec2 CellSize { 0.0f };
		glm::vec4 Color { 0.0f };
		uint32_t EntityID = 0;
		bool Animated = false;					// Some cell shows an animated tile
		std::vector<int> AnimationFrames;		// Each animation's frame when built (the tileset's order)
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

		// Appends a quad (six vertices) per painted cell whose tile is in the image, in world space. An
		// animated tile shows its frame 'seconds' into the scene's tile clock. True when one did.
		bool BuildVertices(const TileMapComponent& map, const TileSet& tileSet, glm::ivec2 imageSize, const glm::mat4& world,
			uint32_t entityID, double seconds, std::vector<SpriteVertex>& out);
		// The map's quads (Refresh first), rebuilt only when the cells, tileset, image, transform, size,
		// color or entity changed, or an animated tile it shows moved to another frame. Empty without a
		// tileset or image.
		const std::vector<SpriteVertex>& GetVertices(TileMapComponent& map, const glm::mat4& world, uint32_t entityID, double seconds);

		// How many cells a rectangle between two corner cells (both included) covers.
		int64_t FillCount(glm::ivec2 a, glm::ivec2 b);
		// Paints every cell of that rectangle with 'tile' (negative empties them). Returns how many cells
		// changed; refuses (0) a rectangle of more than MaxFillCells or reaching out of range.
		size_t Fill(TileCells& cells, glm::ivec2 a, glm::ivec2 b, int tile);

		// The terrain a cell's tile belongs to, or -1 (no tile, or one with no terrain).
		int GetCellTerrain(const TileCells& cells, const TileSet& tileSet, glm::ivec2 cell);
		// The tile of 'terrain' that fits neighbors joining it on 'joins' (TerrainBits) best: one that joins
		// exactly those, or else the closest (sides count more than corners). When several fit as well, the
		// cell picks one of them, the same one every time (so variants mix). -1 when the terrain has no tiles.
		int PickTerrainTile(const TileSet& tileSet, int terrain, uint8_t joins, glm::ivec2 cell);
		// Paints 'terrain' on the cells (-1 empties them), then picks the tiles of those cells and of their
		// terrain neighbors so they fit together. Returns how many cells changed; nothing changes for a
		// terrain the tileset doesn't have or that has no tiles, or for more than MaxFillCells cells.
		size_t PaintTerrain(TileCells& cells, const TileSet& tileSet, std::span<const glm::ivec2> targets, int terrain);

		// The cells as text for a scene file: one line per run of neighboring cells in a row, "x y: t t t"
		// (the run's first cell, then the tiles from there to the right).
		std::vector<std::string> SaveCells(const TileCells& cells);
		// Adds one such run to 'cells'. False, adding nothing, when the line isn't one or reaches out of range.
		bool LoadCellRun(std::string_view line, TileCells& cells);

		// The cells whose tiles have this collision (Solid or Platform) merged into few rectangles (x, y of
		// the bottom-left cell, width, height in cells): runs along each row, joined with the identical
		// runs of the rows above them.
		std::vector<glm::ivec4> CollisionRectangles(const TileCells& cells, const TileSet& tileSet, TileCollision collision);

	}

}
