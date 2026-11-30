#include "bwpch.h"
#include "Bellows/Scene/TileMapSystem.h"

#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Renderer/Texture.h"

#include <charconv>
#include <climits>
#include <map>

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

	void BuildVertices(const TileMapComponent& map, const TileSet& tileSet, glm::ivec2 imageSize, const glm::mat4& world,
		uint32_t entityID, std::vector<SpriteVertex>& out)
	{
		if (imageSize.x < 1 || imageSize.y < 1)
			return;
		const glm::vec2 cellSize = GetCellSize(map);
		const glm::vec4 color = UsableColor(map.Color);
		const glm::vec2 image(imageSize);
		out.reserve(out.size() + map.Cells.Count() * 6);
		for (const auto& [key, tile] : map.Cells)
		{
			const std::optional<glm::ivec4> rect = tileSet.GetTileRect(tile, imageSize);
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
	}

	const std::vector<SpriteVertex>& GetVertices(TileMapComponent& map, const glm::mat4& world, uint32_t entityID)
	{
		TileMapDrawCache& cache = map.RuntimeDrawCache.GetOrCreate();
		const glm::vec2 cellSize = GetCellSize(map);
		const glm::vec4 color = UsableColor(map.Color);
		const TileSet* tileSet = map.RuntimeTileSet.get();
		const uint64_t tileSetVersion = tileSet ? tileSet->GetVersion() : 0;
		const Texture2D* texture = tileSet ? map.RuntimeTexture.get() : nullptr;
		if (cache.CellsVersion == map.Cells.GetVersion() && cache.TileSetVersion == tileSetVersion && cache.Texture == texture
			&& cache.World == world && cache.CellSize == cellSize && cache.Color == color && cache.EntityID == entityID)
			return cache.Vertices;

		cache.CellsVersion = map.Cells.GetVersion();
		cache.TileSetVersion = tileSetVersion;
		cache.Texture = texture;
		cache.World = world;
		cache.CellSize = cellSize;
		cache.Color = color;
		cache.EntityID = entityID;
		cache.Vertices.clear();
		if (tileSet && texture)
			BuildVertices(map, *tileSet, GetImageSize(map), world, entityID, cache.Vertices);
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

	std::vector<glm::ivec4> SolidRectangles(const TileCells& cells, const TileSet& tileSet)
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
			if (tileSet.GetCollision(tile) != TileCollision::Solid)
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
