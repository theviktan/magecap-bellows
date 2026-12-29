#include "bwpch.h"
#include "Bellows/Scene/TileMapSystem.h"

#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Renderer/Texture.h"

#include <array>
#include <bit>
#include <charconv>
#include <climits>
#include <limits>
#include <map>
#include <set>

namespace Bellows::TileMapSystem {

	namespace {

		// A hundredth of a pixel inside each tile's edges: no sample of a neighbor's pixels, invisible.
		constexpr float c_TexelInset = 0.01f;

		bool IsFinite(glm::vec2 v) { return std::isfinite(v.x) && std::isfinite(v.y); }

		glm::vec4 UsableColor(const glm::vec4& color)
		{
			return std::isfinite(color.r + color.g + color.b + color.a) ? color : glm::vec4(1.0f);
		}

	}

	glm::vec2 GetCellSize(const TileMapComponent& map)
	{
		if (!IsFinite(map.CellSize) || map.CellSize.x <= 0.0f || map.CellSize.y <= 0.0f)
			return glm::vec2(1.0f);
		return glm::clamp(map.CellSize, glm::vec2(TileMapComponent::MinCellSize), glm::vec2(TileMapComponent::MaxCellSize));
	}

	glm::ivec2 LocalToCell(const TileMapComponent& map, glm::vec2 local)
	{
		if (!IsFinite(local))
			return glm::ivec2(0);
		const glm::vec2 cell = glm::floor(local / GetCellSize(map));
		const float limit = static_cast<float>(TileCells::MaxCoordinate + 1);
		return glm::ivec2(glm::clamp(cell, glm::vec2(-limit), glm::vec2(limit)));
	}

	glm::vec2 CellCenter(const TileMapComponent& map, glm::ivec2 cell)
	{
		return (glm::vec2(cell) + 0.5f) * GetCellSize(map);
	}

	void RefreshTileSet(TileMapComponent& map)
	{
		if (map.LoadedTileSetPath != map.TileSetPath)
		{
			map.RuntimeTileSet = map.TileSetPath.empty() ? nullptr : AssetManager::GetTileSet(map.TileSetPath);
			map.LoadedTileSetPath = map.TileSetPath;
		}
		else if (map.RuntimeTileSet)
		{
			// Another tileset was saved under the path, or the file changed and was dropped from the
			// cache: follow it (loading it again once in the second case).
			const Ref<TileSet> current = AssetManager::FindLoadedTileSet(map.TileSetPath);
			if (current != map.RuntimeTileSet)
				map.RuntimeTileSet = current ? current : AssetManager::GetTileSet(map.TileSetPath);
		}
	}

	void Refresh(TileMapComponent& map)
	{
		RefreshTileSet(map);
		const std::string texturePath = map.RuntimeTileSet ? map.RuntimeTileSet->GetTexturePath() : std::string();
		if (map.LoadedTexturePath != texturePath)
		{
			// Raw bytes, as sprites: the pass draws after tone mapping, so the image's own colors show.
			map.RuntimeTexture = texturePath.empty() ? nullptr : AssetManager::GetTexture(texturePath, TextureColorSpace::Linear);
			map.LoadedTexturePath = texturePath;
		}
	}

	glm::ivec2 GetImageSize(const TileMapComponent& map)
	{
		if (!map.RuntimeTexture)
			return glm::ivec2(0);
		return glm::ivec2(static_cast<int>(map.RuntimeTexture->GetWidth()), static_cast<int>(map.RuntimeTexture->GetHeight()));
	}

	bool BuildVertices(const TileMapComponent& map, const TileSet& tileSet, glm::ivec2 imageSize, const glm::mat4& world,
		uint32_t entityID, double seconds, std::vector<SpriteVertex>& out)
	{
		if (imageSize.x < 1 || imageSize.y < 1)
			return false;
		const bool anyAnimations = !tileSet.GetAnimations().empty();
		bool animated = false;
		const glm::vec2 cellSize = GetCellSize(map);
		const glm::vec4 color = UsableColor(map.Color);
		const glm::vec2 image(imageSize);
		out.reserve(out.size() + map.Cells.Count() * 6);
		for (const auto& [key, tile] : map.Cells)
		{
			int shown = tile;
			if (anyAnimations && tileSet.GetAnimation(tile))
			{
				shown = tileSet.GetShownTile(tile, seconds);
				animated = true;
			}
			const std::optional<glm::ivec4> rect = tileSet.GetTileRect(shown, imageSize);
			if (!rect)
				continue;
			const glm::vec2 min = glm::vec2(static_cast<float>(key.second), static_cast<float>(key.first)) * cellSize;
			const glm::vec2 max = min + cellSize;
			// Left to right, and the tile's bottom row (larger V) at the cell's bottom.
			const float u0 = (static_cast<float>(rect->x) + c_TexelInset) / image.x;
			const float u1 = (static_cast<float>(rect->x + rect->z) - c_TexelInset) / image.x;
			const float vBottom = (static_cast<float>(rect->y + rect->w) - c_TexelInset) / image.y;
			const float vTop = (static_cast<float>(rect->y) + c_TexelInset) / image.y;
			const SpriteVertex corners[4] = {
				{ glm::vec3(world * glm::vec4(min.x, min.y, 0.0f, 1.0f)), { u0, vBottom }, color, entityID },
				{ glm::vec3(world * glm::vec4(max.x, min.y, 0.0f, 1.0f)), { u1, vBottom }, color, entityID },
				{ glm::vec3(world * glm::vec4(max.x, max.y, 0.0f, 1.0f)), { u1, vTop }, color, entityID },
				{ glm::vec3(world * glm::vec4(min.x, max.y, 0.0f, 1.0f)), { u0, vTop }, color, entityID },
			};
			for (int index : { 0, 1, 2, 0, 2, 3 })
				out.push_back(corners[index]);
		}
		return animated;
	}

