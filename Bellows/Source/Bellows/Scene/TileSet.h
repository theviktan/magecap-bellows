#pragma once

#include "Bellows/Core/Base.h"
#include "Bellows/Renderer/Material.h"
#include "Bellows/Scene/SheetGrid.h"
#include "Bellows/Serialization/JsonUtils.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Bellows {

	// What a tile does to 2D bodies.
	enum class TileCollision : uint8_t
	{
		None = 0,	// Bodies pass through it (grass, background)
		Solid,		// The whole cell blocks them (walls, ground)
		Platform,	// One-way: bodies land on its top but pass through it from below and the sides
	};

	const char* TileCollisionToString(TileCollision collision);
	std::optional<TileCollision> TileCollisionFromString(std::string_view text);

	// Which neighbors a terrain tile joins up with: its eight neighbors, one bit each.
	namespace TerrainBits {

		constexpr uint8_t N = 1 << 0, NE = 1 << 1, E = 1 << 2, SE = 1 << 3, S = 1 << 4, SW = 1 << 5, W = 1 << 6, NW = 1 << 7;
		constexpr uint8_t Sides = N | E | S | W;

		// The bit for a neighbor at 'offset' (each part -1, 0 or 1; 0 for the cell itself).
		uint8_t FromOffset(glm::ivec2 offset);
		// "N", "NE"... for one bit; nothing for another value.
		const char* ToString(uint8_t bit);
		std::optional<uint8_t> FromString(std::string_view text);

	}

	// How a terrain's tiles fit together.
	enum class TerrainMode : uint8_t
	{
		Sides = 0,			// Only the four sides count: 16 tiles cover every case
		CornersAndSides,	// Corners too, where both sides beside them join: 47 tiles (a "blob" set) cover every case
	};

	const char* TerrainModeToString(TerrainMode mode);
	std::optional<TerrainMode> TerrainModeFromString(std::string_view text);

	// A kind of ground, wall or water whose tiles a TileMap picks for each cell from its neighbors.
	struct TileTerrain
	{
		static constexpr size_t MaxNameLength = 256;

		std::string Name;
		TerrainMode Mode = TerrainMode::CornersAndSides;
		glm::vec3 Color { 0.45f, 0.75f, 0.35f };	// How the editor marks its tiles

		// The bits that count in this mode: sides only, or a corner only where both sides beside it are set.
		static uint8_t Normalized(uint8_t bits, TerrainMode mode);

		bool operator==(const TileTerrain&) const = default;
	};

	// A tile's terrain, and the neighbors it joins up with.
	struct TileTerrainBits
	{
		int Terrain = -1;	// In the tileset's terrain list; -1 for none
		uint8_t Bits = 0;	// TerrainBits

		bool operator==(const TileTerrainBits&) const = default;
	};

	// A tile that animates: the map shows these tiles in turn (usually starting with the tile itself).
	struct TileAnimation
	{
		static constexpr size_t MaxFrames = 256;
		static constexpr float MinFps = 0.1f, MaxFps = 1000.0f;

		std::vector<int> Frames;
		float Fps = 6.0f;

		bool operator==(const TileAnimation&) const = default;
	};

	// A tileset (.btileset): one image cut into a grid of tiles, numbered from 0 left to right, then top
	// to bottom, and what each tile does. TileMaps paint with its tiles; several maps (the layers of a
	// level) can share one set.
	class TileSet
	{
	public:
		static constexpr int MaxTileSize = SheetGrid::MaxCellSize;	// Pixels
		static constexpr int MaxGap = SheetGrid::MaxGap;			// Pixels of margin or spacing
		static constexpr int MaxTiles = 1 << 20;	// Tile numbers run from 0 to MaxTiles - 1
		static constexpr size_t MaxTerrains = 64;

		TileSet();

		const std::string& GetTexturePath() const { return m_TexturePath; }
		void SetTexturePath(const std::string& path);
		// The size of one tile in the image, in pixels (1 to MaxTileSize).
		glm::ivec2 GetTileSize() const { return m_TileSize; }
		void SetTileSize(glm::ivec2 size);
		// Pixels left empty around the image's edge (x: left and right, y: top and bottom).
		glm::ivec2 GetMargin() const { return m_Margin; }
		void SetMargin(glm::ivec2 margin);
		// Pixels left empty between neighboring tiles.
		glm::ivec2 GetSpacing() const { return m_Spacing; }
		void SetSpacing(glm::ivec2 spacing);
		// Nearest keeps pixel art sharp (the default); Linear smooths, and then tiles need spacing
		// around them in the image, or their neighbors' edges blend in.
		TextureFilter GetFilter() const { return m_Filter; }
		void SetFilter(TextureFilter filter);

		TileCollision GetCollision(int tile) const;
		// Tiles outside 0 to MaxTiles - 1 are ignored.
		void SetCollision(int tile, TileCollision collision);
		// Every tile that isn't TileCollision::None.
		const std::map<int, TileCollision>& GetCollisions() const { return m_Collisions; }

		// Terrains: names are unique; a refused one (empty, too long, taken, or one too many) changes nothing.
		const std::vector<TileTerrain>& GetTerrains() const { return m_Terrains; }
		int FindTerrain(std::string_view name) const;
		bool AddTerrain(TileTerrain terrain);
		bool SetTerrain(size_t index, TileTerrain terrain);
		// Its tiles lose their terrain, and the terrains after it move up one.
		void RemoveTerrain(size_t index);
		std::string MakeUniqueTerrainName(std::string_view base) const;

		// A tile's terrain and the neighbors it joins up with ({ -1, 0 } for none).
		TileTerrainBits GetTerrainBits(int tile) const;
		// A terrain that doesn't exist (or -1) takes the tile out of every terrain.
		void SetTerrainBits(int tile, TileTerrainBits bits);
		const std::map<int, TileTerrainBits>& GetAllTerrainBits() const { return m_TerrainBits; }

		// A tile's animation, or null.
		const TileAnimation* GetAnimation(int tile) const;
		// Frames outside 0 to MaxTiles - 1 are left out, and the rest held to their ranges; no frames
		// takes the animation away.
		void SetAnimation(int tile, TileAnimation animation);
		const std::map<int, TileAnimation>& GetAnimations() const { return m_Animations; }
		// The tile a cell painted with 'tile' shows 'seconds' into the map's animation clock.
		int GetShownTile(int tile, double seconds) const;

		// The tile size, margin and spacing as a grid.
		SheetGrid GetSheetGrid() const;
		// Columns and rows of whole tiles in an image of 'imageSize' pixels.
		glm::ivec2 GetGrid(glm::ivec2 imageSize) const;
		int GetTileCount(glm::ivec2 imageSize) const;
		// A tile's pixels in the image (x, y from its top-left, width, height), or nothing when the image
		// has no such tile.
		std::optional<glm::ivec4> GetTileRect(int tile, glm::ivec2 imageSize) const;

		// Different after every change (and for every tileset ever made), so what's built from a set (its
		// tiles drawn, their collision shapes) knows when to build again.
		uint64_t GetVersion() const { return m_Version; }

		Json ToJson() const;
		// Values that are missing or unusable keep their defaults; unusable ones are reported to the
		// active JsonReadIssues.
		static Ref<TileSet> FromJson(const Json& json);
	private:
		bool IsUsableTerrainName(std::string_view name, size_t except) const;
		void Changed();
	private:
		std::string m_TexturePath;
		glm::ivec2 m_TileSize { 16, 16 };
		glm::ivec2 m_Margin { 0, 0 };
		glm::ivec2 m_Spacing { 0, 0 };
		TextureFilter m_Filter = TextureFilter::Nearest;
		std::map<int, TileCollision> m_Collisions;
		std::vector<TileTerrain> m_Terrains;
		std::map<int, TileTerrainBits> m_TerrainBits;
		std::map<int, TileAnimation> m_Animations;
		uint64_t m_Version = 0;
	};

}
