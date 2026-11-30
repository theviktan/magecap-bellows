#include "SpriteRegionEditor.h"

#include "EditorTheme.h"
#include "EditorUI.h"
#include "IconsLucide.h"
#include "SpriteSlicing.h"
#include "TileGrid.h"

#include "Bellows/Asset/AssetManager.h"
#include "Bellows/ImGui/ImGuiRenderer.h"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace Bellows {

	namespace {

		constexpr ImU32 c_GridLine = IM_COL32(255, 255, 255, 40);
		constexpr ImU32 c_Outside = IM_COL32(0, 0, 0, 140);
		constexpr ImU32 c_BorderLine = IM_COL32(64, 200, 240, 230);
		constexpr float c_EdgeGrabPixels = 5.0f;
		// The view's height at most, before the Inspector would have to scroll a long way past it.
		constexpr float c_MaxViewHeight = 360.0f;

	}

	void SpriteRegionEditor::Draw(SpriteRendererComponent& sprite, UUID entity)
	{
		const Ref<Texture2D> texture = sprite.TexturePath.empty() ? nullptr : AssetManager::GetTexture(sprite.TexturePath, TextureColorSpace::Linear);
		if (!texture)
		{
			UI::TextMutedWrapped(sprite.TexturePath.empty() ? "Choose a Texture above to pick a region of it." : "The image could not be loaded: see the Console.");
			return;
		}
		const glm::ivec2 image(static_cast<int>(texture->GetWidth()), static_cast<int>(texture->GetHeight()));
		if (m_Entity != entity || m_Texture != sprite.TexturePath)
		{
			m_Entity = entity;
			m_Texture = sprite.TexturePath;
			m_Grid = SpriteSlicing::GuessGrid(image, sprite.Region, sprite.PixelsPerUnit);
			m_Dragging = false;
		}
		if (m_Mode == Mode::Border && sprite.DrawMode != SpriteDrawMode::Sliced)
			m_Mode = Mode::Cells;

		struct ModeButton
		{
			Mode Value;
			const char* Label;
			const char* Tooltip;
		};
		static constexpr ModeButton c_Modes[] = {
			{ Mode::Cells, ICON_GRID_3X3 "  Cells", "Click a cell of the sheet to show it; drag across cells to show a block of them" },
			{ Mode::Rectangle, ICON_SQUARE_DASHED "  Rectangle", "Drag a rectangle of any size, on whole pixels" },
			{ Mode::Border, ICON_SCAN "  Border", "Drag the lines: the part outside them keeps its size when a sliced sprite stretches" },
		};
		bool first = true;
		for (const ModeButton& button : c_Modes)
		{
			if (button.Value == Mode::Border && sprite.DrawMode != SpriteDrawMode::Sliced)
				continue;
			// Buttons that don't fit on the line go on the next one.
			const float width = ImGui::CalcTextSize(button.Label).x + ImGui::GetStyle().FramePadding.x * 2.0f;
			if (!first && ImGui::GetContentRegionAvail().x >= width)
				ImGui::SameLine();
			first = false;
			const bool chosen = m_Mode == button.Value;
			if (chosen)
				ImGui::PushStyleColor(ImGuiCol_Button, Theme::ToVec4(Theme::WithAlpha(Theme::Accent, 90)));
			if (ImGui::Button(button.Label))
				m_Mode = button.Value;
			if (chosen)
				ImGui::PopStyleColor();
			ImGui::SetItemTooltip("%s", button.Tooltip);
		}
		ImGui::SameLine();
		const float wholeWidth = ImGui::CalcTextSize(ICON_MAXIMIZE_2 "  Whole Image").x + ImGui::GetStyle().FramePadding.x * 2.0f;
		if (ImGui::GetContentRegionAvail().x < wholeWidth)
			ImGui::NewLine();
		ImGui::BeginDisabled(sprite.Region.z <= 0.0f && sprite.Region.w <= 0.0f);
		if (ImGui::Button(ICON_MAXIMIZE_2 "  Whole Image"))
		{
			sprite.Region = glm::vec4(0.0f);
			if (sprite.DrawMode == SpriteDrawMode::Sliced)
				sprite.Border = SpriteSlicing::ClampBorder(sprite.Border, image);
		}
		ImGui::EndDisabled();
		ImGui::SetItemTooltip("Shows all of the image (a Region of 0 width and height)");

		if (m_Mode == Mode::Cells && UI::BeginPropertyGrid("SpriteRegionGrid"))
		{
			UI::PropertyIntPair("Cell Size", m_Grid.CellSize, 1, SheetGrid::MaxCellSize, "One cell's width and height in the image, in pixels");
			UI::PropertyIntPair("Margin", m_Grid.Margin, 0, SheetGrid::MaxGap, "Pixels left empty around the image's edge: left and right, top and bottom");
			UI::PropertyIntPair("Spacing", m_Grid.Spacing, 0, SheetGrid::MaxGap, "Pixels left empty between neighboring cells");
			m_Grid = m_Grid.Clamped();
			UI::EndPropertyGrid();
		}

		const glm::ivec4 shown = SpriteSlicing::ShownRect(sprite.Region, image);
		char text[96];
		if (m_Mode == Mode::Border)
			std::snprintf(text, sizeof(text), "Border %.0f, %.0f, %.0f, %.0f px (left, top, right, bottom)", sprite.Border.x, sprite.Border.y,
				sprite.Border.z, sprite.Border.w);
		else
			std::snprintf(text, sizeof(text), "Showing %d x %d px at %d, %d of %d x %d", shown.z, shown.w, shown.x, shown.y, image.x, image.y);
		UI::TextMutedWrapped(text);
		DrawView(sprite, *texture);
	}

	void SpriteRegionEditor::DrawView(SpriteRendererComponent& sprite, const Texture2D& texture)
	{
		const glm::ivec2 image(static_cast<int>(texture.GetWidth()), static_cast<int>(texture.GetHeight()));
		const float scale = UI::FitTileGridScale(glm::vec2(image),
			glm::vec2(ImGui::GetContentRegionAvail().x, c_MaxViewHeight * Theme::GetScale()));
		const ImVec2 size(static_cast<float>(image.x) * scale, static_cast<float>(image.y) * scale);
		ImGui::InvisibleButton("##SpriteRegionView", ImVec2(std::max(size.x, 1.0f), std::max(size.y, 1.0f)));
		const bool hovered = ImGui::IsItemHovered();
		const bool active = ImGui::IsItemActive();
		const bool clicked = ImGui::IsItemClicked(ImGuiMouseButton_Left);
		const ImVec2 origin = ImGui::GetItemRectMin();
		ImDrawList* drawList = ImGui::GetWindowDrawList();
		const ImVec2 mouseScreen = ImGui::GetMousePos();
		// The mouse in image pixels, from the top-left.
		const glm::vec2 mouse((mouseScreen.x - origin.x) / scale, (mouseScreen.y - origin.y) / scale);
		const auto toScreen = [&](float x, float y) { return ImVec2(origin.x + x * scale, origin.y + y * scale); };

		drawList->AddRectFilled(origin, ImVec2(origin.x + size.x, origin.y + size.y), Theme::Background);
		ImGuiRenderer::SetNearestSampling(drawList, true);
		drawList->AddImage(ImTextureRef(reinterpret_cast<ImTextureID>(texture.GetHandle())), origin, ImVec2(origin.x + size.x, origin.y + size.y));
		ImGuiRenderer::SetNearestSampling(drawList, false);

		// The grid's cells, while picking cells.
		const int cellCount = m_Grid.GetCellCount(image, SpriteSlicing::MaxCells);
		if (m_Mode == Mode::Cells)
		{
			for (int cell = 0; cell < cellCount; cell++)
			{
				const glm::ivec4 rect = *m_Grid.GetCellRect(cell, image, SpriteSlicing::MaxCells);
				const ImVec2 min = toScreen(static_cast<float>(rect.x), static_cast<float>(rect.y));
				const ImVec2 max = toScreen(static_cast<float>(rect.x + rect.z), static_cast<float>(rect.y + rect.w));
				if (ImGui::IsRectVisible(min, max))
					drawList->AddRect(min, max, c_GridLine);
			}
		}

		// Picking.
		if (clicked)
		{
			m_Dragging = true;
			m_DragCell = SpriteSlicing::CellAt(m_Grid, image, mouse);
			m_DragStart = mouse;
			m_DragEdge = -1;
			if (m_Mode == Mode::Border)
			{
				// The nearest of the four lines within reach takes the drag.
				const glm::ivec4 shownRect = SpriteSlicing::ShownRect(sprite.Region, image);
				const float lines[4] = { static_cast<float>(shownRect.x) + sprite.Border.x, static_cast<float>(shownRect.y) + sprite.Border.y,
					static_cast<float>(shownRect.x + shownRect.z) - sprite.Border.z, static_cast<float>(shownRect.y + shownRect.w) - sprite.Border.w };
				float best = c_EdgeGrabPixels * Theme::GetScale() / scale;
				for (int edge = 0; edge < 4; edge++)
				{
					const float distance = std::abs((edge % 2 == 0 ? mouse.x : mouse.y) - lines[edge]);
					if (distance <= best)
					{
						best = distance;
						m_DragEdge = edge;
					}
				}
			}
		}
		if (m_Dragging && !active)
		{
			m_Dragging = false;
			m_DragEdge = -1;
		}
		if (m_Dragging)
		{
			if (m_Mode == Mode::Cells && m_DragCell >= 0)
			{
				const int cell = SpriteSlicing::CellAt(m_Grid, image, mouse);
				if (const std::optional<glm::ivec4> block = SpriteSlicing::CellBlock(m_Grid, image, m_DragCell, cell >= 0 ? cell : m_DragCell))
					sprite.Region = glm::vec4(*block);
			}
			else if (m_Mode == Mode::Rectangle)
				sprite.Region = glm::vec4(SpriteSlicing::DraggedRect(m_DragStart, mouse, image));
			// A new region keeps a sliced sprite's border inside it.
			if (m_Mode != Mode::Border && sprite.DrawMode == SpriteDrawMode::Sliced)
			{
				const glm::ivec4 shownRect = SpriteSlicing::ShownRect(sprite.Region, image);
				sprite.Border = SpriteSlicing::ClampBorder(sprite.Border, glm::ivec2(shownRect.z, shownRect.w));
			}
			if (m_Mode == Mode::Border && m_DragEdge >= 0)
			{
				const glm::ivec4 shownRect = SpriteSlicing::ShownRect(sprite.Region, image);
				const float values[4] = { mouse.x - static_cast<float>(shownRect.x), mouse.y - static_cast<float>(shownRect.y),
					static_cast<float>(shownRect.x + shownRect.z) - mouse.x, static_cast<float>(shownRect.y + shownRect.w) - mouse.y };
				glm::vec4 border = sprite.Border;
				border[m_DragEdge] = std::max(values[m_DragEdge], 0.0f);
				// The line being dragged stops at the one across from it.
				const int across = (m_DragEdge + 2) % 4;
				const float side = static_cast<float>(m_DragEdge % 2 == 0 ? shownRect.z : shownRect.w);
				border[m_DragEdge] = std::min(border[m_DragEdge], side - border[across]);
				sprite.Border = SpriteSlicing::ClampBorder(border, glm::ivec2(shownRect.z, shownRect.w));
			}
		}

		// Everything outside the part shown is darkened, and the part outlined.
		const glm::ivec4 shown = SpriteSlicing::ShownRect(sprite.Region, image);
		const ImVec2 shownMin = toScreen(static_cast<float>(shown.x), static_cast<float>(shown.y));
		const ImVec2 shownMax = toScreen(static_cast<float>(shown.x + shown.z), static_cast<float>(shown.y + shown.w));
		const ImVec2 viewMax(origin.x + size.x, origin.y + size.y);
		drawList->AddRectFilled(origin, ImVec2(viewMax.x, shownMin.y), c_Outside);
		drawList->AddRectFilled(ImVec2(origin.x, shownMax.y), viewMax, c_Outside);
		drawList->AddRectFilled(ImVec2(origin.x, shownMin.y), ImVec2(shownMin.x, shownMax.y), c_Outside);
		drawList->AddRectFilled(ImVec2(shownMax.x, shownMin.y), ImVec2(viewMax.x, shownMax.y), c_Outside);
		const float thickness = 2.0f * Theme::GetScale();
		drawList->AddRect(ImVec2(shownMin.x - 1.0f, shownMin.y - 1.0f), ImVec2(shownMax.x + 1.0f, shownMax.y + 1.0f), Theme::Accent, 0.0f, thickness);

		// A sliced sprite's border lines.
		if (sprite.DrawMode == SpriteDrawMode::Sliced)
		{
			const float left = static_cast<float>(shown.x) + sprite.Border.x, top = static_cast<float>(shown.y) + sprite.Border.y;
			const float right = static_cast<float>(shown.x + shown.z) - sprite.Border.z, bottom = static_cast<float>(shown.y + shown.w) - sprite.Border.w;
			const float width = m_Mode == Mode::Border ? 2.0f * Theme::GetScale() : Theme::GetScale();
			drawList->AddLine(toScreen(left, static_cast<float>(shown.y)), toScreen(left, static_cast<float>(shown.y + shown.w)), c_BorderLine, width);
			drawList->AddLine(toScreen(right, static_cast<float>(shown.y)), toScreen(right, static_cast<float>(shown.y + shown.w)), c_BorderLine, width);
			drawList->AddLine(toScreen(static_cast<float>(shown.x), top), toScreen(static_cast<float>(shown.x + shown.z), top), c_BorderLine, width);
			drawList->AddLine(toScreen(static_cast<float>(shown.x), bottom), toScreen(static_cast<float>(shown.x + shown.z), bottom), c_BorderLine, width);
			if (m_Mode == Mode::Border && hovered)
			{
				const float reach = c_EdgeGrabPixels * Theme::GetScale() / scale;
				const bool nearVertical = std::abs(mouse.x - left) <= reach || std::abs(mouse.x - right) <= reach;
				const bool nearHorizontal = std::abs(mouse.y - top) <= reach || std::abs(mouse.y - bottom) <= reach;
				if (nearVertical || nearHorizontal || m_DragEdge >= 0)
					ImGui::SetMouseCursor(nearVertical || (m_Dragging && m_DragEdge % 2 == 0) ? ImGuiMouseCursor_ResizeEW : ImGuiMouseCursor_ResizeNS);
			}
		}

		// The cell under the mouse, while picking cells.
		if (m_Mode == Mode::Cells && hovered && !m_Dragging)
		{
			const int cell = SpriteSlicing::CellAt(m_Grid, image, mouse);
			if (cell >= 0)
			{
				const glm::ivec4 rect = *m_Grid.GetCellRect(cell, image, SpriteSlicing::MaxCells);
				drawList->AddRect(toScreen(static_cast<float>(rect.x), static_cast<float>(rect.y)),
					toScreen(static_cast<float>(rect.x + rect.z), static_cast<float>(rect.y + rect.w)), Theme::Text);
				ImGui::SetTooltip("Cell %d: %d x %d px at %d, %d (click to show it; drag for a block)", cell, rect.z, rect.w, rect.x, rect.y);
			}
		}
		else if (m_Mode == Mode::Rectangle && (hovered || m_Dragging))
		{
			ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
			if (m_Dragging)
				ImGui::SetTooltip("%d x %d px at %d, %d", shown.z, shown.w, shown.x, shown.y);
		}
	}

}
