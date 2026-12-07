#include "SpriteFramesEditor.h"

#include "EditorTheme.h"
#include "EditorUI.h"
#include "IconsLucide.h"
#include "SpriteFramesEditing.h"
#include "TileGrid.h"

#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Core/Log.h"
#include "Bellows/Scripting/ScriptApi.h"
#include "Bellows/ImGui/ImGuiRenderer.h"

#include <imgui.h>

#include <algorithm>
#include <cstdio>
#include <optional>

namespace Bellows {

	namespace {

		constexpr const char* c_FramePayload = "BELLOWS_SPRITE_FRAME";
		constexpr int c_MaxCells = 1 << 20;

	}

	namespace UI {

		std::optional<SpriteFrameImage> GetSpriteFrameImage(const SpriteClip& clip, const SpriteFrame& frame)
		{
			const std::string& path = frame.Texture.empty() ? clip.Texture : frame.Texture;
			if (path.empty())
				return std::nullopt;
			SpriteFrameImage image;
			image.Texture = AssetManager::GetTexture(path, TextureColorSpace::Linear);
			if (!image.Texture)
				return std::nullopt;
			const glm::ivec2 size(static_cast<int>(image.Texture->GetWidth()), static_cast<int>(image.Texture->GetHeight()));
			glm::ivec4 rect(0, 0, size);
			if (frame.Texture.empty())
			{
				const std::optional<glm::ivec4> cell = clip.Grid.GetCellRect(frame.Cell, size, c_MaxCells);
				if (!cell)
					return std::nullopt;
				rect = *cell;
			}
			image.Uv0 = ImVec2(static_cast<float>(rect.x) / static_cast<float>(size.x), static_cast<float>(rect.y) / static_cast<float>(size.y));
			image.Uv1 = ImVec2(static_cast<float>(rect.x + rect.z) / static_cast<float>(size.x), static_cast<float>(rect.y + rect.w) / static_cast<float>(size.y));
			image.Pixels = glm::vec2(rect.z, rect.w);
			return image;
		}

		void DrawSpriteFrameFitted(ImDrawList* drawList, const SpriteFrameImage& image, ImVec2 min, ImVec2 max)
		{
			const glm::vec2 box(max.x - min.x, max.y - min.y);
			if (image.Pixels.x <= 0.0f || image.Pixels.y <= 0.0f || box.x <= 0.0f || box.y <= 0.0f)
				return;
			float scale = std::min(box.x / image.Pixels.x, box.y / image.Pixels.y);
			// Enlarged, it's drawn sharp in whole pixels (pixel art stays even); shrunk, it's smoothed.
			const bool enlarged = scale >= 1.0f;
			if (enlarged)
				scale = std::floor(scale);
			const glm::vec2 size = image.Pixels * scale;
			const ImVec2 corner(std::floor(min.x + (box.x - size.x) * 0.5f), std::floor(min.y + (box.y - size.y) * 0.5f));
			if (enlarged)
				ImGuiRenderer::SetNearestSampling(drawList, true);
			drawList->AddImage(ImTextureRef(reinterpret_cast<ImTextureID>(image.Texture->GetHandle())), corner,
				ImVec2(corner.x + size.x, corner.y + size.y), image.Uv0, image.Uv1);
			if (enlarged)
				ImGuiRenderer::SetNearestSampling(drawList, false);
		}

	}

	void SpriteFramesEditor::Changed(const Ref<SpriteFrames>& frames, const std::string& assetPath)
	{
		if (m_PendingSave && m_PendingSave != frames)
			Save();
		m_PendingSave = frames;
		m_PendingPath = assetPath;
	}

	void SpriteFramesEditor::SaveWhenIdle()
	{
		if (m_PendingSave && !ImGui::IsAnyItemActive())
			Save();
	}

	void SpriteFramesEditor::Save()
	{
		if (m_PendingSave && !AssetManager::SaveSpriteFrames(m_PendingSave, m_PendingPath))
			BW_ERROR("Could not save the sprite frames '{}'", m_PendingPath);
		m_PendingSave.reset();
		m_PendingPath.clear();
	}

