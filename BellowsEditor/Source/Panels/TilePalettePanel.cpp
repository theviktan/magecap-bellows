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
		std::string ToolHint(TileTool tool, int tile)
		{
			switch (tool)
			{
				case TileTool::Select:		return "Choose a tile, or a tool, to paint in the viewport";
				case TileTool::Paint:		return "Click or drag in the viewport to paint tile " + std::to_string(tile);
				case TileTool::Erase:		return "Click or drag in the viewport to empty cells";
				case TileTool::Rectangle:	return "Drag in the viewport to fill a rectangle with tile " + std::to_string(tile) + "; hold Shift to empty it";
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
		ImGui::BeginChild("##Tiles", ImVec2(0.0f, -footer), ImGuiChildFlags_None, ImGuiWindowFlags_HorizontalScrollbar);
		const TileSet& tileSet = *map->RuntimeTileSet;
		const glm::vec2 imageSize(static_cast<float>(map->RuntimeTexture->GetWidth()), static_cast<float>(map->RuntimeTexture->GetHeight()));
		const ImVec2 room = ImGui::GetContentRegionAvail();
		const float fit = UI::FitTileGridScale(imageSize, glm::vec2(room.x, room.y));
		const float scale = m_Zoom > 0.0f ? m_Zoom : fit;
		if (ImGui::IsWindowHovered() && ImGui::GetIO().KeyCtrl && ImGui::GetIO().MouseWheel != 0.0f)
		{
			const float step = ImGui::GetIO().MouseWheel > 0.0f ? 1.0f : -1.0f;
			m_Zoom = std::clamp(std::round(scale) + step, 1.0f, 16.0f);
		}
		const UI::TileGridResult grid = UI::TileGrid("##Grid", tileSet, *map->RuntimeTexture, scale, m_Tile, UI::SolidMarks::Badge);
		if (grid.Hovered >= 0)
			ImGui::SetTooltip("Tile %d%s", grid.Hovered, tileSet.GetCollision(grid.Hovered) == TileCollision::Solid ? " (solid)" : "");
		if (grid.Clicked >= 0)
		{
			m_Tile = grid.Clicked;
			// Choosing a tile is choosing to paint with it.
			if (editing && m_Tool != TileTool::Paint && m_Tool != TileTool::Rectangle)
				m_Tool = TileTool::Paint;
		}
		ImGui::EndChild();

		const std::string hint = editing ? ToolHint(m_Tool, m_Tile) : std::string("Stop the game to paint tiles");
		UI::TextMuted(hint.c_str());
		ImGui::End();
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
