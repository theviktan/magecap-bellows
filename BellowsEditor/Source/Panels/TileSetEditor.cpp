#include "TileSetEditor.h"

#include "EditorTheme.h"
#include "EditorUI.h"
#include "IconsLucide.h"
#include "TileGrid.h"

#include "Bellows/Asset/AssetManager.h"
#include "Bellows/ImGui/ImGuiRenderer.h"

#include <imgui.h>
#include <imgui_stdlib.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <optional>
#include <string>

namespace Bellows {

	namespace {

		ImU32 TerrainColor(const TileTerrain& terrain, int alpha)
		{
			return ImGui::ColorConvertFloat4ToU32(ImVec4(terrain.Color.r, terrain.Color.g, terrain.Color.b, static_cast<float>(alpha) / 255.0f));
		}

		// A tile's 3 x 3 regions: the middle is the tile itself, the rest its neighbors (x, y from the top-left).
		ImVec2 RegionMin(glm::vec2 min, glm::vec2 third, int x, int y)
		{
			return ImVec2(min.x + third.x * static_cast<float>(x), min.y + third.y * static_cast<float>(y));
		}

		// The neighbor bit of a region (0 for the middle); regions run top to bottom, and up is +y.
		uint8_t RegionBit(int x, int y)
		{
			return TerrainBits::FromOffset({ x - 1, 1 - y });
		}

		std::string JoinsText(uint8_t bits)
		{
			std::string text;
			for (int bit = 0; bit < 8; bit++)
			{
				if (bits & (1 << bit))
					text += (text.empty() ? "" : ", ") + std::string(TerrainBits::ToString(static_cast<uint8_t>(1 << bit)));
			}
			return text.empty() ? std::string("nothing") : text;
		}

		// Clicking a tile in Collision mode steps it through these, round and round.
		TileCollision NextCollision(TileCollision collision)
		{
			switch (collision)
			{
				case TileCollision::None:		return TileCollision::Solid;
				case TileCollision::Solid:		return TileCollision::Platform;
				case TileCollision::Platform:	return TileCollision::None;
			}
			return TileCollision::None;
		}

		const char* CollisionText(TileCollision collision)
		{
			switch (collision)
			{
				case TileCollision::None:		return "passable";
				case TileCollision::Solid:		return "solid";
				case TileCollision::Platform:	return "a one-way platform";
			}
			return "passable";
		}

	}

