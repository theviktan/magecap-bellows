#include "ViewportGuides.h"

#include "EditorTheme.h"
#include "View2D.h"

#include "Bellows/Math/Math.h"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace Bellows {

	namespace {

		constexpr ImU32 c_GuideColor = IM_COL32(64, 200, 240, 170);
		constexpr ImU32 c_GuideStrongColor = IM_COL32(128, 228, 255, 255);
		constexpr float c_GuideGrabPixels = 4.0f;
		constexpr float c_LabelSpacingPixels = 64.0f;
		// A ruler draws at most this many marks, however far it's zoomed out.
		constexpr int c_MaxRulerMarks = 4000;

		glm::vec2 ToScreen(const ViewportGuides::Frame& frame, glm::vec2 world)
		{
			glm::vec2 point(0.0f);
			Math::WorldToScreenPoint(glm::vec3(world, 0.0f), frame.ViewProjection, frame.ViewportSize, point);
			return point + frame.ViewportPosition;
		}

		glm::vec2 ToWorld(const ViewportGuides::Frame& frame, glm::vec2 screen)
		{
			glm::vec3 origin(0.0f), direction(0.0f);
			Math::ScreenPointToRay(screen - frame.ViewportPosition, frame.ViewportSize, glm::inverse(frame.ViewProjection), origin, direction);
			return glm::vec2(origin);
		}

		std::vector<float>& GuideList(SceneGuides& guides, bool vertical)
		{
			return vertical ? guides.Vertical : guides.Horizontal;
		}

		// Text turned a quarter turn counterclockwise, reading upward from 'pivot' (the left ruler's labels).
		void AddTextUpward(ImDrawList* drawList, float fontSize, ImVec2 pivot, ImU32 color, const char* text)
		{
			const int first = drawList->VtxBuffer.Size;
			drawList->AddText(ImGui::GetFont(), fontSize, pivot, color, text);
			for (int i = first; i < drawList->VtxBuffer.Size; i++)
			{
				ImVec2& position = drawList->VtxBuffer[i].pos;
				const ImVec2 offset(position.x - pivot.x, position.y - pivot.y);
				position = ImVec2(pivot.x + offset.y, pivot.y - offset.x);
			}
		}

	}

	float ViewportGuides::GetRulerSize()
	{
		return std::floor(18.0f * Theme::GetScale());
	}

	bool ViewportGuides::OverTopRuler(const Frame& frame, glm::vec2 mouse) const
	{
		const float size = GetRulerSize();
		return mouse.x >= frame.ViewportPosition.x && mouse.x <= frame.ViewportPosition.x + frame.ViewportSize.x
			&& mouse.y >= frame.ViewportPosition.y && mouse.y < frame.ViewportPosition.y + size;
	}

	bool ViewportGuides::OverLeftRuler(const Frame& frame, glm::vec2 mouse) const
	{
		const float size = GetRulerSize();
		return mouse.x >= frame.ViewportPosition.x && mouse.x < frame.ViewportPosition.x + size
			&& mouse.y >= frame.ViewportPosition.y + size && mouse.y <= frame.ViewportPosition.y + frame.ViewportSize.y;
	}

	bool ViewportGuides::Update(const Frame& frame, SceneGuides& guides)
	{
		const ImVec2 rawMouse = ImGui::GetMousePos();
		const glm::vec2 mouse(rawMouse.x, rawMouse.y);
		m_Hover.reset();

		// The right-click menu of a guide.
		if (ImGui::BeginPopup("##GuideMenu"))
		{
			if (m_MenuGuide && m_MenuGuide->Index < GuideList(guides, m_MenuGuide->Vertical).size())
			{
				if (ImGui::MenuItem("Remove Guide"))
				{
					std::vector<float>& list = GuideList(guides, m_MenuGuide->Vertical);
					list.erase(list.begin() + static_cast<std::ptrdiff_t>(m_MenuGuide->Index));
					m_FinishedChange = "Remove guide";
					m_MenuGuide.reset();
				}
			}
			if (ImGui::MenuItem("Remove All Guides", nullptr, false, !guides.IsEmpty()))
			{
				guides = SceneGuides();
				m_FinishedChange = "Remove all guides";
				m_MenuGuide.reset();
			}
			ImGui::EndPopup();
		}

		if (m_Drag)
		{
			Drag& drag = *m_Drag;
			std::vector<float>& list = GuideList(guides, drag.Vertical);
			// The guide went away under the drag (an undo): the drag ends with it.
			if (drag.Index && *drag.Index >= list.size())
			{
				m_Drag.reset();
				return false;
			}
			if (ImGui::IsKeyPressed(ImGuiKey_Escape))
			{
				m_Drag.reset();
				return true;
			}
			const glm::vec2 world = ToWorld(frame, mouse);
			drag.Value = View2D::SnapToGrid(drag.Vertical ? world.x : world.y, frame.GridStep);
			const bool outside = mouse.x < frame.ViewportPosition.x || mouse.y < frame.ViewportPosition.y
				|| mouse.x > frame.ViewportPosition.x + frame.ViewportSize.x || mouse.y > frame.ViewportPosition.y + frame.ViewportSize.y;
			drag.OverRuler = outside || OverTopRuler(frame, mouse) || OverLeftRuler(frame, mouse);
			ImGui::SetMouseCursor(drag.Vertical ? ImGuiMouseCursor_ResizeEW : ImGuiMouseCursor_ResizeNS);
			if (drag.OverRuler)
				ImGui::SetTooltip(drag.Index ? "Let go to remove the guide" : "Drag into the view to add a guide");
			else
				ImGui::SetTooltip("%s = %s", drag.Vertical ? "x" : "y", View2D::RulerLabel(drag.Value, frame.GridStep > 0.0f ? frame.GridStep : 0.001f).c_str());

			if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
			{
				if (drag.OverRuler)
				{
					if (drag.Index)
					{
						list.erase(list.begin() + static_cast<std::ptrdiff_t>(*drag.Index));
						m_FinishedChange = "Remove guide";
					}
				}
				else if (drag.Index)
				{
					if (list[*drag.Index] != drag.Value)
					{
						list[*drag.Index] = drag.Value;
						m_FinishedChange = "Move guide";
					}
				}
				else if (list.size() < SceneGuides::MaxPerAxis)
				{
					list.push_back(drag.Value);
					m_FinishedChange = "Add guide";
				}
				m_Drag.reset();
			}
			return true;
		}

		// A press that began elsewhere (moving an entity, painting tiles) keeps the mouse as it crosses a
		// ruler or a guide.
		if (!frame.Hovered || (ImGui::IsMouseDown(ImGuiMouseButton_Left) && !ImGui::IsMouseClicked(ImGuiMouseButton_Left)))
			return false;

		const bool onTop = OverTopRuler(frame, mouse), onLeft = OverLeftRuler(frame, mouse);
		if (onTop || onLeft)
		{
			ImGui::SetMouseCursor(onTop ? ImGuiMouseCursor_ResizeNS : ImGuiMouseCursor_ResizeEW);
			if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !frame.CameraActive)
			{
				const glm::vec2 world = ToWorld(frame, mouse);
				m_Drag = Drag { onLeft, std::nullopt, onLeft ? world.x : world.y, true };
			}
			return true;
		}

		if (frame.GizmoHovered)
			return false;

		// The guide nearest the mouse, within a few pixels.
		float best = c_GuideGrabPixels * Theme::GetScale();
		for (bool vertical : { true, false })
		{
			const std::vector<float>& list = GuideList(guides, vertical);
			for (size_t i = 0; i < list.size(); i++)
			{
				const glm::vec2 point = ToScreen(frame, vertical ? glm::vec2(list[i], 0.0f) : glm::vec2(0.0f, list[i]));
				const float distance = std::abs(vertical ? point.x - mouse.x : point.y - mouse.y);
				if (distance <= best)
				{
					best = distance;
					m_Hover = Hover { vertical, i };
				}
			}
		}
		if (!m_Hover)
			return false;

		ImGui::SetMouseCursor(m_Hover->Vertical ? ImGuiMouseCursor_ResizeEW : ImGuiMouseCursor_ResizeNS);
		const std::vector<float>& hovered = GuideList(guides, m_Hover->Vertical);
		if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !frame.CameraActive)
			m_Drag = Drag { m_Hover->Vertical, m_Hover->Index, hovered[m_Hover->Index], false };
		// A right click (not a drag, which pans the view) opens the guide's menu.
		if (ImGui::IsMouseReleased(ImGuiMouseButton_Right) && glm::length(glm::vec2(ImGui::GetMouseDragDelta(ImGuiMouseButton_Right, 0.0f).x,
			ImGui::GetMouseDragDelta(ImGuiMouseButton_Right, 0.0f).y)) < 3.0f * Theme::GetScale())
		{
			m_MenuGuide = m_Hover;
			ImGui::OpenPopup("##GuideMenu");
		}
		return true;
	}

	void ViewportGuides::DrawGuides(const Frame& frame, const SceneGuides& guides, std::optional<size_t> snappedVertical,
		std::optional<size_t> snappedHorizontal) const
	{
		ImDrawList* drawList = ImGui::GetWindowDrawList();
		const glm::vec2 min = frame.ViewportPosition, max = frame.ViewportPosition + frame.ViewportSize;
		drawList->PushClipRect(ImVec2(min.x, min.y), ImVec2(max.x, max.y), true);
		const float thin = std::max(1.0f, Theme::GetScale()), thick = 2.0f * thin;
		const auto line = [&](bool vertical, float value, ImU32 color, float width)
		{
			const glm::vec2 point = ToScreen(frame, vertical ? glm::vec2(value, 0.0f) : glm::vec2(0.0f, value));
			if (vertical)
				drawList->AddLine(ImVec2(std::floor(point.x) + 0.5f, min.y), ImVec2(std::floor(point.x) + 0.5f, max.y), color, width);
			else
				drawList->AddLine(ImVec2(min.x, std::floor(point.y) + 0.5f), ImVec2(max.x, std::floor(point.y) + 0.5f), color, width);
		};
		for (bool vertical : { true, false })
		{
			const std::vector<float>& list = vertical ? guides.Vertical : guides.Horizontal;
			const std::optional<size_t> snapped = vertical ? snappedVertical : snappedHorizontal;
			for (size_t i = 0; i < list.size(); i++)
			{
				if (m_Drag && m_Drag->Vertical == vertical && m_Drag->Index == i)
					continue;	// Drawn where it's being dragged to
				const bool strong = snapped == i || (m_Hover && m_Hover->Vertical == vertical && m_Hover->Index == i);
				line(vertical, list[i], strong ? c_GuideStrongColor : c_GuideColor, strong ? thick : thin);
			}
		}
		if (m_Drag)
			line(m_Drag->Vertical, m_Drag->Value, m_Drag->OverRuler ? Theme::WithAlpha(c_GuideColor, 90) : c_GuideStrongColor, thick);
		drawList->PopClipRect();
	}

	void ViewportGuides::DrawRulers(const Frame& frame) const
	{
		ImDrawList* drawList = ImGui::GetWindowDrawList();
		const float size = GetRulerSize();
		const float scale = Theme::GetScale();
		const glm::vec2 min = frame.ViewportPosition, max = frame.ViewportPosition + frame.ViewportSize;
		if (max.x - min.x <= size * 2.0f || max.y - min.y <= size * 2.0f)
			return;
		drawList->PushClipRect(ImVec2(min.x, min.y), ImVec2(max.x, max.y), true);

		const ImU32 fill = Theme::Panel;
		drawList->AddRectFilled(ImVec2(min.x, min.y), ImVec2(max.x, min.y + size), fill);
		drawList->AddRectFilled(ImVec2(min.x, min.y + size), ImVec2(min.x + size, max.y), fill, Theme::PanelRadius * scale, ImDrawFlags_RoundBottomLeft);
		drawList->AddLine(ImVec2(min.x + size, min.y + size - 0.5f), ImVec2(max.x, min.y + size - 0.5f), Theme::BorderStrong);
		drawList->AddLine(ImVec2(min.x + size - 0.5f, min.y + size), ImVec2(min.x + size - 0.5f, max.y), Theme::BorderStrong);

		const float fontSize = std::floor(ImGui::GetFontSize() * 0.78f);
		const auto marks = [&](bool top)
		{
			// The world span along the ruler, and its scale in world units per pixel.
			const float pixels = top ? (max.x - min.x - size) : (max.y - min.y - size);
			const glm::vec2 from = ToWorld(frame, top ? glm::vec2(min.x + size, min.y) : glm::vec2(min.x, max.y));
			const glm::vec2 to = ToWorld(frame, top ? glm::vec2(max.x, min.y) : glm::vec2(min.x, min.y + size));
			const float start = top ? from.x : from.y, end = top ? to.x : to.y;
			const float unitsPerPixel = (end - start) / std::max(pixels, 1.0f);
			if (!std::isfinite(unitsPerPixel) || unitsPerPixel <= 0.0f)
				return;
			const float step = View2D::RulerStep(unitsPerPixel, c_LabelSpacingPixels * scale);
			const int subdivisions = View2D::RulerSubdivisions(step);
			const double minor = static_cast<double>(step) / subdivisions;
			const double first = std::floor(start / minor), last = std::ceil(end / minor);
			if (last - first > c_MaxRulerMarks)
				return;
			for (double index = first; index <= last; index += 1.0)
			{
				const float value = static_cast<float>(index * minor);
				const glm::vec2 point = ToScreen(frame, top ? glm::vec2(value, 0.0f) : glm::vec2(0.0f, value));
				const long long whole = static_cast<long long>(index);
				const bool labeled = whole % subdivisions == 0;
				const bool half = subdivisions == 4 ? whole % 2 == 0 : false;
				const float length = labeled ? size : (half ? size * 0.45f : size * 0.3f);
				const ImU32 color = labeled ? Theme::TextMuted : Theme::TextDisabled;
				if (top)
				{
					const float x = std::floor(point.x) + 0.5f;
					if (x < min.x + size)
						continue;
					drawList->AddLine(ImVec2(x, min.y + size - length), ImVec2(x, min.y + size), color);
					if (labeled)
						drawList->AddText(ImGui::GetFont(), fontSize, ImVec2(x + 3.0f * scale, min.y + 1.0f * scale), Theme::TextMuted,
							View2D::RulerLabel(value, step).c_str());
				}
				else
				{
					const float y = std::floor(point.y) + 0.5f;
					if (y < min.y + size)
						continue;
					drawList->AddLine(ImVec2(min.x + size - length, y), ImVec2(min.x + size, y), color);
					if (labeled)
						AddTextUpward(drawList, fontSize, ImVec2(min.x + 1.0f * scale, y - 3.0f * scale), Theme::TextMuted,
							View2D::RulerLabel(value, step).c_str());
				}
			}
		};
		// The left ruler's marks first, so the top-left corner square covers any label running into it.
		marks(false);
		marks(true);
		drawList->AddRectFilled(ImVec2(min.x, min.y), ImVec2(min.x + size, min.y + size), fill);
		drawList->AddLine(ImVec2(min.x, min.y + size - 0.5f), ImVec2(min.x + size, min.y + size - 0.5f), Theme::BorderStrong);
		drawList->AddLine(ImVec2(min.x + size - 0.5f, min.y), ImVec2(min.x + size - 0.5f, min.y + size), Theme::BorderStrong);

		// Where the mouse is, on both rulers.
		const ImVec2 mouse = ImGui::GetMousePos();
		if (mouse.x >= min.x + size && mouse.x <= max.x && mouse.y >= min.y + size && mouse.y <= max.y)
		{
			drawList->AddLine(ImVec2(std::floor(mouse.x) + 0.5f, min.y), ImVec2(std::floor(mouse.x) + 0.5f, min.y + size), Theme::Accent);
			drawList->AddLine(ImVec2(min.x, std::floor(mouse.y) + 0.5f), ImVec2(min.x + size, std::floor(mouse.y) + 0.5f), Theme::Accent);
		}
		drawList->PopClipRect();
	}

	std::string ViewportGuides::TakeFinishedChange()
	{
		return std::exchange(m_FinishedChange, std::string());
	}

}
