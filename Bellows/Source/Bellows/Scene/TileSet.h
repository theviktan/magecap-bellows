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

namespace Bellows {

	// What a tile does to 2D bodies.
	enum class TileCollision : uint8_t
	{
		None = 0,	// Bodies pass through it (grass, background)
		Solid,		// The whole cell blocks them (walls, ground)
	};

	const char* TileCollisionToString(TileCollision collision);
	std::optional<TileCollision> TileCollisionFromString(std::string_view text);

	// A tileset (.btileset): one image cut into a grid of tiles, numbered from 0 left to right, then top
	// to bottom, and what each tile does. TileMaps paint with its tiles; several maps (the layers of a
	// level) can share one set.
	class TileSet
	{
	public:
		static constexpr int MaxTileSize = SheetGrid::MaxCellSize;	// Pixels
		static constexpr int MaxGap = SheetGrid::MaxGap;			// Pixels of margin or spacing
		static constexpr int MaxTiles = 1 << 20;	// Tile numbers run from 0 to MaxTiles - 1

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
		void Changed();
	private:
		std::string m_TexturePath;
		glm::ivec2 m_TileSize { 16, 16 };
		glm::ivec2 m_Margin { 0, 0 };
		glm::ivec2 m_Spacing { 0, 0 };
		TextureFilter m_Filter = TextureFilter::Nearest;
		std::map<int, TileCollision> m_Collisions;
		uint64_t m_Version = 0;
	};

}