	bool TileSetEditor::Draw(TileSet& tileSet)
	{
		if (m_Shown != &tileSet)
		{
			m_Shown = &tileSet;
			m_Terrain = 0;
			m_AnimatedTile = -1;
			m_NameEditTerrain = -1;
			m_NameRefused = false;
		}
		const Ref<Texture2D> texture = tileSet.GetTexturePath().empty() ? nullptr : AssetManager::GetTexture(tileSet.GetTexturePath(), TextureColorSpace::Linear);
		if (!texture)
		{
			UI::TextMuted("Choose an image to cut into tiles.");
			return false;
		}

		// What clicks on the tiles do.
		struct ModeButton
		{
			Mode Value;
			const char* Label;
			const char* Tooltip;
		};
		static constexpr ModeButton c_Modes[] = {
			{ Mode::Collision, ICON_SQUARE "  Collision", "Click tiles to make them solid (they block 2D bodies), one-way platforms or passable" },
			{ Mode::Terrains, ICON_MOUNTAIN "  Terrains", "Tiles a Tile Map picks by their neighbors when you paint a terrain" },
			{ Mode::Animation, ICON_FILM "  Animation", "Tiles that show other tiles in turn (water, torches)" },
		};
		for (const ModeButton& button : c_Modes)
		{
			// Buttons that don't fit on the line go on the next one.
			const float width = ImGui::CalcTextSize(button.Label).x + ImGui::GetStyle().FramePadding.x * 2.0f;
			if (&button != &c_Modes[0])
			{
				if (ImGui::GetContentRegionAvail().x >= width)
					ImGui::SameLine();
			}
			const bool chosen = m_Mode == button.Value;
			if (chosen)
				ImGui::PushStyleColor(ImGuiCol_Button, Theme::ToVec4(Theme::WithAlpha(Theme::Accent, 90)));
			if (ImGui::Button(button.Label))
				m_Mode = button.Value;
			if (chosen)
				ImGui::PopStyleColor();
			ImGui::SetItemTooltip("%s", button.Tooltip);
		}

		bool changed = false;
		const glm::ivec2 image(static_cast<int>(texture->GetWidth()), static_cast<int>(texture->GetHeight()));
		const int count = tileSet.GetTileCount(image);
		if (m_Mode == Mode::Terrains)
			changed |= DrawTerrainList(tileSet);

		ImGui::PushFont(Theme::GetFonts().Regular, 0.0f);
		ImGui::PushStyleColor(ImGuiCol_Text, Theme::ToVec4(Theme::TextDisabled));
		if (m_Mode == Mode::Collision)
		{
			int solid = 0, platforms = 0;
			for (const auto& [tile, collision] : tileSet.GetCollisions())
			{
				solid += tile < count && collision == TileCollision::Solid;
				platforms += tile < count && collision == TileCollision::Platform;
			}
			ImGui::TextWrapped("%d tiles, %d solid, %d %s. Click a tile to change it: passable, then solid, then a "
				"one-way platform (bodies land on its top and pass through it from below).", count, solid, platforms,
				platforms == 1 ? "platform" : "platforms");
		}
		else if (m_Mode == Mode::Terrains && !tileSet.GetTerrains().empty())
			ImGui::TextWrapped("Click a tile's middle to put it in the chosen terrain (or take it out); click its edges and corners "
				"to mark the neighbors it joins up with.");
		else if (m_Mode == Mode::Animation)
			ImGui::TextWrapped("Click a tile to animate it; Shift+click another tile to add it as a frame.");
		ImGui::PopStyleColor();
		ImGui::PopFont();

		const float scale = UI::FitTileGridScale(glm::vec2(image), glm::vec2(ImGui::GetContentRegionAvail().x, 0.0f));
		const std::vector<TileTerrain>& terrains = tileSet.GetTerrains();
		m_Terrain = std::clamp(m_Terrain, 0, std::max(static_cast<int>(terrains.size()) - 1, 0));
		const ImVec2 mouse = ImGui::GetMousePos();
		int regionTile = -1, regionX = 1, regionY = 1;	// The terrain region under the mouse

		UI::TileGridResult grid;
		if (m_Mode == Mode::Collision)
			grid = UI::TileGrid("##TileSetTiles", tileSet, *texture, scale, -1, UI::SolidMarks::TintAndBadge);
		else if (m_Mode == Mode::Terrains)
		{
			grid = UI::CellGrid("##TileSetTerrains", tileSet.GetSheetGrid(), TileSet::MaxTiles, *texture, scale, -1,
				[&](int tile, glm::vec2 min, glm::vec2 max)
				{
					ImDrawList* drawList = ImGui::GetWindowDrawList();
					const glm::vec2 third = (max - min) / 3.0f;
					const TileTerrainBits bits = tileSet.GetTerrainBits(tile);
					if (bits.Terrain >= 0)
					{
						// The chosen terrain's marks are strong; other terrains' are faint.
						const TileTerrain& terrain = terrains[static_cast<size_t>(bits.Terrain)];
						const ImU32 color = TerrainColor(terrain, bits.Terrain == m_Terrain ? 165 : 70);
						for (int y = 0; y < 3; y++)
						{
							for (int x = 0; x < 3; x++)
							{
								const uint8_t bit = RegionBit(x, y);
								if (bit == 0 || (bits.Bits & bit))
								{
									const ImVec2 a = RegionMin(min, third, x, y);
									drawList->AddRectFilled(a, ImVec2(a.x + third.x, a.y + third.y), color);
								}
							}
						}
					}
					if (mouse.x >= min.x && mouse.x < max.x && mouse.y >= min.y && mouse.y < max.y && !terrains.empty())
					{
						regionTile = tile;
						regionX = std::clamp(static_cast<int>((mouse.x - min.x) / third.x), 0, 2);
						regionY = std::clamp(static_cast<int>((mouse.y - min.y) / third.y), 0, 2);
						const bool corner = regionX != 1 && regionY != 1;
						// Corners don't count in a sides-only terrain, so they can't be marked.
						if (!(corner && terrains[static_cast<size_t>(m_Terrain)].Mode == TerrainMode::Sides))
						{
							const ImVec2 a = RegionMin(min, third, regionX, regionY);
							drawList->AddRect(a, ImVec2(a.x + third.x, a.y + third.y), Theme::Text, 0.0f, 1.5f * Theme::GetScale());
						}
					}
				});
		}
		else
		{
			grid = UI::CellGrid("##TileSetAnimation", tileSet.GetSheetGrid(), TileSet::MaxTiles, *texture, scale, m_AnimatedTile,
				[&](int tile, glm::vec2 min, glm::vec2 max)
				{
					ImDrawList* drawList = ImGui::GetWindowDrawList();
					if (tileSet.GetAnimation(tile))
					{
						// A small film mark on animated tiles.
						const float badge = std::clamp((max.x - min.x) * 0.3f, 4.0f, 10.0f * Theme::GetScale());
						drawList->AddTriangleFilled(ImVec2(min.x, max.y - badge), ImVec2(min.x, max.y), ImVec2(min.x + badge, max.y), Theme::Accent);
					}
					// The selected tile's frames are numbered where they are.
					if (const TileAnimation* animation = m_AnimatedTile >= 0 ? tileSet.GetAnimation(m_AnimatedTile) : nullptr)
					{
						for (size_t frame = 0; frame < animation->Frames.size(); frame++)
						{
							if (animation->Frames[frame] != tile)
								continue;
							char number[24];
							std::snprintf(number, sizeof(number), "%zu", frame + 1);
							const ImVec2 size = ImGui::CalcTextSize(number);
							drawList->AddRectFilled(ImVec2(min.x, min.y), ImVec2(min.x + size.x + 4.0f, min.y + size.y), Theme::AccentMuted);
							drawList->AddText(ImVec2(min.x + 2.0f, min.y), Theme::SelectionText, number);
							break;
						}
					}
				});
		}

		if (m_Mode == Mode::Collision)
		{
			if (grid.Hovered >= 0)
			{
				const TileCollision now = tileSet.GetCollision(grid.Hovered);
				// Tiles are shown counted from 1, as ForgeScript counts them; files and Python keep counting from 0.
				ImGui::SetTooltip("Tile %d: %s (click to make it %s)", grid.Hovered + 1, CollisionText(now), CollisionText(NextCollision(now)));
			}
			if (grid.Clicked >= 0)
			{
				tileSet.SetCollision(grid.Clicked, NextCollision(tileSet.GetCollision(grid.Clicked)));
				changed = true;
			}
		}
		else if (m_Mode == Mode::Terrains && regionTile >= 0)
		{
			const TileTerrainBits bits = tileSet.GetTerrainBits(regionTile);
			const TileTerrain& chosen = terrains[static_cast<size_t>(m_Terrain)];
			const uint8_t bit = RegionBit(regionX, regionY);
			const bool cornerOfSides = bit != 0 && !(bit & TerrainBits::Sides) && chosen.Mode == TerrainMode::Sides;
			const std::string now = bits.Terrain >= 0
				? terrains[static_cast<size_t>(bits.Terrain)].Name + ", joining " + JoinsText(bits.Bits) : std::string("no terrain");
			std::string action;
			if (bit == 0)
				action = bits.Terrain == m_Terrain ? "Click to take it out of " + chosen.Name : "Click to put it in " + chosen.Name;
			else if (cornerOfSides)
				action = chosen.Name + " counts sides only, so corners aren't marked";
			else
				action = std::string("Click to ") + (bits.Terrain == m_Terrain && (bits.Bits & bit) ? "stop it joining " : "make it join ")
					+ TerrainBits::ToString(bit);
			ImGui::SetTooltip("Tile %d: %s\n%s", regionTile + 1, now.c_str(), action.c_str());
			if (grid.Clicked == regionTile && !cornerOfSides)
			{
				TileTerrainBits next = bits;
				if (bit == 0)
					next = bits.Terrain == m_Terrain ? TileTerrainBits() : TileTerrainBits { m_Terrain, 0 };
				else if (bits.Terrain != m_Terrain)
					next = { m_Terrain, bit };
				else
					next.Bits = static_cast<uint8_t>(bits.Bits ^ bit);
				tileSet.SetTerrainBits(regionTile, next);
				changed = true;
			}
		}
		else if (m_Mode == Mode::Animation)
		{
			if (grid.Hovered >= 0)
			{
				const TileAnimation* animation = tileSet.GetAnimation(grid.Hovered);
				ImGui::SetTooltip("Tile %d%s", grid.Hovered + 1, animation ? " (animated)" : "");
			}
			if (grid.Clicked >= 0)
			{
				if (ImGui::GetIO().KeyShift && m_AnimatedTile >= 0)
				{
					// Shift+click adds a frame (the tile itself comes first when it wasn't animated yet).
					TileAnimation animation;
					if (const TileAnimation* current = tileSet.GetAnimation(m_AnimatedTile))
						animation = *current;
					else
						animation.Frames.push_back(m_AnimatedTile);
					if (animation.Frames.size() < TileAnimation::MaxFrames)
					{
						animation.Frames.push_back(grid.Clicked);
						tileSet.SetAnimation(m_AnimatedTile, animation);
						changed = true;
					}
				}
				else
					m_AnimatedTile = grid.Clicked == m_AnimatedTile ? -1 : grid.Clicked;
			}
			// Each tile's animation gets its own widget IDs, so an edit in progress doesn't carry over to the next tile.
			ImGui::PushID(m_AnimatedTile);
			changed |= DrawAnimation(tileSet, count);
			ImGui::PopID();
		}
		return changed;
	}

