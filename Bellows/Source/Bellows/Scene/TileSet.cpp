#include "bwpch.h"
#include "Bellows/Scene/TileSet.h"

#include <atomic>

namespace Bellows {

	namespace {

		uint64_t NextVersion()
		{
			static std::atomic<uint64_t> s_Counter = 0;
			return ++s_Counter;
		}

		Json ToJsonPair(glm::ivec2 value)
		{
			return Json::array({ value.x, value.y });
		}

		// A pair of whole numbers; anything else is reported and 'value' is kept.
		void ReadPair(const Json& json, const char* key, glm::ivec2& value)
		{
			glm::vec2 read(value);
			JsonRead(json, key, read);
			value = glm::ivec2(glm::round(glm::clamp(read, glm::vec2(-1e7f), glm::vec2(1e7f))));
		}

	}

	const char* TileCollisionToString(TileCollision collision)
	{
		switch (collision)
		{
			case TileCollision::None:	return "None";
			case TileCollision::Solid:	return "Solid";
		}
		return "None";
	}

	std::optional<TileCollision> TileCollisionFromString(std::string_view text)
	{
		if (text == "None") return TileCollision::None;
		if (text == "Solid") return TileCollision::Solid;
		return std::nullopt;
	}

	TileSet::TileSet()
		: m_Version(NextVersion())
	{
	}

	void TileSet::Changed()
	{
		m_Version = NextVersion();
	}

	void TileSet::SetTexturePath(const std::string& path)
	{
		if (path == m_TexturePath)
			return;
		m_TexturePath = path;
		Changed();
	}

	void TileSet::SetTileSize(glm::ivec2 size)
	{
		size = glm::clamp(size, glm::ivec2(1), glm::ivec2(MaxTileSize));
		if (size == m_TileSize)
			return;
		m_TileSize = size;
		Changed();
	}

	void TileSet::SetMargin(glm::ivec2 margin)
	{
		margin = glm::clamp(margin, glm::ivec2(0), glm::ivec2(MaxGap));
		if (margin == m_Margin)
			return;
		m_Margin = margin;
		Changed();
	}

	void TileSet::SetSpacing(glm::ivec2 spacing)
	{
		spacing = glm::clamp(spacing, glm::ivec2(0), glm::ivec2(MaxGap));
		if (spacing == m_Spacing)
			return;
		m_Spacing = spacing;
		Changed();
	}

	void TileSet::SetFilter(TextureFilter filter)
	{
		if (filter == m_Filter)
			return;
		m_Filter = filter;
		Changed();
	}

	TileCollision TileSet::GetCollision(int tile) const
	{
		auto it = m_Collisions.find(tile);
		return it != m_Collisions.end() ? it->second : TileCollision::None;
	}

	void TileSet::SetCollision(int tile, TileCollision collision)
	{
		if (tile < 0 || tile >= MaxTiles || GetCollision(tile) == collision)
			return;
		if (collision == TileCollision::None)
			m_Collisions.erase(tile);
		else
			m_Collisions[tile] = collision;
		Changed();
	}

	glm::ivec2 TileSet::GetGrid(glm::ivec2 imageSize) const
	{
		// n tiles take n * size + (n - 1) * spacing pixels between the margins.
		const glm::ivec2 inside = imageSize - 2 * m_Margin + m_Spacing;
		const glm::ivec2 step = m_TileSize + m_Spacing;
		if (inside.x < step.x || inside.y < step.y)
			return glm::ivec2(0);
		return inside / step;
	}

	int TileSet::GetTileCount(glm::ivec2 imageSize) const
	{
		const glm::ivec2 grid = GetGrid(imageSize);
		return static_cast<int>(std::min<int64_t>(static_cast<int64_t>(grid.x) * grid.y, MaxTiles));
	}

	std::optional<glm::ivec4> TileSet::GetTileRect(int tile, glm::ivec2 imageSize) const
	{
		if (tile < 0 || tile >= GetTileCount(imageSize))
			return std::nullopt;
		const int columns = GetGrid(imageSize).x;
		const glm::ivec2 cell(tile % columns, tile / columns);
		const glm::ivec2 corner = m_Margin + cell * (m_TileSize + m_Spacing);
		return glm::ivec4(corner, m_TileSize);
	}

	Json TileSet::ToJson() const
	{
		Json json;
		json["Texture"] = m_TexturePath;
		json["TileSize"] = ToJsonPair(m_TileSize);
		json["Margin"] = ToJsonPair(m_Margin);
		json["Spacing"] = ToJsonPair(m_Spacing);
		json["Filter"] = TextureFilterToString(m_Filter);
		Json tiles = Json::array();
		for (const auto& [tile, collision] : m_Collisions)
			tiles.push_back({ { "Tile", tile }, { "Collision", TileCollisionToString(collision) } });
		json["Tiles"] = std::move(tiles);
		return json;
	}

	Ref<TileSet> TileSet::FromJson(const Json& json)
	{
		if (!json.is_object())
			return nullptr;
		Ref<TileSet> set = CreateRef<TileSet>();
		std::string texture;
		JsonRead(json, "Texture", texture);
		set->SetTexturePath(texture);
		glm::ivec2 size = set->m_TileSize, margin = set->m_Margin, spacing = set->m_Spacing;
		ReadPair(json, "TileSize", size);
		ReadPair(json, "Margin", margin);
		ReadPair(json, "Spacing", spacing);
		set->SetTileSize(size);
		set->SetMargin(margin);
		set->SetSpacing(spacing);
		std::string filter;
		JsonRead(json, "Filter", filter);
		if (const std::optional<TextureFilter> parsed = TextureFilterFromString(filter))
			set->SetFilter(*parsed);
		else if (!filter.empty())
			JsonReadIssues::Report(json, "Filter");

		auto tiles = json.find("Tiles");
		if (tiles != json.end() && tiles->is_array())
		{
			for (const Json& entry : *tiles)
			{
				double tile = -1.0;
				std::string collision;
				JsonRead(entry, "Tile", tile);
				JsonRead(entry, "Collision", collision);
				const std::optional<TileCollision> parsed = TileCollisionFromString(collision);
				if (!parsed || tile < 0.0 || tile >= MaxTiles || tile != std::floor(tile))
				{
					JsonReadIssues::Report(json, "Tiles");
					continue;
				}
				set->SetCollision(static_cast<int>(tile), *parsed);
			}
		}
		else if (tiles != json.end())
			JsonReadIssues::Report(json, "Tiles");
		return set;
	}

}
