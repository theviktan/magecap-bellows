#include "bwpch.h"
#include "Bellows/Scene/TileSet.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>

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
			case TileCollision::Platform:	return "Platform";
		}
		return "None";
	}

	std::optional<TileCollision> TileCollisionFromString(std::string_view text)
	{
		if (text == "None") return TileCollision::None;
		if (text == "Solid") return TileCollision::Solid;
		if (text == "Platform") return TileCollision::Platform;
		return std::nullopt;
	}

	namespace TerrainBits {

		namespace {

			struct Named
			{
				uint8_t Bit;
				const char* Name;
				glm::ivec2 Offset;	// Up is +y, as in a TileMap
			};

			constexpr std::array<Named, 8> c_Bits = { {
				{ N, "N", { 0, 1 } }, { NE, "NE", { 1, 1 } }, { E, "E", { 1, 0 } }, { SE, "SE", { 1, -1 } },
				{ S, "S", { 0, -1 } }, { SW, "SW", { -1, -1 } }, { W, "W", { -1, 0 } }, { NW, "NW", { -1, 1 } },
			} };

		}

		uint8_t FromOffset(glm::ivec2 offset)
		{
			for (const Named& named : c_Bits)
			{
				if (named.Offset == offset)
					return named.Bit;
			}
			return 0;
		}

		const char* ToString(uint8_t bit)
		{
			for (const Named& named : c_Bits)
			{
				if (named.Bit == bit)
					return named.Name;
			}
			return nullptr;
		}

		std::optional<uint8_t> FromString(std::string_view text)
		{
			for (const Named& named : c_Bits)
			{
				if (text == named.Name)
					return named.Bit;
			}
			return std::nullopt;
		}

	}

	const char* TerrainModeToString(TerrainMode mode)
	{
		switch (mode)
		{
			case TerrainMode::Sides:			return "Sides";
			case TerrainMode::CornersAndSides:	return "CornersAndSides";
		}
		return "CornersAndSides";
	}

	std::optional<TerrainMode> TerrainModeFromString(std::string_view text)
	{
		if (text == "Sides") return TerrainMode::Sides;
		if (text == "CornersAndSides") return TerrainMode::CornersAndSides;
		return std::nullopt;
	}

	uint8_t TileTerrain::Normalized(uint8_t bits, TerrainMode mode)
	{
		uint8_t sides = bits & TerrainBits::Sides;
		if (mode == TerrainMode::Sides)
			return sides;
		using namespace TerrainBits;
		uint8_t corners = 0;
		if ((bits & NE) && (sides & N) && (sides & E)) corners |= NE;
		if ((bits & SE) && (sides & S) && (sides & E)) corners |= SE;
		if ((bits & SW) && (sides & S) && (sides & W)) corners |= SW;
		if ((bits & NW) && (sides & N) && (sides & W)) corners |= NW;
		return static_cast<uint8_t>(sides | corners);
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

	int TileSet::FindTerrain(std::string_view name) const
	{
		for (size_t index = 0; index < m_Terrains.size(); index++)
		{
			if (m_Terrains[index].Name == name)
				return static_cast<int>(index);
		}
		return -1;
	}

	bool TileSet::IsUsableTerrainName(std::string_view name, size_t except) const
	{
		if (name.empty() || name.size() > TileTerrain::MaxNameLength)
			return false;
		const int existing = FindTerrain(name);
		return existing < 0 || static_cast<size_t>(existing) == except;
	}

	bool TileSet::AddTerrain(TileTerrain terrain)
	{
		if (m_Terrains.size() >= MaxTerrains || !IsUsableTerrainName(terrain.Name, m_Terrains.size()))
			return false;
		terrain.Color = glm::clamp(terrain.Color, glm::vec3(0.0f), glm::vec3(1.0f));
		m_Terrains.push_back(std::move(terrain));
		Changed();
		return true;
	}

	bool TileSet::SetTerrain(size_t index, TileTerrain terrain)
	{
		if (index >= m_Terrains.size() || !IsUsableTerrainName(terrain.Name, index))
			return false;
		terrain.Color = glm::clamp(terrain.Color, glm::vec3(0.0f), glm::vec3(1.0f));
		if (terrain == m_Terrains[index])
			return true;
		m_Terrains[index] = std::move(terrain);
		Changed();
		return true;
	}

	void TileSet::RemoveTerrain(size_t index)
	{
		if (index >= m_Terrains.size())
			return;
		m_Terrains.erase(m_Terrains.begin() + static_cast<std::ptrdiff_t>(index));
		for (auto it = m_TerrainBits.begin(); it != m_TerrainBits.end();)
		{
			if (it->second.Terrain == static_cast<int>(index))
				it = m_TerrainBits.erase(it);
			else
			{
				if (it->second.Terrain > static_cast<int>(index))
					it->second.Terrain--;
				++it;
			}
		}
		Changed();
	}

	std::string TileSet::MakeUniqueTerrainName(std::string_view base) const
	{
		std::string start(base.empty() ? std::string_view("Terrain") : base);
		if (start.size() > TileTerrain::MaxNameLength - 8)
			start.resize(TileTerrain::MaxNameLength - 8);
		if (FindTerrain(start) < 0)
			return start;
		for (size_t number = 2;; number++)
		{
			std::string name = start + " " + std::to_string(number);
			if (FindTerrain(name) < 0)
				return name;
		}
	}

	TileTerrainBits TileSet::GetTerrainBits(int tile) const
	{
		auto it = m_TerrainBits.find(tile);
		return it != m_TerrainBits.end() ? it->second : TileTerrainBits();
	}

	void TileSet::SetTerrainBits(int tile, TileTerrainBits bits)
	{
		if (tile < 0 || tile >= MaxTiles)
			return;
		if (bits.Terrain < 0 || static_cast<size_t>(bits.Terrain) >= m_Terrains.size())
			bits = TileTerrainBits();
		if (GetTerrainBits(tile) == bits)
			return;
		if (bits.Terrain < 0)
			m_TerrainBits.erase(tile);
		else
			m_TerrainBits[tile] = bits;
		Changed();
	}

	const TileAnimation* TileSet::GetAnimation(int tile) const
	{
		auto it = m_Animations.find(tile);
		return it != m_Animations.end() ? &it->second : nullptr;
	}

	void TileSet::SetAnimation(int tile, TileAnimation animation)
	{
		if (tile < 0 || tile >= MaxTiles)
			return;
		std::erase_if(animation.Frames, [](int frame) { return frame < 0 || frame >= MaxTiles; });
		if (animation.Frames.size() > TileAnimation::MaxFrames)
			animation.Frames.resize(TileAnimation::MaxFrames);
		animation.Fps = std::isfinite(animation.Fps) ? std::clamp(animation.Fps, TileAnimation::MinFps, TileAnimation::MaxFps) : 6.0f;
		const TileAnimation* current = GetAnimation(tile);
		if (animation.Frames.empty())
		{
			if (!current)
				return;
			m_Animations.erase(tile);
		}
		else
		{
			if (current && *current == animation)
				return;
			m_Animations[tile] = std::move(animation);
		}
		Changed();
	}

	int TileSet::GetShownTile(int tile, double seconds) const
	{
		const TileAnimation* animation = GetAnimation(tile);
		if (!animation || animation->Frames.empty() || !std::isfinite(seconds))
			return tile;
		const double frames = static_cast<double>(animation->Frames.size());
		const double position = std::fmod(std::max(seconds, 0.0) * static_cast<double>(animation->Fps), frames);
		return animation->Frames[std::min(static_cast<size_t>(position), animation->Frames.size() - 1)];
	}

	SheetGrid TileSet::GetSheetGrid() const
	{
		SheetGrid grid;
		grid.CellSize = m_TileSize;
		grid.Margin = m_Margin;
		grid.Spacing = m_Spacing;
		return grid;
	}

	glm::ivec2 TileSet::GetGrid(glm::ivec2 imageSize) const
	{
		return GetSheetGrid().GetGrid(imageSize);
	}

	int TileSet::GetTileCount(glm::ivec2 imageSize) const
	{
		return GetSheetGrid().GetCellCount(imageSize, MaxTiles);
	}

	std::optional<glm::ivec4> TileSet::GetTileRect(int tile, glm::ivec2 imageSize) const
	{
		return GetSheetGrid().GetCellRect(tile, imageSize, MaxTiles);
	}

	Json TileSet::ToJson() const
	{
		Json json;
		json["Texture"] = m_TexturePath;
		json["TileSize"] = ToJsonPair(m_TileSize);
		json["Margin"] = ToJsonPair(m_Margin);
		json["Spacing"] = ToJsonPair(m_Spacing);
		json["Filter"] = TextureFilterToString(m_Filter);
		Json terrains = Json::array();
		for (const TileTerrain& terrain : m_Terrains)
		{
			terrains.push_back({ { "Name", terrain.Name }, { "Mode", TerrainModeToString(terrain.Mode) },
				{ "Color", Json::array({ terrain.Color.r, terrain.Color.g, terrain.Color.b }) } });
		}
		json["Terrains"] = std::move(terrains);

		// One entry per tile with anything set, in tile order.
		std::map<int, Json> entries;
		for (const auto& [tile, collision] : m_Collisions)
			entries[tile]["Collision"] = TileCollisionToString(collision);
		for (const auto& [tile, bits] : m_TerrainBits)
		{
			Json names = Json::array();
			for (int bit = 0; bit < 8; bit++)
			{
				if (bits.Bits & (1 << bit))
					names.push_back(TerrainBits::ToString(static_cast<uint8_t>(1 << bit)));
			}
			entries[tile]["Terrain"] = m_Terrains[static_cast<size_t>(bits.Terrain)].Name;
			entries[tile]["Joins"] = std::move(names);
		}
		for (const auto& [tile, animation] : m_Animations)
			entries[tile]["Animation"] = { { "Frames", animation.Frames }, { "Fps", animation.Fps } };
		Json tiles = Json::array();
		for (auto& [tile, entry] : entries)
		{
			entry["Tile"] = tile;
			tiles.push_back(std::move(entry));
		}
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

		// Terrains come first: tiles name them.
		auto terrains = json.find("Terrains");
		if (terrains != json.end() && terrains->is_array())
		{
			for (const Json& entry : *terrains)
			{
				TileTerrain terrain;
				std::string mode;
				JsonRead(entry, "Name", terrain.Name);
				JsonRead(entry, "Mode", mode);
				JsonRead(entry, "Color", terrain.Color);
				const std::optional<TerrainMode> parsedMode = TerrainModeFromString(mode);
				if (parsedMode)
					terrain.Mode = *parsedMode;
				if ((!parsedMode && !mode.empty()) || !set->AddTerrain(std::move(terrain)))
					JsonReadIssues::Report(json, "Terrains");
			}
		}
		else if (terrains != json.end())
			JsonReadIssues::Report(json, "Terrains");

		auto tiles = json.find("Tiles");
		if (tiles != json.end() && tiles->is_array())
		{
			for (const Json& entry : *tiles)
			{
				double tileNumber = -1.0;
				JsonRead(entry, "Tile", tileNumber);
				if (!entry.is_object() || tileNumber < 0.0 || tileNumber >= MaxTiles || tileNumber != std::floor(tileNumber))
				{
					JsonReadIssues::Report(json, "Tiles");
					continue;
				}
				const int tile = static_cast<int>(tileNumber);

				std::string collision;
				JsonRead(entry, "Collision", collision);
				if (const std::optional<TileCollision> parsed = TileCollisionFromString(collision))
					set->SetCollision(tile, *parsed);
				else if (!collision.empty())
					JsonReadIssues::Report(json, "Tiles");

				std::string terrain;
				JsonRead(entry, "Terrain", terrain);
				if (!terrain.empty())
				{
					TileTerrainBits bits;
					bits.Terrain = set->FindTerrain(terrain);
					bool usable = bits.Terrain >= 0;
					if (auto joins = entry.find("Joins"); joins != entry.end())
					{
						usable = usable && joins->is_array();
						for (const Json& name : usable ? *joins : Json::array())
						{
							const std::optional<uint8_t> bit = name.is_string() ? TerrainBits::FromString(name.get<std::string>()) : std::nullopt;
							if (bit)
								bits.Bits |= *bit;
							else
								usable = false;
						}
					}
					if (usable)
						set->SetTerrainBits(tile, bits);
					else
						JsonReadIssues::Report(json, "Tiles");
				}

				if (auto animation = entry.find("Animation"); animation != entry.end())
				{
					TileAnimation read;
					bool usable = animation->is_object();
					JsonRead(*animation, "Fps", read.Fps);
					auto frames = usable ? animation->find("Frames") : animation->end();
					usable = usable && frames != animation->end() && frames->is_array() && frames->size() <= TileAnimation::MaxFrames;
					for (const Json& frame : usable ? *frames : Json::array())
					{
						if (!frame.is_number() || frame.get<double>() < 0.0 || frame.get<double>() >= MaxTiles || frame.get<double>() != std::floor(frame.get<double>()))
						{
							usable = false;
							break;
						}
						read.Frames.push_back(frame.get<int>());
					}
					if (usable && !read.Frames.empty())
						set->SetAnimation(tile, std::move(read));
					else
						JsonReadIssues::Report(json, "Tiles");
				}
			}
		}
		else if (tiles != json.end())
			JsonReadIssues::Report(json, "Tiles");
		return set;
	}

}