	bool TileSetEditor::DrawTerrainList(TileSet& tileSet)
	{
		bool changed = false;
		const std::vector<TileTerrain>& terrains = tileSet.GetTerrains();
		std::optional<size_t> removed;
		if (!terrains.empty() && ImGui::BeginTable("##Terrains", 4, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_PadOuterX))
		{
			ImGui::TableSetupColumn("##Color", ImGuiTableColumnFlags_WidthFixed);
			ImGui::TableSetupColumn("##Name", ImGuiTableColumnFlags_WidthStretch, 1.0f);
			ImGui::TableSetupColumn("##Mode", ImGuiTableColumnFlags_WidthStretch, 1.0f);
			ImGui::TableSetupColumn("##Remove", ImGuiTableColumnFlags_WidthFixed);
			for (size_t index = 0; index < terrains.size(); index++)
			{
				TileTerrain terrain = terrains[index];
				const bool chosen = m_Terrain == static_cast<int>(index);
				ImGui::PushID(static_cast<int>(index));
				ImGui::TableNextRow();
				ImGui::TableNextColumn();
				if (ImGui::RadioButton("##Chosen", chosen))
					m_Terrain = static_cast<int>(index);
				ImGui::SetItemTooltip("Clicks on tiles mark this terrain");
				ImGui::SameLine();
				if (ImGui::ColorEdit3("##Color", &terrain.Color.r, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel))
					changed |= tileSet.SetTerrain(index, terrain);

				ImGui::TableNextColumn();
				ImGui::SetNextItemWidth(-FLT_MIN);
				// The name changes when typing is done, and only to a name no other terrain has.
				std::string name = m_NameEditTerrain == static_cast<int>(index) ? m_NameEdit : terrain.Name;
				if (ImGui::InputText("##Name", &name))
				{
					m_NameEdit = name;
					m_NameEditTerrain = static_cast<int>(index);
				}
				if (ImGui::IsItemDeactivatedAfterEdit() && m_NameEditTerrain == static_cast<int>(index))
				{
					const int other = tileSet.FindTerrain(m_NameEdit);
					m_NameRefused = m_NameEdit.empty() || (other >= 0 && other != static_cast<int>(index));
					if (!m_NameRefused)
					{
						terrain.Name = m_NameEdit;
						changed |= tileSet.SetTerrain(index, terrain);
					}
					m_NameEditTerrain = -1;
				}

				ImGui::TableNextColumn();
				ImGui::SetNextItemWidth(-FLT_MIN);
				const char* modes[] = { "Sides", "Corners + sides" };
				int mode = static_cast<int>(terrain.Mode);
				if (ImGui::Combo("##Mode", &mode, modes, 2))
				{
					terrain.Mode = static_cast<TerrainMode>(mode);
					changed |= tileSet.SetTerrain(index, terrain);
				}
				ImGui::SetItemTooltip("Sides: only the four sides count (16 tiles cover every case). Corners + sides: a corner counts too, "
					"where both sides beside it join (a 47-tile \"blob\" set)");

				ImGui::TableNextColumn();
				if (UI::IconButton(ICON_TRASH_2, "Remove the terrain (its tiles keep their pictures, but belong to no terrain)"))
					removed = index;
				ImGui::PopID();
			}
			ImGui::EndTable();
		}
		if (removed)
		{
			tileSet.RemoveTerrain(*removed);
			m_Terrain = std::max(m_Terrain - (static_cast<int>(*removed) <= m_Terrain ? 1 : 0), 0);
			changed = true;
		}
		if (m_NameRefused)
		{
			ImGui::PushStyleColor(ImGuiCol_Text, Theme::ToVec4(Theme::Error));
			ImGui::TextWrapped("Each terrain needs a name of its own.");
			ImGui::PopStyleColor();
		}
		ImGui::BeginDisabled(terrains.size() >= TileSet::MaxTerrains);
		if (ImGui::Button(ICON_PLUS "  Add Terrain"))
		{
			// Each new terrain gets a color of its own, round the color wheel.
			TileTerrain terrain;
			terrain.Name = tileSet.MakeUniqueTerrainName(terrains.empty() ? "Ground" : "Terrain");
			const float hue = std::fmod(0.28f + 0.37f * static_cast<float>(terrains.size()), 1.0f);
			ImGui::ColorConvertHSVtoRGB(hue, 0.55f, 0.85f, terrain.Color.r, terrain.Color.g, terrain.Color.b);
			if (tileSet.AddTerrain(std::move(terrain)))
			{
				m_Terrain = static_cast<int>(tileSet.GetTerrains().size()) - 1;
				changed = true;
			}
		}
		ImGui::EndDisabled();
		if (terrains.empty())
		{
			ImGui::SameLine();
			ImGui::AlignTextToFramePadding();
			UI::TextMuted("then mark its tiles below");
		}
		return changed;
	}

