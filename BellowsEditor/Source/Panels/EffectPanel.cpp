#include "EffectPanel.h"

#include "EditorLayer.h"
#include "EditorTheme.h"
#include "EditorUI.h"
#include "EffectLayers.h"
#include "IconsLucide.h"

#include "Bellows/Scene/Components.h"
#include "Bellows/Scene/EffectSystem.h"
#include "Bellows/Scene/Scene.h"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <string>

namespace Bellows {

	namespace {

		constexpr float c_ListWidth = 210.0f;
		constexpr float c_RowHeight = 28.0f;
		constexpr float c_RulerHeight = 24.0f;
		constexpr float c_EdgeGrab = 6.0f;		// Pixels either side of a bar's right edge that take its length
		constexpr float c_SnapSeconds = 0.01f;

		const char* KindIcon(EffectLayerKind kind)
		{
			switch (kind)
			{
				case EffectLayerKind::Particles:	return ICON_FLAME;
				case EffectLayerKind::MeshDebris:	return ICON_BOX;
				case EffectLayerKind::Trail:		return ICON_SPLINE;
				case EffectLayerKind::Beam:			return ICON_ZAP;
				case EffectLayerKind::EffectShape:	return ICON_CIRCLE_DASHED;
				case EffectLayerKind::Light:		return ICON_LIGHTBULB;
				case EffectLayerKind::Sound:		return ICON_VOLUME_2;
				case EffectLayerKind::CameraShake:	return ICON_ACTIVITY;
			}
			return ICON_SPARKLES;
		}

		ImU32 KindColor(EffectLayerKind kind)
		{
			switch (kind)
			{
				case EffectLayerKind::Particles:	return Theme::Accent;
				case EffectLayerKind::MeshDebris:	return Theme::Neutral;
				case EffectLayerKind::Trail:
				case EffectLayerKind::Beam:
				case EffectLayerKind::EffectShape:	return Theme::Success;
				case EffectLayerKind::Light:		return Theme::Warning;
				case EffectLayerKind::Sound:		return Theme::Info;
				case EffectLayerKind::CameraShake:	return Theme::Error;
			}
			return Theme::Neutral;
		}

		// 'color' with its alpha set (0-255).
		ImU32 WithAlpha(ImU32 color, int alpha)
		{
			return (color & ~IM_COL32_A_MASK) | (static_cast<ImU32>(alpha) << IM_COL32_A_SHIFT);
		}

		float Snap(float seconds)
		{
			return std::round(seconds / c_SnapSeconds) * c_SnapSeconds;
		}

	}

	void EffectPanel::OnImGuiRender()
	{
		if (!m_Editor.IsInEffectMode())
			return;
		const float scale = Theme::GetScale();
		ImGui::SetNextWindowSize(ImVec2(760.0f * scale, 240.0f * scale), ImGuiCond_FirstUseEver);
		if (!ImGui::Begin(WindowName))
		{
			ImGui::End();
			return;
		}
		Entity root = m_Editor.GetEffectRoot();
		if (!root)
		{
			UI::TextMutedWrapped("An effect has one entity at the top, with its layers under it. Move the others under it to see its layers here.");
			ImGui::End();
			return;
		}
		DrawToolbar(root);
		ImGui::Separator();
		DrawLayers(root);
		ImGui::End();
	}

	void EffectPanel::DrawToolbar(Entity root)
	{
		const bool editing = m_Editor.GetSceneState() == SceneState::Edit;
		ImGui::BeginDisabled(!editing);
		const bool playing = m_Editor.IsEffectPreviewPlaying();
		if (ImGui::Button(playing ? ICON_PAUSE "  Stop Preview" : ICON_PLAY "  Preview"))
		{
			if (playing)
				m_Editor.StopEffectPreview();
			else
				m_Editor.PlayEffectPreview();
		}
		UI::Tooltip(playing ? "Stops the preview: every layer shows as you edit it" : "Plays the effect over and over in the view, as a game would");
		ImGui::SameLine();
		if (ImGui::Button(ICON_SKIP_BACK "  Restart"))
			m_Editor.PlayEffectPreview();
		UI::Tooltip("Plays the preview from the start");
		ImGui::EndDisabled();

		ImGui::SameLine();
		const std::string time = playing ? fmt::format("{:.2f} s", m_Editor.GetEffectPreviewTime()) : std::string("Stopped");
		ImGui::AlignTextToFramePadding();
		UI::TextMuted(time.c_str());

		ImGui::SameLine();
		ImGui::AlignTextToFramePadding();
		ImGui::TextUnformatted("Length");
		ImGui::SameLine();
		float length = m_Editor.GetEffectLength();
		ImGui::SetNextItemWidth(90.0f * Theme::GetScale());
		ImGui::DragFloat("##Length", &length, 0.01f, Effect::MinLength, Effect::MaxLength, "%.2f s", ImGuiSliderFlags_AlwaysClamp);
		if (ImGui::IsItemDeactivatedAfterEdit())
			m_Editor.SetEffectLength(length);
		UI::Tooltip("Seconds the effect lasts. Layers that last to its end stop here; then it finishes once its last particle has died");

		ImGui::SameLine();
		ImGui::BeginDisabled(!editing);
		UI::PushPrimaryButtonColors();
		if (ImGui::Button(ICON_PLUS "  Add Layer"))
			ImGui::OpenPopup("AddEffectLayer");
		UI::PopPrimaryButtonColors();
		ImGui::EndDisabled();
		DrawAddLayerMenu(root);
	}

