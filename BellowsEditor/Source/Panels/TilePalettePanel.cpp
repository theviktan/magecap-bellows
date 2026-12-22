#include "TilePalettePanel.h"

#include "EditorLayer.h"
#include "EditorTheme.h"
#include "EditorUI.h"
#include "IconsLucide.h"
#include "TileGrid.h"

#include "Bellows/Scene/Components.h"
#include "Bellows/Scene/TileMapSystem.h"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <string>

namespace Bellows {

	namespace {

		// What the tool does, for the line under the tiles.
		std::string ToolHint(TileTool tool, int tile, const std::string& terrain)
		{
			if (!terrain.empty())
			{
				switch (tool)
				{
					case TileTool::Select:		return "Choose a tool to paint " + terrain + " in the viewport";
					case TileTool::Paint:		return "Click or drag in the viewport to paint " + terrain + "; its edges join up";
					case TileTool::Erase:		return "Click or drag in the viewport to empty cells; the terrain around them joins up again";
					case TileTool::Rectangle:	return "Drag in the viewport to fill a rectangle with " + terrain + "; hold Shift to empty it";
					case TileTool::Pick:		return "Click a cell in the viewport to paint with its tile";
				}
			}
			switch (tool)
			{
				case TileTool::Select:		return "Choose a tile, or a tool, to paint in the viewport";
				case TileTool::Paint:		return "Click or drag in the viewport to paint tile " + std::to_string(tile + 1);
				case TileTool::Erase:		return "Click or drag in the viewport to empty cells";
				case TileTool::Rectangle:	return "Drag in the viewport to fill a rectangle with tile " + std::to_string(tile + 1) + "; hold Shift to empty it";
				case TileTool::Pick:		return "Click a cell in the viewport to paint with its tile";
			}
			return {};
		}

	}