	bool TileSetEditor::DrawAnimation(TileSet& tileSet, int tileCount)
	{
		if (m_AnimatedTile < 0 || m_AnimatedTile >= tileCount)
		{
			m_AnimatedTile = -1;
			return false;
		}
		bool changed = false;
		UI::SectionHeader(("Tile " + std::to_string(m_AnimatedTile + 1)).c_str());
		const TileAnimation* current = tileSet.GetAnimation(m_AnimatedTile);
		TileAnimation animation = current ? *current : TileAnimation();
		if (UI::BeginPropertyGrid("TileAnimation"))
		{
			// Frames side by side in the image are the usual layout: this many tiles from this one on. An
			// animation in another order (Shift+clicked) isn't a run, so the count isn't offered for it.
			bool isRun = true;
			for (size_t frame = 0; frame < animation.Frames.size(); frame++)
				isRun = isRun && animation.Frames[frame] == m_AnimatedTile + static_cast<int>(frame);
			int run = current ? static_cast<int>(animation.Frames.size()) : 1;
			if (isRun && UI::Property("Frames", run, 1, static_cast<int>(TileAnimation::MaxFrames),
				"How many tiles it shows in turn: this tile and the ones after it in the image (Shift+click tiles for any others)"))
			{
				animation.Frames.clear();
				for (int frame = 0; frame < run && m_AnimatedTile + frame < tileCount; frame++)
					animation.Frames.push_back(m_AnimatedTile + frame);
				if (animation.Frames.size() <= 1)
					animation.Frames.clear();
				changed = true;
			}
			if (current)
			{
				if (UI::Property("FPS", animation.Fps, 0.1f, TileAnimation::MinFps, TileAnimation::MaxFps, "%.3g", "Frames a second"))
					changed = true;
				std::string frames;
				for (int frame : animation.Frames)
					frames += (frames.empty() ? "" : ", ") + std::to_string(frame + 1);
				UI::PropertyText("Shows", frames.c_str());
			}
			UI::EndPropertyGrid();
		}
		if (current)
		{
			if (ImGui::Button(ICON_X "  Stop Animating"))
			{
				animation.Frames.clear();
				changed = true;
			}
			ImGui::SetItemTooltip("The tile shows only itself again");
		}
		else
			UI::TextMuted("It doesn't animate: set Frames above 1, or Shift+click the tiles it should show.");
		if (changed)
			tileSet.SetAnimation(m_AnimatedTile, animation);
		return changed;
	}

}