	void EffectPanel::DrawAddLayerMenu(Entity root)
	{
		if (!ImGui::BeginPopup("AddEffectLayer"))
			return;
		for (int i = 0; i < c_EffectLayerKindCount; i++)
		{
			const EffectLayerKind kind = static_cast<EffectLayerKind>(i);
			const std::string label = std::string(KindIcon(kind)) + "  " + EffectLayers::GetLabel(kind);
			if (ImGui::MenuItem(label.c_str()))
			{
				// New layers start where the preview is, so they show up at once.
				const float start = m_Editor.IsEffectPreviewPlaying() ? Snap(m_Editor.GetEffectPreviewTime()) : 0.0f;
				Entity layer = EffectLayers::Add(*root.GetScene(), root, kind, start);
				m_Editor.Select(layer);
				m_Editor.CommitChange(std::string("Add ") + EffectLayers::GetLabel(kind) + " layer");
				if (m_Editor.IsEffectPreviewPlaying())
					m_Editor.PlayEffectPreview();
			}
		}
		ImGui::EndPopup();
	}

	void EffectPanel::DrawLayers(Entity root)
	{
		const float scale = Theme::GetScale();
		const float rowHeight = c_RowHeight * scale;
		const float rulerHeight = c_RulerHeight * scale;
		const float listWidth = c_ListWidth * scale;
		const float length = m_Editor.GetEffectLength();
		const bool editing = m_Editor.GetSceneState() == SceneState::Edit;

		std::vector<Entity> layers;
		for (Entity child : root.GetChildren())
		{
			if (child.HasComponent<EffectLayerComponent>())
				layers.push_back(child);
		}
		if (layers.empty())
		{
			ImGui::Spacing();
			UI::TextMutedWrapped("No layers yet. Add Layer puts particles, mesh debris, a trail, beam or effect shape, a light, "
				"a sound or a camera shake in the effect, each with its own start and length.");
			return;
		}

		ImGui::BeginChild("EffectLayers", ImVec2(0.0f, 0.0f), ImGuiChildFlags_None, ImGuiWindowFlags_HorizontalScrollbar);
		ImDrawList* draw = ImGui::GetWindowDrawList();
		const ImVec2 origin = ImGui::GetCursorScreenPos();
		const float canvasLeft = origin.x + listWidth;
		// The whole effect fits the width the panel has, or is drawn wider with a scrollbar.
		// Room is left past the end for the last ruler label.
		const float fitted = (ImGui::GetContentRegionAvail().x - listWidth - 48.0f * scale) / std::max(length, Effect::MinLength);
		m_PixelsPerSecond = std::max(fitted / scale, 40.0f);
		const float pixelsPerSecond = m_PixelsPerSecond * scale;
		const float canvasRight = canvasLeft + length * pixelsPerSecond;
		const auto timeToX = [&](float seconds) { return canvasLeft + seconds * pixelsPerSecond; };
		const auto xToTime = [&](float x) { return (x - canvasLeft) / pixelsPerSecond; };

		// The ruler.
		const float step = EffectLayers::GetRulerStep(pixelsPerSecond, 56.0f * scale);
		const float rulerBottom = origin.y + rulerHeight;
		draw->AddLine(ImVec2(canvasLeft, rulerBottom), ImVec2(canvasRight, rulerBottom), Theme::Border);
		for (int tick = 0; ; tick++)
		{
			const float seconds = static_cast<float>(tick) * step;
			if (seconds > length + 1e-4f)
				break;
			const float x = timeToX(seconds);
			draw->AddLine(ImVec2(x, rulerBottom - 6.0f * scale), ImVec2(x, rulerBottom), Theme::BorderStrong);
			const std::string label = step < 1.0f ? fmt::format("{:.2f}", seconds) : fmt::format("{:.0f} s", seconds);
			draw->AddText(ImVec2(x + 3.0f * scale, origin.y + 2.0f * scale), Theme::TextMuted, label.c_str());
		}

		const std::vector<UUID>& selection = m_Editor.GetSelection();
		bool committed = false;
		for (size_t index = 0; index < layers.size(); index++)
		{
			Entity layerEntity = layers[index];
			EffectLayerComponent& layer = layerEntity.GetComponent<EffectLayerComponent>();
			const EffectLayerKind kind = EffectLayers::GetKind(layerEntity);
			const UUID id = layerEntity.GetUUID();
			ImGui::PushID(static_cast<int>(index));
			const float top = rulerBottom + 4.0f * scale + static_cast<float>(index) * rowHeight;
			const bool selected = std::find(selection.begin(), selection.end(), id) != selection.end();
			if (selected)
				draw->AddRectFilled(ImVec2(origin.x, top), ImVec2(std::max(canvasRight, origin.x + listWidth) + 8.0f * scale, top + rowHeight), Theme::Selection, 4.0f * scale);

			// The layer's name: click to pick it.
			ImGui::SetCursorScreenPos(ImVec2(origin.x + 6.0f * scale, top + (rowHeight - ImGui::GetFrameHeight()) * 0.5f));
			ImGui::PushStyleColor(ImGuiCol_Text, Theme::ToVec4(KindColor(kind)));
			ImGui::AlignTextToFramePadding();
			ImGui::TextUnformatted(KindIcon(kind));
			ImGui::PopStyleColor();
			ImGui::SameLine();
			const std::string name = layerEntity.GetName();
			if (ImGui::Selectable(name.c_str(), false, ImGuiSelectableFlags_None, ImVec2(listWidth - 40.0f * scale, 0.0f)))
				m_Editor.Select(layerEntity);
			UI::Tooltip(EffectLayers::GetLabel(kind));

			// Its bar, from its start to its end; a camera shake's, as long as the shake.
			const float end = kind == EffectLayerKind::CameraShake && layer.Duration <= 0.0f
				? std::min(layer.Start + layer.ShakeLength, length) : EffectSystem::GetLayerEnd(layer, length);
			const float barLeft = timeToX(std::min(layer.Start, length));
			const float barRight = std::max(timeToX(end), barLeft + 4.0f * scale);
			const ImVec2 barMin(barLeft, top + 5.0f * scale);
			const ImVec2 barMax(barRight, top + rowHeight - 5.0f * scale);
			const ImU32 color = KindColor(kind);
			draw->AddRectFilled(barMin, barMax, WithAlpha(color, selected ? 150 : 96), 4.0f * scale);
			draw->AddRect(barMin, barMax, WithAlpha(color, 220), 4.0f * scale);
			if (layer.ShakeStrength > 0.0f)
				draw->AddText(ImVec2(barMin.x + 4.0f * scale, barMin.y + 1.0f * scale), Theme::Text, ICON_ACTIVITY);

			ImGui::SetCursorScreenPos(ImVec2(barMin.x, barMin.y));
			ImGui::BeginDisabled(!editing);
			ImGui::InvisibleButton("##Bar", ImVec2(std::max(barMax.x - barMin.x, 1.0f) + c_EdgeGrab * scale, barMax.y - barMin.y));
			ImGui::EndDisabled();
			const float mouseX = ImGui::GetIO().MousePos.x;
			const bool nearEdge = std::abs(mouseX - barRight) <= c_EdgeGrab * scale;
			if (ImGui::IsItemHovered())
			{
				if (nearEdge)
					ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
				const std::string tip = layer.Duration > 0.0f ? fmt::format("Starts at {:.2f} s, lasts {:.2f} s. Drag to move it; drag its right edge to make it longer or shorter", layer.Start, layer.Duration)
					: fmt::format("Starts at {:.2f} s and lasts to the effect's end. Drag to move it; drag its right edge to give it a length", layer.Start);
				UI::Tooltip(tip.c_str());
			}
			if (ImGui::IsItemActivated())
			{
				m_Dragging = id;
				m_DraggingEnd = nearEdge;
				m_DragOffset = xToTime(mouseX) - layer.Start;
				m_Editor.Select(layerEntity);
			}
			if (ImGui::IsItemActive() && m_Dragging == id)
			{
				if (m_DraggingEnd)
					layer.Duration = std::clamp(Snap(xToTime(mouseX) - layer.Start), c_SnapSeconds, EffectLayerComponent::MaxTime);
				else
					layer.Start = std::clamp(Snap(xToTime(mouseX) - m_DragOffset), 0.0f, std::max(length - c_SnapSeconds, 0.0f));
			}
			if (ImGui::IsItemDeactivated() && m_Dragging == id)
			{
				m_Dragging = 0;
				m_Editor.CommitChange(m_DraggingEnd ? "Change layer length" : "Move layer");
				committed = true;
			}
			ImGui::PopID();
		}

		// The preview's playhead.
		if (m_Editor.IsEffectPreviewPlaying())
		{
			const float x = timeToX(std::min(m_Editor.GetEffectPreviewTime(), length));
			const float bottom = rulerBottom + 4.0f * scale + static_cast<float>(layers.size()) * rowHeight;
			draw->AddLine(ImVec2(x, origin.y), ImVec2(x, bottom), Theme::Accent, 2.0f * scale);
		}
		ImGui::SetCursorScreenPos(ImVec2(origin.x, rulerBottom + 4.0f * scale + static_cast<float>(layers.size()) * rowHeight + 4.0f * scale));
		ImGui::Dummy(ImVec2(std::max(canvasRight - origin.x, 1.0f), 1.0f));
		ImGui::EndChild();
		// A moved layer shows in the preview from the start.
		if (committed && m_Editor.IsEffectPreviewPlaying())
			m_Editor.PlayEffectPreview();
	}

}