	void TilePalettePanel::OnImGuiRender(bool* open)
	{
		UI::PrepareDockedBackground(WindowName);
		if (!ImGui::Begin(WindowName, open))
		{
			ImGui::End();
			return;
		}

		Entity entity = m_Editor.GetPrimarySelection();
		TileMapComponent* map = entity ? entity.TryGetComponent<TileMapComponent>() : nullptr;
		if (!map)
		{
			UI::CenteredText("Select a Tile Map to paint it (Create > 2D > Tile Map makes one).");
			ImGui::End();
			return;
		}

		const bool editing = m_Editor.GetSceneState() == SceneState::Edit;
		DrawToolbar(editing, map->TileSetPath);
		ImGui::Separator();

		TileMapSystem::Refresh(*map);
		if (!map->RuntimeTileSet)
		{
			UI::TextMuted(map->TileSetPath.empty() ? "This Tile Map has no tileset yet: pick one in the Inspector."
				: "This Tile Map's tileset could not be loaded: pick another in the Inspector.");
			ImGui::End();
			return;
		}
		if (!map->RuntimeTexture)
		{
			UI::TextMuted("The tileset has no image yet: give it one in the Inspector, under Tileset.");
			ImGui::End();
			return;
		}

		// The tiles, as big as fits (in whole steps, so pixel art stays even), or zoomed with Ctrl+wheel.
		const float footer = ImGui::GetTextLineHeightWithSpacing() + ImGui::GetStyle().ItemSpacing.y;
		const TileSet& tileSet = *map->RuntimeTileSet;
		if (m_Terrain >= static_cast<int>(tileSet.GetTerrains().size()))
			m_Terrain = -1;
		DrawTerrains(tileSet, editing);
		ImGui::BeginChild("##Tiles", ImVec2(0.0f, -footer), ImGuiChildFlags_None, ImGuiWindowFlags_HorizontalScrollbar);
		const glm::vec2 imageSize(static_cast<float>(map->RuntimeTexture->GetWidth()), static_cast<float>(map->RuntimeTexture->GetHeight()));
		const ImVec2 room = ImGui::GetContentRegionAvail();
		// Whole tiles fit when they can; a tall tileset in a short panel scrolls instead, so tiles stay
		// at least 32 screen pixels (or as wide as the panel allows).
		float fit = UI::FitTileGridScale(imageSize, glm::vec2(room.x, room.y));
		const float tileHeight = static_cast<float>(tileSet.GetTileSize().y);
		const float comfortable = 32.0f * Theme::GetScale();
		if (fit * tileHeight < comfortable)
			fit = std::min(UI::FitTileGridScale(imageSize, glm::vec2(room.x, 0.0f)), std::ceil(comfortable / tileHeight));
		const float scale = m_Zoom > 0.0f ? m_Zoom : fit;
		if (ImGui::IsWindowHovered() && ImGui::GetIO().KeyCtrl && ImGui::GetIO().MouseWheel != 0.0f)
		{
			const float step = ImGui::GetIO().MouseWheel > 0.0f ? 1.0f : -1.0f;
			m_Zoom = std::clamp(std::round(scale) + step, 1.0f, 16.0f);
		}
		const UI::TileGridResult grid = UI::TileGrid("##Grid", tileSet, *map->RuntimeTexture, scale, m_Terrain < 0 ? m_Tile : -1, UI::SolidMarks::Badge);
		// Tiles are shown counted from 1, as ForgeScript counts them; files and Python keep counting from 0.
		if (grid.Hovered >= 0)
		{
			const int terrain = tileSet.GetTerrainBits(grid.Hovered).Terrain;
			const TileCollision collision = tileSet.GetCollision(grid.Hovered);
			ImGui::SetTooltip("Tile %d%s%s%s", grid.Hovered + 1,
				collision == TileCollision::Solid ? " (solid)" : collision == TileCollision::Platform ? " (one-way platform)" : "",
				terrain >= 0 ? ", " : "", terrain >= 0 ? tileSet.GetTerrains()[static_cast<size_t>(terrain)].Name.c_str() : "");
		}
		if (grid.Clicked >= 0)
		{
			SetTile(grid.Clicked);
			// Choosing a tile is choosing to paint with it.
			if (editing && m_Tool != TileTool::Paint && m_Tool != TileTool::Rectangle)
				m_Tool = TileTool::Paint;
		}
		ImGui::EndChild();

		const std::string terrainName = m_Terrain >= 0 ? tileSet.GetTerrains()[static_cast<size_t>(m_Terrain)].Name : std::string();
		const std::string hint = editing ? ToolHint(m_Tool, m_Tile, terrainName) : std::string("Stop the game to paint tiles");
		UI::TextMuted(hint.c_str());
		ImGui::End();
	}