	void SpriteFramesEditor::Draw(const Ref<SpriteFrames>& frames, const std::string& assetPath, const std::string& focusClip)
	{
		if (m_Shown != frames.get())
		{
			m_Shown = frames.get();
			SelectClip(std::max(frames->FindClip(focusClip), 0));
			m_PreviewPaused = false;
		}

		ImGui::PushID(assetPath.c_str());
		const uint64_t versionBefore = frames->GetVersion();
		DrawClipList(*frames);
		const std::vector<SpriteClip>& clips = frames->GetClips();
		if (clips.empty())
		{
			UI::TextMuted("No clips yet. Add one with the + button above.");
			if (frames->GetVersion() != versionBefore)
				Changed(frames, assetPath);
			ImGui::PopID();
			return;
		}
		m_Clip = std::clamp(m_Clip, 0, static_cast<int>(clips.size()) - 1);

		SpriteClip clip = clips[m_Clip];
		// Each clip gets its own widget IDs, so a field still being typed in when another clip is picked
		// doesn't carry its text over to it.
		ImGui::PushID(m_Clip);
		bool changed = DrawClipSettings(*frames, clip);
		DrawPreview(clip);
		changed |= DrawFrameStrip(clip);
		changed |= DrawSheet(clip);
		ImGui::PopID();
		if (changed && !frames->SetClip(static_cast<size_t>(m_Clip), clip))
			BW_ERROR("The clip '{}' could not be changed", clip.Name);
		if (frames->GetVersion() != versionBefore)
			Changed(frames, assetPath);
		ImGui::PopID();
	}

	void SpriteFramesEditor::SelectClip(int clip)
	{
		// Everything shown for the clip before (its frame, name being typed, preview) starts afresh,
		// even when the index is the same: the list may have changed under it.
		m_Clip = clip;
		m_Frame = -1;
		m_LastAddedCell = -1;
		m_NameEditClip = -1;
		m_PreviewClip = -1;
	}

	void SpriteFramesEditor::DrawClipList(SpriteFrames& frames)
	{
		UI::SectionHeader("Clips");
		const std::vector<SpriteClip>& clips = frames.GetClips();
		const float row = ImGui::GetTextLineHeightWithSpacing();
		const float rows = std::clamp(static_cast<float>(clips.size()), 2.0f, 7.0f);
		if (ImGui::BeginChild("##Clips", ImVec2(0.0f, row * rows + ImGui::GetStyle().WindowPadding.y * 2.0f), ImGuiChildFlags_Borders))
		{
			for (size_t index = 0; index < clips.size(); index++)
			{
				const SpriteClip& clip = clips[index];
				ImGui::PushID(static_cast<int>(index));
				const bool selected = static_cast<int>(index) == m_Clip;
				if (ImGui::Selectable(clip.Name.c_str(), selected, ImGuiSelectableFlags_AllowOverlap))
				{
					if (!selected)
						SelectClip(static_cast<int>(index));
				}
				char details[96];
				std::snprintf(details, sizeof(details), "%zu frame%s  %.4g fps%s", clip.Frames.size(), clip.Frames.size() == 1 ? "" : "s",
					clip.Fps, clip.Loop ? "  loop" : "  once");
				const float width = ImGui::CalcTextSize(details).x;
				ImGui::SameLine();
				const float room = ImGui::GetContentRegionAvail().x;
				if (room > width)
					ImGui::SetCursorPosX(ImGui::GetCursorPosX() + room - width);
				ImGui::TextDisabled("%s", details);
				ImGui::PopID();
			}
		}
		ImGui::EndChild();

		const bool any = !clips.empty();
		if (UI::IconButton(ICON_PLUS, "New clip (it starts with the selected clip's sheet, and no frames)"))
		{
			SpriteClip clip;
			if (any)
			{
				clip.Texture = clips[m_Clip].Texture;
				clip.Grid = clips[m_Clip].Grid;
				clip.Fps = clips[m_Clip].Fps;
			}
			clip.Name = frames.MakeUniqueName(any ? "Clip" : "Idle");
			if (frames.AddClip(std::move(clip)))
				SelectClip(static_cast<int>(frames.GetClips().size()) - 1);
		}
		ImGui::SameLine();
		ImGui::BeginDisabled(!any);
		if (UI::IconButton(ICON_COPY, "Duplicate the selected clip"))
		{
			SpriteClip copy = clips[m_Clip];
			copy.Name = frames.MakeUniqueName(copy.Name);
			if (frames.AddClip(std::move(copy)))
				SelectClip(static_cast<int>(frames.GetClips().size()) - 1);
		}
		ImGui::SameLine();
		if (UI::IconButton(ICON_TRASH_2, "Delete the selected clip"))
		{
			frames.RemoveClip(static_cast<size_t>(m_Clip));
			SelectClip(std::max(m_Clip - 1, 0));
		}
		ImGui::SameLine();
		ImGui::BeginDisabled(m_Clip <= 0);
		if (UI::IconButton(ICON_ARROW_UP, "Move the clip up (the first clip plays when an animator names none)"))
		{
			frames.MoveClip(static_cast<size_t>(m_Clip), static_cast<size_t>(m_Clip - 1));
			SelectClip(m_Clip - 1);
		}
		ImGui::EndDisabled();
		ImGui::SameLine();
		ImGui::BeginDisabled(m_Clip + 1 >= static_cast<int>(frames.GetClips().size()));
		if (UI::IconButton(ICON_ARROW_DOWN, "Move the clip down"))
		{
			frames.MoveClip(static_cast<size_t>(m_Clip), static_cast<size_t>(m_Clip + 1));
			SelectClip(m_Clip + 1);
		}
		ImGui::EndDisabled();
		ImGui::EndDisabled();
	}

