#include "TileGrid.h"

#include "EditorTheme.h"

#include "Bellows/ImGui/ImGuiRenderer.h"

#include <imgui.h>

#include <algorithm>
#include <cmath>

namespace Bellows::UI {

	namespace {

		constexpr ImU32 c_GridLine = IM_COL32(255, 255, 255, 34);
		constexpr ImU32 c_SolidTint = IM_COL32(84, 142, 240, 64);
		constexpr ImU32 c_SolidBadge = IM_COL32(96, 160, 245, 235);
		constexpr ImU32 c_PlatformTint = IM_COL32(60, 210, 185, 56);
		constexpr ImU32 c_PlatformBar = IM_COL32(64, 222, 196, 245);

	}

	TileGridResult CellGrid(const char* id, const SheetGrid& grid, int maxCells, const Texture2D& texture, float scale, int selected,
		const CellDecorator& decorate)
	{
		TileGridResult result;
		const glm::ivec2 image(static_cast<int>(texture.GetWidth()), static_cast<int>(texture.GetHeight()));
		const ImVec2 size(static_cast<float>(image.x) * scale, static_cast<float>(image.y) * scale);
		ImGui::InvisibleButton(id, ImVec2(std::max(size.x, 1.0f), std::max(size.y, 1.0f)));
		const bool clicked = ImGui::IsItemClicked(ImGuiMouseButton_Left);
		const bool hovered = ImGui::IsItemHovered();
		const ImVec2 origin = ImGui::GetItemRectMin();
		ImDrawList* drawList = ImGui::GetWindowDrawList();

		// A dark backing shows clear pixels; the image itself is sharp at any scale.
		drawList->AddRectFilled(origin, ImVec2(origin.x + size.x, origin.y + size.y), Theme::Background);
		ImGuiRenderer::SetNearestSampling(drawList, true);
		drawList->AddImage(ImTextureRef(reinterpret_cast<ImTextureID>(texture.GetHandle())), origin, ImVec2(origin.x + size.x, origin.y + size.y));
		ImGuiRenderer::SetNearestSampling(drawList, false);

		const auto screenRect = [&](const glm::ivec4& rect, ImVec2& min, ImVec2& max)
		{
			min = ImVec2(origin.x + static_cast<float>(rect.x) * scale, origin.y + static_cast<float>(rect.y) * scale);
			max = ImVec2(min.x + static_cast<float>(rect.z) * scale, min.y + static_cast<float>(rect.w) * scale);
		};
		const ImVec2 mouse = ImGui::GetMousePos();
		const int count = grid.GetCellCount(image, maxCells);
		for (int cell = 0; cell < count; cell++)
		{
			ImVec2 min, max;
			screenRect(*grid.GetCellRect(cell, image, maxCells), min, max);
			if (!ImGui::IsRectVisible(min, max))
				continue;
			drawList->AddRect(min, max, c_GridLine);
			if (decorate)
				decorate(cell, glm::vec2(min.x, min.y), glm::vec2(max.x, max.y));
			if (hovered && mouse.x >= min.x && mouse.x < max.x && mouse.y >= min.y && mouse.y < max.y)
				result.Hovered = cell;
		}

		const float thickness = 2.0f * Theme::GetScale();
		if (selected >= 0 && selected < count)
		{
			ImVec2 min, max;
			screenRect(*grid.GetCellRect(selected, image, maxCells), min, max);
			drawList->AddRect(ImVec2(min.x - 1.0f, min.y - 1.0f), ImVec2(max.x + 1.0f, max.y + 1.0f), Theme::Accent, 0.0f, thickness);
		}
		if (result.Hovered >= 0)
		{
			ImVec2 min, max;
			screenRect(*grid.GetCellRect(result.Hovered, image, maxCells), min, max);
			drawList->AddRect(min, max, Theme::Text, 0.0f, 1.0f);
			if (clicked)
				result.Clicked = result.Hovered;
		}
		return result;
	}

	TileGridResult TileGrid(const char* id, const TileSet& tileSet, const Texture2D& texture, float scale, int selected, SolidMarks marks)
	{
		return CellGrid(id, tileSet.GetSheetGrid(), TileSet::MaxTiles, texture, scale, selected, [&](int tile, glm::vec2 min, glm::vec2 max)
			{
				const TileCollision collision = tileSet.GetCollision(tile);
				if (collision == TileCollision::None)
					return;
				ImDrawList* drawList = ImGui::GetWindowDrawList();
				const bool platform = collision == TileCollision::Platform;
				if (marks == SolidMarks::TintAndBadge)
					drawList->AddRectFilled(ImVec2(min.x, min.y), ImVec2(max.x, max.y), platform ? c_PlatformTint : c_SolidTint);
				if (platform)
				{
					// The side bodies land on.
					const float bar = std::clamp((max.y - min.y) * 0.15f, 2.0f, 4.0f * Theme::GetScale());
					drawList->AddRectFilled(ImVec2(min.x, min.y), ImVec2(max.x, min.y + bar), c_PlatformBar);
					return;
				}
				const float badge = std::clamp((max.x - min.x) * 0.3f, 4.0f, 10.0f * Theme::GetScale());
				drawList->AddTriangleFilled(ImVec2(max.x - badge, min.y), ImVec2(max.x, min.y), ImVec2(max.x, min.y + badge), c_SolidBadge);
			});
	}

	float FitTileGridScale(glm::vec2 imageSize, glm::vec2 available)
	{
		if (imageSize.x <= 0.0f || imageSize.y <= 0.0f)
			return 1.0f;
		float fit = available.x / imageSize.x;
		if (available.y > 0.0f)
			fit = std::min(fit, available.y / imageSize.y);
		return fit >= 1.0f ? std::min(std::floor(fit), 8.0f) : std::max(fit, 0.05f);
	}

}