	void TilePalettePanel::DrawTerrains(const TileSet& tileSet, bool editing)
	{
		const std::vector<TileTerrain>& terrains = tileSet.GetTerrains();
		if (terrains.empty())
			return;
		// One chip per terrain, in its color; the chosen one is painted with instead of a tile.
		ImGui::AlignTextToFramePadding();
		UI::TextMuted("Terrains");
		const float scale = Theme::GetScale();
		for (size_t index = 0; index < terrains.size(); index++)
		{
			const TileTerrain& terrain = terrains[index];
			ImGui::SameLine();
			ImGui::PushID(static_cast<int>(index));
			const bool chosen = m_Terrain == static_cast<int>(index);
			const ImVec2 swatch(10.0f * scale, 10.0f * scale);
			const ImVec2 textSize = ImGui::CalcTextSize(terrain.Name.c_str());
			const ImVec2 padding = ImGui::GetStyle().FramePadding;
			const ImVec2 size(padding.x * 3.0f + swatch.x + textSize.x, ImGui::GetFrameHeight());
			if (ImGui::GetContentRegionAvail().x < size.x)
				ImGui::NewLine();
			if (ImGui::InvisibleButton("##Terrain", size))
			{
				m_Terrain = chosen ? -1 : static_cast<int>(index);
				if (m_Terrain >= 0 && editing && m_Tool != TileTool::Paint && m_Tool != TileTool::Rectangle && m_Tool != TileTool::Erase)
					m_Tool = TileTool::Paint;
			}
			const ImVec2 min = ImGui::GetItemRectMin(), max = ImGui::GetItemRectMax();
			ImDrawList* drawList = ImGui::GetWindowDrawList();
			const float rounding = 4.0f * scale;
			drawList->AddRectFilled(min, max, chosen ? Theme::WithAlpha(Theme::Accent, 70) : ImGui::IsItemHovered() ? Theme::FieldHovered : Theme::Field, rounding);
			if (chosen)
				drawList->AddRect(min, max, Theme::Accent, rounding, 1.5f * scale);
			const ImVec2 swatchMin(min.x + padding.x, min.y + (size.y - swatch.y) * 0.5f);
			drawList->AddRectFilled(swatchMin, ImVec2(swatchMin.x + swatch.x, swatchMin.y + swatch.y),
				ImGui::ColorConvertFloat4ToU32(ImVec4(terrain.Color.r, terrain.Color.g, terrain.Color.b, 1.0f)), 2.0f * scale);
			drawList->AddText(ImVec2(swatchMin.x + swatch.x + padding.x, min.y + (size.y - textSize.y) * 0.5f), Theme::Text, terrain.Name.c_str());
			int tiles = 0;
			for (const auto& [tile, bits] : tileSet.GetAllTerrainBits())
				tiles += bits.Terrain == static_cast<int>(index);
			ImGui::SetItemTooltip("Paint %s: each cell picks the tile that joins up with its neighbors (%d tile%s, %s)%s", terrain.Name.c_str(), tiles,
				tiles == 1 ? "" : "s", terrain.Mode == TerrainMode::Sides ? "sides" : "corners and sides",
				tiles == 0 ? ". It has no tiles yet: mark some under the tileset's Terrains in the Inspector" : "");
			ImGui::PopID();
		}
	}

	void TilePalettePanel::DrawToolbar(bool editing, const std::string& tileSetPath)
	{
		struct ToolButton
		{
			TileTool Tool;
			const char* Icon;
			const char* Tooltip;
		};
		static constexpr ToolButton c_Tools[] = {
			{ TileTool::Select, ICON_MOUSE_POINTER_2, "Select (Esc): the viewport selects and moves entities" },
			{ TileTool::Paint, ICON_PAINTBRUSH, "Paint (B): click or drag to put the chosen tile in cells" },
			{ TileTool::Erase, ICON_ERASER, "Erase (D): click or drag to empty cells" },
			{ TileTool::Rectangle, ICON_SQUARE_DASHED, "Rectangle (U): drag to fill a rectangle with the chosen tile; Shift empties it" },
			{ TileTool::Pick, ICON_PIPETTE, "Pick (I): click a cell to paint with its tile" },
		};
		ImGui::BeginDisabled(!editing);
		for (const ToolButton& button : c_Tools)
		{
			ImGui::PushID(static_cast<int>(button.Tool));
			if (UI::IconButton(button.Icon, button.Tooltip, editing && m_Tool == button.Tool))
				m_Tool = button.Tool;
			ImGui::PopID();
			ImGui::SameLine();
		}
		ImGui::EndDisabled();
		// The tileset at the toolbar's end (the last button left the line open).
		if (tileSetPath.empty())
		{
			ImGui::NewLine();
			return;
		}
		const std::string label = ICON_BRICK_WALL "  " + tileSetPath;
		const float width = ImGui::CalcTextSize(label.c_str()).x;
		ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(ImGui::GetContentRegionAvail().x - width, 0.0f));
		ImGui::AlignTextToFramePadding();
		UI::TextMuted(label.c_str());
	}

}