	bool SpriteFramesEditor::DrawClipSettings(SpriteFrames& frames, SpriteClip& clip)
	{
		bool changed = false;
		if (!UI::BeginPropertyGrid("SpriteClip"))
			return false;

		// The name changes when typing is done, and only to a name no other clip has.
		if (m_NameEditClip != m_Clip)
		{
			m_NameEdit = clip.Name;
			m_NameEditClip = m_Clip;
			m_NameTaken = false;
		}
		UI::Property("Name", m_NameEdit, "Scripts play the clip by this name: play(\"Run\")");
		if (ImGui::IsItemDeactivatedAfterEdit())
		{
			const int other = frames.FindClip(m_NameEdit);
			m_NameTaken = m_NameEdit.empty() || m_NameEdit.size() > SpriteClip::MaxNameLength || (other >= 0 && other != m_Clip);
			if (m_NameTaken)
			{
				// The field goes back to the clip's name; the message below says why.
				m_RefusedName = m_NameEdit;
				m_NameEdit = clip.Name;
			}
			else if (m_NameEdit != clip.Name)
			{
				clip.Name = m_NameEdit;
				changed = true;
			}
		}
		if (m_NameTaken)
		{
			UI::EndPropertyGrid();
			ImGui::PushStyleColor(ImGuiCol_Text, Theme::ToVec4(Theme::Error));
			if (m_RefusedName.empty())
				ImGui::TextWrapped("A clip needs a name.");
			else
				ImGui::TextWrapped("Another clip is named '%s'; each clip needs a name of its own.", m_RefusedName.c_str());
			ImGui::PopStyleColor();
			if (!UI::BeginPropertyGrid("SpriteClipSettings"))
				return changed;
		}
		std::string sheet = clip.Texture;
		if (UI::PropertyAsset("Sheet", sheet, AssetType::Texture, "The image the clip's cells are cut from (frames can also have images of their own)"))
		{
			// A first sheet sets the grid to what the image most likely holds.
			if (clip.Texture.empty() && clip.Frames.empty() && !sheet.empty())
			{
				if (Ref<Texture2D> texture = AssetManager::GetTexture(sheet, TextureColorSpace::Linear))
					clip.Grid = SpriteFramesEditing::GuessGrid({ static_cast<int>(texture->GetWidth()), static_cast<int>(texture->GetHeight()) });
			}
			clip.Texture = sheet;
			changed = true;
		}
		changed |= UI::PropertyIntPair("Cell Size", clip.Grid.CellSize, 1, SheetGrid::MaxCellSize, "One frame's width and height in the sheet, in pixels");
		changed |= UI::PropertyIntPair("Margin", clip.Grid.Margin, 0, SheetGrid::MaxGap, "Pixels left empty around the sheet's edge: left and right, top and bottom");
		changed |= UI::PropertyIntPair("Spacing", clip.Grid.Spacing, 0, SheetGrid::MaxGap, "Pixels left empty between neighboring cells");
		changed |= UI::Property("FPS", clip.Fps, 0.1f, SpriteClip::MinFps, SpriteClip::MaxFps, "%.3g", "Frames a second (a frame with Duration 2 shows twice as long)");
		changed |= UI::Property("Loop", clip.Loop, "Off: it stops on its last frame and sends 'animation finished'");
		UI::EndPropertyGrid();
		return changed;
	}