	const std::vector<SpriteVertex>& GetVertices(TileMapComponent& map, const glm::mat4& world, uint32_t entityID, double seconds)
	{
		TileMapDrawCache& cache = map.RuntimeDrawCache.GetOrCreate();
		const glm::vec2 cellSize = GetCellSize(map);
		const glm::vec4 color = UsableColor(map.Color);
		const TileSet* tileSet = map.RuntimeTileSet.get();
		const uint64_t tileSetVersion = tileSet ? tileSet->GetVersion() : 0;
		const Texture2D* texture = tileSet ? map.RuntimeTexture.get() : nullptr;
		// Each animation's frame now; the quads are built again when one of them moves on.
		std::vector<int> frames;
		if (tileSet && cache.Animated)
		{
			frames.reserve(tileSet->GetAnimations().size());
			for (const auto& [tile, animation] : tileSet->GetAnimations())
				frames.push_back(tileSet->GetShownTile(tile, seconds));
		}
		if (cache.CellsVersion == map.Cells.GetVersion() && cache.TileSetVersion == tileSetVersion && cache.Texture.lock().get() == texture
			&& cache.World == world && cache.CellSize == cellSize && cache.Color == color && cache.EntityID == entityID
			&& (!cache.Animated || frames == cache.AnimationFrames))
			return cache.Vertices;

		cache.CellsVersion = map.Cells.GetVersion();
		cache.TileSetVersion = tileSetVersion;
		cache.Texture = tileSet ? map.RuntimeTexture : nullptr;
		cache.World = world;
		cache.CellSize = cellSize;
		cache.Color = color;
		cache.EntityID = entityID;
		cache.Vertices.clear();
		cache.Animated = tileSet && texture && BuildVertices(map, *tileSet, GetImageSize(map), world, entityID, seconds, cache.Vertices);
		cache.AnimationFrames.clear();
		if (cache.Animated)
		{
			for (const auto& [tile, animation] : tileSet->GetAnimations())
				cache.AnimationFrames.push_back(tileSet->GetShownTile(tile, seconds));
		}
		return cache.Vertices;
	}

	int64_t FillCount(glm::ivec2 a, glm::ivec2 b)
	{
		const int64_t width = std::abs(static_cast<int64_t>(b.x) - a.x) + 1;
		const int64_t height = std::abs(static_cast<int64_t>(b.y) - a.y) + 1;
		return width * height;
	}

	size_t Fill(TileCells& cells, glm::ivec2 a, glm::ivec2 b, int tile)
	{
		if (!TileCells::IsInRange(a) || !TileCells::IsInRange(b) || FillCount(a, b) > MaxFillCells)
			return 0;
		const glm::ivec2 min = glm::min(a, b), max = glm::max(a, b);
		size_t changed = 0;
		for (int y = min.y; y <= max.y; y++)
		{
			for (int x = min.x; x <= max.x; x++)
			{
				if (cells.Set({ x, y }, tile))
					changed++;
			}
		}
		return changed;
	}

	int GetCellTerrain(const TileCells& cells, const TileSet& tileSet, glm::ivec2 cell)
	{
		const int tile = cells.Get(cell);
		return tile < 0 ? -1 : tileSet.GetTerrainBits(tile).Terrain;
	}

	namespace {

		// A terrain's tiles, each with the neighbors it joins (as the terrain's mode counts them), and the
		// best tiles for each set of neighbors, worked out once each.
		class TerrainTiles
		{
		public:
			TerrainTiles(const TileSet& tileSet, int terrain)
				: m_Mode(tileSet.GetTerrains()[static_cast<size_t>(terrain)].Mode)
			{
				for (const auto& [tile, bits] : tileSet.GetAllTerrainBits())
				{
					if (bits.Terrain == terrain)
						m_Tiles.emplace_back(tile, TileTerrain::Normalized(bits.Bits, m_Mode));
				}
			}