	void SpriteFramesEditor::DrawPreview(const SpriteClip& clip)
	{
		UI::SectionHeader("Preview");
		if (m_PreviewClip != m_Clip)
		{
			SpriteAnimation::Start(clip, m_Preview, 0, 1.0f);
			m_PreviewClip = m_Clip;
		}
		if (!m_PreviewPaused && !clip.Frames.empty())
		{
			if (!m_Preview.Playing)
				SpriteAnimation::Start(clip, m_Preview, 0, 1.0f);	// A clip that ends goes round in the preview
			SpriteAnimation::Advance(clip, m_Preview, ImGui::GetIO().DeltaTime, 1.0f);
		}
		const int shown = m_PreviewPaused && m_Frame >= 0 ? m_Frame : m_Preview.Frame;

		const float height = 128.0f * Theme::GetScale();
		const ImVec2 min = ImGui::GetCursorScreenPos();
		const ImVec2 max(min.x + ImGui::GetContentRegionAvail().x, min.y + height);
		ImDrawList* drawList = ImGui::GetWindowDrawList();
		drawList->AddRectFilled(min, max, Theme::Field, 4.0f * Theme::GetScale());
		ImGui::Dummy(ImVec2(max.x - min.x, height));
		const float pad = 6.0f * Theme::GetScale();
		if (shown >= 0 && static_cast<size_t>(shown) < clip.Frames.size())
		{
			if (const std::optional<UI::SpriteFrameImage> image = UI::GetSpriteFrameImage(clip, clip.Frames[shown]))
				UI::DrawSpriteFrameFitted(drawList, *image, ImVec2(min.x + pad, min.y + pad), ImVec2(max.x - pad, max.y - pad));
			else
			{
				const char* text = "This frame's image or cell is missing";
				const ImVec2 size = ImGui::CalcTextSize(text);
				drawList->AddText(ImVec2(min.x + (max.x - min.x - size.x) * 0.5f, min.y + (height - size.y) * 0.5f), Theme::TextDisabled, text);
			}
		}

		if (UI::IconButton(m_PreviewPaused ? ICON_PLAY : ICON_PAUSE, m_PreviewPaused ? "Play the preview" : "Pause the preview (it then shows the selected frame)"))
			m_PreviewPaused = !m_PreviewPaused;
		ImGui::SameLine();
		ImGui::AlignTextToFramePadding();
		if (clip.Frames.empty())
			ImGui::TextDisabled("No frames yet");
		else
			ImGui::TextDisabled("Frame %d of %zu   %.2f s", shown + 1, clip.Frames.size(), clip.GetSeconds());
	}