			TerrainMode GetMode() const { return m_Mode; }
			bool IsEmpty() const { return m_Tiles.empty(); }

			int Pick(uint8_t joins, glm::ivec2 cell)
			{
				joins = TileTerrain::Normalized(joins, m_Mode);
				std::vector<int>& best = m_Best[joins];
				if (best.empty())
				{
					int bestScore = std::numeric_limits<int>::max();
					for (const auto& [tile, bits] : m_Tiles)
					{
						// A side that doesn't match shows more (a seam along a whole edge) than a corner.
						const uint8_t wrong = static_cast<uint8_t>(bits ^ joins);
						const int score = 3 * std::popcount(static_cast<unsigned>(wrong & TerrainBits::Sides))
							+ std::popcount(static_cast<unsigned>(wrong & ~TerrainBits::Sides & 0xFF));
						if (score < bestScore)
						{
							bestScore = score;
							best.clear();
						}
						if (score == bestScore)
							best.push_back(tile);
					}
				}
				if (best.size() == 1)
					return best.front();
				// The same cell always picks the same variant.
				uint32_t hash = static_cast<uint32_t>(cell.x) * 73856093u ^ static_cast<uint32_t>(cell.y) * 19349663u;
				hash ^= hash >> 13;
				hash *= 0x5bd1e995u;
				hash ^= hash >> 15;
				return best[hash % best.size()];
			}
		private:
			TerrainMode m_Mode;
			std::vector<std::pair<int, uint8_t>> m_Tiles;
			std::array<std::vector<int>, 256> m_Best;
		};

		// Which of a cell's neighbors are of the same terrain.
		uint8_t NeighborJoins(const TileCells& cells, const TileSet& tileSet, glm::ivec2 cell, int terrain)
		{
			uint8_t joins = 0;
			for (int dy = -1; dy <= 1; dy++)
			{
				for (int dx = -1; dx <= 1; dx++)
				{
					const glm::ivec2 neighbor = cell + glm::ivec2(dx, dy);
					if ((dx != 0 || dy != 0) && TileCells::IsInRange(neighbor) && GetCellTerrain(cells, tileSet, neighbor) == terrain)
						joins |= TerrainBits::FromOffset({ dx, dy });
				}
			}
			return joins;
		}

	}

	int PickTerrainTile(const TileSet& tileSet, int terrain, uint8_t joins, glm::ivec2 cell)
	{
		if (terrain < 0 || static_cast<size_t>(terrain) >= tileSet.GetTerrains().size())
			return -1;
		TerrainTiles tiles(tileSet, terrain);
		return tiles.IsEmpty() ? -1 : tiles.Pick(joins, cell);
	}

	size_t PaintTerrain(TileCells& cells, const TileSet& tileSet, std::span<const glm::ivec2> targets, int terrain)
	{
		if (targets.size() > static_cast<size_t>(MaxFillCells))
			return 0;
		const bool erasing = terrain < 0;
		std::map<int, TerrainTiles> terrains;
		const auto tilesOf = [&](int index) -> TerrainTiles&
		{
			auto it = terrains.find(index);
			if (it == terrains.end())
				it = terrains.emplace(index, TerrainTiles(tileSet, index)).first;
			return it->second;
		};
		if (!erasing)
		{
			if (static_cast<size_t>(terrain) >= tileSet.GetTerrains().size() || tilesOf(terrain).IsEmpty())
				return 0;
		}

		// First every target joins the terrain (any of its tiles marks that), then each target and each
		// terrain cell around one picks the tile that fits its neighbors. Each cell touched keeps its tile
		// from before, so it counts as changed only if it ends up different.
		std::map<std::pair<int, int>, int> before;
		const auto touch = [&](glm::ivec2 cell) { before.try_emplace({ cell.y, cell.x }, cells.Get(cell)); };
		std::set<std::pair<int, int>> toPick;
		const int marker = erasing ? -1 : tilesOf(terrain).Pick(0, { 0, 0 });
		for (const glm::ivec2& cell : targets)
		{
			if (!TileCells::IsInRange(cell))
				continue;
			touch(cell);
			if (erasing || GetCellTerrain(cells, tileSet, cell) != terrain)
				cells.Set(cell, marker);
			for (int dy = -1; dy <= 1; dy++)
			{
				for (int dx = -1; dx <= 1; dx++)
				{
					const glm::ivec2 near = cell + glm::ivec2(dx, dy);
					if (TileCells::IsInRange(near) && GetCellTerrain(cells, tileSet, near) >= 0)
						toPick.emplace(near.y, near.x);
				}
			}
		}
		for (const auto& [y, x] : toPick)
		{
			// A neighbor queued here may have been emptied since, as a later target.
			const glm::ivec2 cell(x, y);
			const int cellTerrain = GetCellTerrain(cells, tileSet, cell);
			if (cellTerrain < 0)
				continue;
			touch(cell);
			cells.Set(cell, tilesOf(cellTerrain).Pick(NeighborJoins(cells, tileSet, cell, cellTerrain), cell));
		}
		size_t changed = 0;
		for (const auto& [key, tile] : before)
		{
			if (cells.Get({ key.second, key.first }) != tile)
				changed++;
		}
		return changed;
	}