	bool SpriteFramesEditor::DrawFrameStrip(SpriteClip& clip)
	{
		bool changed = false;
		UI::SectionHeader("Frames");
		const float thumb = 52.0f * Theme::GetScale();
		const float gap = 4.0f * Theme::GetScale();
		const float height = thumb + ImGui::GetStyle().ScrollbarSize + ImGui::GetStyle().WindowPadding.y * 2.0f;
		std::optional<std::pair<size_t, size_t>> move;
		if (ImGui::BeginChild("##Frames", ImVec2(0.0f, height), ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar))
		{
			ImDrawList* drawList = ImGui::GetWindowDrawList();
			for (size_t index = 0; index < clip.Frames.size(); index++)
			{
				ImGui::PushID(static_cast<int>(index));
				if (index > 0)
					ImGui::SameLine(0.0f, gap);
				ImGui::InvisibleButton("##Frame", ImVec2(thumb, thumb));
				const ImVec2 min = ImGui::GetItemRectMin(), max = ImGui::GetItemRectMax();
				const bool selected = static_cast<int>(index) == m_Frame;
				if (ImGui::IsItemClicked(ImGuiMouseButton_Left))
					m_Frame = selected ? -1 : static_cast<int>(index);
				drawList->AddRectFilled(min, max, ImGui::IsItemHovered() ? Theme::FieldHovered : Theme::Field, 3.0f * Theme::GetScale());
				if (const std::optional<UI::SpriteFrameImage> image = UI::GetSpriteFrameImage(clip, clip.Frames[index]))
					UI::DrawSpriteFrameFitted(drawList, *image, ImVec2(min.x + 3.0f, min.y + 3.0f), ImVec2(max.x - 3.0f, max.y - 3.0f));
				char number[24];
				std::snprintf(number, sizeof(number), "%zu", index + 1);
				drawList->AddText(ImVec2(min.x + 3.0f, min.y + 1.0f), Theme::TextMuted, number);
				if (!clip.Frames[index].Event.empty())
				{
					const ImVec2 flagSize = ImGui::CalcTextSize(ICON_FLAG);
					drawList->AddText(ImVec2(max.x - flagSize.x - 3.0f, min.y + 1.0f), Theme::Accent, ICON_FLAG);
				}
				if (selected)
					drawList->AddRect(min, max, Theme::Accent, 3.0f * Theme::GetScale(), 2.0f * Theme::GetScale());
				if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
				{
					const SpriteFrame& frame = clip.Frames[index];
					const std::string event = frame.Event.empty() ? std::string() : "\nSends '" + frame.Event + "' when it shows.";
					if (frame.Texture.empty())
						ImGui::SetTooltip("Frame %zu: cell %d, %.3g frame%s long. Drag to move it.%s", index + 1, frame.Cell, frame.Duration, frame.Duration == 1.0f ? "" : "s", event.c_str());
					else
						ImGui::SetTooltip("Frame %zu: %s, %.3g frame%s long. Drag to move it.%s", index + 1, frame.Texture.c_str(), frame.Duration, frame.Duration == 1.0f ? "" : "s", event.c_str());
				}

				// Frames are dragged to a new place in the strip.
				if (ImGui::BeginDragDropSource())
				{
					const int dragged = static_cast<int>(index);
					ImGui::SetDragDropPayload(c_FramePayload, &dragged, sizeof(dragged));
					ImGui::Text("Frame %zu", index + 1);
					ImGui::EndDragDropSource();
				}
				if (ImGui::BeginDragDropTarget())
				{
					if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(c_FramePayload))
						move = std::make_pair(static_cast<size_t>(*static_cast<const int*>(payload->Data)), index);
					ImGui::EndDragDropTarget();
				}
				ImGui::PopID();
			}
			if (clip.Frames.empty())
				UI::CenteredText("Click cells of the sheet below, or drop images here");
		}
		ImGui::EndChild();
		// Images dropped from the Content panel become frames of their own.
		if (ImGui::BeginDragDropTarget())
		{
			if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(UI::AssetPayload))
			{
				const std::string dropped(static_cast<const char*>(payload->Data));
				if (AssetManager::GetAssetType(dropped) == AssetType::Texture && clip.Frames.size() < SpriteClip::MaxFrames)
				{
					SpriteFrame frame;
					frame.Texture = dropped;
					clip.Frames.push_back(frame);
					changed = true;
				}
			}
			ImGui::EndDragDropTarget();
		}
		if (move)
		{
			SpriteFramesEditing::MoveFrame(clip, move->first, move->second);
			m_Frame = static_cast<int>(std::min(move->second, clip.Frames.size() - 1));
			changed = true;
		}

		if (m_Frame >= static_cast<int>(clip.Frames.size()))
			m_Frame = -1;
		if (m_Frame >= 0)
		{
			SpriteFrame& frame = clip.Frames[m_Frame];
			ImGui::PushID(m_Frame);	// Each frame's own widget IDs, as for clips
			if (UI::BeginPropertyGrid("SpriteFrame"))
			{
				changed |= UI::Property("Duration", frame.Duration, 0.05f, SpriteFrame::MinDuration, SpriteFrame::MaxDuration, "%.3g",
					"How long the frame shows, in frames of the clip's rate: 2 holds it twice as long");
				const std::string before = frame.Event;
				if (UI::Property("Event", frame.Event, "Sent to scripts when the frame starts to show, like footstep or hit: ForgeScript "
					"'when footstep with who, clip', Python 'on_event(self, name, who, clip)'. Empty sends none"))
				{
					if (frame.Event.size() > SpriteFrame::MaxEventLength)
						frame.Event.resize(SpriteFrame::MaxEventLength);
					// One of the engine's own events would reach scripts listening for it with an animation's
					// values: it isn't taken.
					const size_t first = frame.Event.find_first_not_of(" \t\r\n");
					m_EventProblem.clear();
					if (first != std::string::npos && Scripting::IsEngineEventName(frame.Event.substr(first, frame.Event.find_last_not_of(" \t\r\n") - first + 1)))
					{
						m_EventProblem = "'" + frame.Event + "' is one of the engine's own events; choose another name.";
						frame.Event = before;
					}
					else
						changed = true;
				}
				if (frame.Texture.empty())
					changed |= UI::Property("Cell", frame.Cell, 0, c_MaxCells - 1, "The sheet's cell, numbered from 0 left to right, then top to bottom");
				else
					changed |= UI::PropertyAsset("Image", frame.Texture, AssetType::Texture, "The frame's own image, shown whole");
				UI::EndPropertyGrid();
			}
			ImGui::PopID();
			if (!m_EventProblem.empty())
				UI::TextMutedWrapped(m_EventProblem.c_str());
			ImGui::BeginDisabled(m_Frame == 0);
			if (UI::IconButton(ICON_CHEVRON_LEFT, "Move the frame earlier"))
			{
				SpriteFramesEditing::MoveFrame(clip, static_cast<size_t>(m_Frame), static_cast<size_t>(m_Frame - 1));
				m_Frame--;
				changed = true;
			}
			ImGui::EndDisabled();
			ImGui::SameLine();
			ImGui::BeginDisabled(m_Frame + 1 >= static_cast<int>(clip.Frames.size()));
			if (UI::IconButton(ICON_CHEVRON_RIGHT, "Move the frame later"))
			{
				SpriteFramesEditing::MoveFrame(clip, static_cast<size_t>(m_Frame), static_cast<size_t>(m_Frame + 1));
				m_Frame++;
				changed = true;
			}
			ImGui::EndDisabled();
			ImGui::SameLine();
			if (UI::IconButton(ICON_TRASH_2, "Remove the frame"))
			{
				clip.Frames.erase(clip.Frames.begin() + m_Frame);
				m_Frame = std::min(m_Frame, static_cast<int>(clip.Frames.size()) - 1);
				changed = true;
			}
			ImGui::SameLine();
		}
		ImGui::BeginDisabled(clip.Frames.empty());
		if (ImGui::Button(ICON_TRASH_2 "  Clear Frames"))
		{
			clip.Frames.clear();
			m_Frame = -1;
			m_LastAddedCell = -1;
			changed = true;
		}
		ImGui::EndDisabled();
		ImGui::SetItemTooltip("Removes every frame of this clip");
		return changed;
	}

	bool SpriteFramesEditor::DrawSheet(SpriteClip& clip)
	{
		bool changed = false;
		UI::SectionHeader("Sheet");
		const Ref<Texture2D> texture = clip.Texture.empty() ? nullptr : AssetManager::GetTexture(clip.Texture, TextureColorSpace::Linear);
		if (!texture)
		{
			UI::TextMuted(clip.Texture.empty() ? "Choose a Sheet above to cut frames from, or drop images onto the frames."
				: "The sheet's image could not be loaded: see the Console.");
			return false;
		}

		const glm::ivec2 image(static_cast<int>(texture->GetWidth()), static_cast<int>(texture->GetHeight()));
		const int count = clip.Grid.GetCellCount(image, c_MaxCells);
		ImGui::PushFont(Theme::GetFonts().Regular, 0.0f);
		ImGui::PushStyleColor(ImGuiCol_Text, Theme::ToVec4(Theme::TextDisabled));
		ImGui::TextWrapped("%d cells. Click one to add it as a frame; Shift+click adds every cell from the last one added.", count);
		ImGui::PopStyleColor();
		ImGui::PopFont();
		ImGui::BeginDisabled(count == 0 || clip.Frames.size() >= SpriteClip::MaxFrames);
		if (ImGui::Button(ICON_PLUS "  Add All Cells"))
		{
			SpriteFramesEditing::AddCells(clip, 0, count - 1);
			m_LastAddedCell = count - 1;
			changed = true;
		}
		ImGui::EndDisabled();
		ImGui::SetItemTooltip("Adds every cell of the sheet, in order, after the frames there are");

		// Each cell used shows where it first comes in the clip.
		std::vector<int> firstUse(static_cast<size_t>(count), -1);
		for (size_t index = clip.Frames.size(); index-- > 0;)
		{
			const SpriteFrame& frame = clip.Frames[index];
			if (frame.Texture.empty() && frame.Cell >= 0 && frame.Cell < count)
				firstUse[static_cast<size_t>(frame.Cell)] = static_cast<int>(index);
		}
		const float scale = UI::FitTileGridScale(glm::vec2(image), glm::vec2(ImGui::GetContentRegionAvail().x, 0.0f));
		const int selectedCell = m_Frame >= 0 && clip.Frames[m_Frame].Texture.empty() ? clip.Frames[m_Frame].Cell : -1;
		const UI::TileGridResult grid = UI::CellGrid("##SheetCells", clip.Grid, c_MaxCells, *texture, scale, selectedCell,
			[&](int cell, glm::vec2 min, glm::vec2)
			{
				if (firstUse[static_cast<size_t>(cell)] < 0)
					return;
				char number[24];
				std::snprintf(number, sizeof(number), "%d", firstUse[static_cast<size_t>(cell)] + 1);
				ImDrawList* drawList = ImGui::GetWindowDrawList();
				const ImVec2 size = ImGui::CalcTextSize(number);
				drawList->AddRectFilled(ImVec2(min.x, min.y), ImVec2(min.x + size.x + 4.0f, min.y + size.y), Theme::AccentMuted);
				drawList->AddText(ImVec2(min.x + 2.0f, min.y), Theme::SelectionText, number);
			});
		if (grid.Hovered >= 0)
			ImGui::SetTooltip("Cell %d (click to add it)", grid.Hovered);
		if (grid.Clicked >= 0 && clip.Frames.size() < SpriteClip::MaxFrames)
		{
			if (ImGui::GetIO().KeyShift && m_LastAddedCell >= 0 && m_LastAddedCell != grid.Clicked)
				SpriteFramesEditing::AddCells(clip, m_LastAddedCell + (grid.Clicked > m_LastAddedCell ? 1 : -1), grid.Clicked);
			else
				SpriteFramesEditing::AddCells(clip, grid.Clicked, grid.Clicked);
			m_LastAddedCell = grid.Clicked;
			changed = true;
		}
		return changed;
	}

}