	std::vector<std::string> SaveCells(const TileCells& cells)
	{
		std::vector<std::string> lines;
		std::string line;
		bool open = false;
		int runY = 0, nextX = 0;
		for (const auto& [key, tile] : cells)
		{
			if (!open || key.first != runY || key.second != nextX)
			{
				if (open)
					lines.push_back(std::move(line));
				line = std::to_string(key.second) + " " + std::to_string(key.first) + ":";
				open = true;
				runY = key.first;
			}
			line += " " + std::to_string(tile);
			nextX = key.second + 1;
		}
		if (open)
			lines.push_back(std::move(line));
		return lines;
	}

	bool LoadCellRun(std::string_view line, TileCells& cells)
	{
		// Whole numbers only, each within int range; 'position' moves past it and any spaces after.
		auto readNumber = [&](size_t& position, long long& value)
		{
			while (position < line.size() && line[position] == ' ')
				position++;
			const char* first = line.data() + position;
			const char* last = line.data() + line.size();
			const std::from_chars_result result = std::from_chars(first, last, value);
			if (result.ec != std::errc() || value < INT_MIN || value > INT_MAX)
				return false;
			position += static_cast<size_t>(result.ptr - first);
			return true;
		};

		size_t position = 0;
		long long x = 0, y = 0;
		if (!readNumber(position, x) || !readNumber(position, y))
			return false;
		while (position < line.size() && line[position] == ' ')
			position++;
		if (position >= line.size() || line[position] != ':')
			return false;
		position++;

		std::vector<int> tiles;
		while (true)
		{
			while (position < line.size() && line[position] == ' ')
				position++;
			if (position >= line.size())
				break;
			long long tile = 0;
			if (!readNumber(position, tile) || tile < 0 || tile >= TileSet::MaxTiles)
				return false;
			tiles.push_back(static_cast<int>(tile));
		}
		const glm::ivec2 first(static_cast<int>(x), static_cast<int>(y));
		if (tiles.empty() || !TileCells::IsInRange(first)
			|| static_cast<long long>(first.x) + static_cast<long long>(tiles.size()) - 1 > TileCells::MaxCoordinate)
			return false;
		for (size_t i = 0; i < tiles.size(); i++)
			cells.Set({ first.x + static_cast<int>(i), first.y }, tiles[i]);
		return true;
	}

	std::vector<glm::ivec4> CollisionRectangles(const TileCells& cells, const TileSet& tileSet, TileCollision collision)
	{
		std::vector<glm::ivec4> rectangles;
		// Rectangles still growing upward, by their run (first and last x): their first and last row.
		std::map<std::pair<int, int>, glm::ivec2> open;
		std::vector<std::pair<int, int>> runs;

		auto finishRow = [&](int y)
		{
			std::map<std::pair<int, int>, glm::ivec2> next;
			for (const std::pair<int, int>& run : runs)
			{
				auto it = open.find(run);
				if (it != open.end() && it->second.y == y - 1)
				{
					next[run] = { it->second.x, y };
					open.erase(it);
				}
				else
					next[run] = { y, y };
			}
			for (const auto& [run, rows] : open)
				rectangles.emplace_back(run.first, rows.x, run.second - run.first + 1, rows.y - rows.x + 1);
			open = std::move(next);
			runs.clear();
		};

		bool anyRow = false;
		int row = 0;
		for (const auto& [key, tile] : cells)
		{
			if (tileSet.GetCollision(tile) != collision)
				continue;
			const int y = key.first, x = key.second;
			if (anyRow && y != row)
				finishRow(row);
			anyRow = true;
			row = y;
			if (!runs.empty() && runs.back().second == x - 1)
				runs.back().second = x;
			else
				runs.emplace_back(x, x);
		}
		if (anyRow)
			finishRow(row);
		for (const auto& [run, rows] : open)
			rectangles.emplace_back(run.first, rows.x, run.second - run.first + 1, rows.y - rows.x + 1);
		return rectangles;
	}

}
