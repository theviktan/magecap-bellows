#include "TimelinePanel.h"

#include "EditorLayer.h"
#include "EditorTheme.h"
#include "EditorUI.h"
#include "IconsLucide.h"

#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Math/Easing.h"
#include "Bellows/Scene/Components.h"
#include "Bellows/Scene/Scene.h"
#include "Bellows/Scene/TimelineSystem.h"
#include "Bellows/Scene/Tweens.h"
#include "Bellows/Scripting/ScriptApi.h"
#include "Bellows/Scripting/TweenProperties.h"

#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <string>
#include <vector>

namespace Bellows {

	namespace {

		constexpr float c_TrackListWidth = 250.0f;
		constexpr float c_RowHeight = 26.0f;
		constexpr float c_RulerHeight = 24.0f;
		constexpr float c_KeyRadius = 6.0f;
		constexpr float c_DetailsHeight = 64.0f;
		constexpr float c_FrameRate = 60.0f;	// Keys snap to frames at this rate

		const TweenProperty* FindProperty(const std::string& name)
		{
			for (const TweenProperty& property : Scripting::GetTweenProperties())
			{
				if (property.Name == name)
					return &property;
			}
			return nullptr;
		}

		// Whether an entity has what a property needs (its Get throws when it doesn't).
		bool HasProperty(Entity entity, const TweenProperty& property)
		{
			try
			{
				property.Get(entity);
				return true;
			}
			catch (const std::exception&)
			{
				return false;
			}
		}

		// The entity and everything under it, each with its path of child names from 'player'.
		void CollectEntities(Entity entity, const std::string& path, std::vector<std::pair<Entity, std::string>>& out)
		{
			out.emplace_back(entity, path);
			for (Entity child : entity.GetChildren())
				CollectEntities(child, path.empty() ? child.GetName() : path + "/" + child.GetName(), out);
		}

		std::string TrackLabel(Entity player, const TimelineTrack& track)
		{
			std::string who = track.Target.empty() ? player.GetName() : track.Target.substr(track.Target.find_last_of('/') + 1);
			switch (track.Type)
			{
				case TimelineTrackType::Property: return who + "  " + track.Property;
				case TimelineTrackType::Event: return who + "  events";
				case TimelineTrackType::Clip: return who + "  clips";
			}
			return who;
		}

		const char* TrackIcon(TimelineTrackType type)
		{
			switch (type)
			{
				case TimelineTrackType::Property: return ICON_DIAMOND;
				case TimelineTrackType::Event: return ICON_FLAG;
				case TimelineTrackType::Clip: return ICON_PERSON_STANDING;
			}
			return ICON_DIAMOND;
		}

		ImU32 TrackColor(TimelineTrackType type)
		{
			switch (type)
			{
				case TimelineTrackType::Property: return IM_COL32(244, 116, 116, 255);
				case TimelineTrackType::Event: return IM_COL32(240, 185, 64, 255);
				case TimelineTrackType::Clip: return IM_COL32(110, 139, 255, 255);
			}
			return Theme::Text;
		}

		// The clips, blend spaces and states a clip key can play on an entity.
		std::vector<std::string> PlayableNames(Entity entity)
		{
			std::vector<std::string> names;
			const AnimatorComponent* animator = entity ? entity.TryGetComponent<AnimatorComponent>() : nullptr;
			const MeshRendererComponent* renderer = entity ? entity.TryGetComponent<MeshRendererComponent>() : nullptr;
			const MeshSkin* skin = renderer && renderer->RuntimeMesh ? renderer->RuntimeMesh->GetSkin() : nullptr;
			if (!animator)
				return names;
			if (skin)
			{
				for (const Ref<AnimationClip>& clip : skin->Clips)
					names.push_back(clip->GetName());
			}
			for (const AnimationState& state : animator->States)
				names.push_back(state.Name);
			return names;
		}

		// A key's ease as the panel shows it: "Straight", "Hold", or the style with each word capitalized ("Back Out").
		std::string EaseLabel(const std::string& ease)
		{
			if (ease.empty())
				return "Straight";
			if (ease == "hold")
				return "Hold";
			std::string label = ease;
			for (size_t i = 0; i < label.size(); i++)
			{
				if (i == 0 || label[i - 1] == ' ')
					label[i] = static_cast<char>(std::toupper(static_cast<unsigned char>(label[i])));
			}
			return label;
		}

		// Every ease a key can have, in the menu's order.
		std::vector<std::string> EaseChoices()
		{
			std::vector<std::string> eases = { "", "hold" };
			for (const std::string& style : Math::GetEaseStyleNames())
			{
				if (style != "linear")
					eases.push_back(style);
			}
			return eases;
		}

		std::string FormatSeconds(float seconds)
		{
			char text[32];
			std::snprintf(text, sizeof(text), "%.2f s", seconds);
			return text;
		}

	}

	float TimelinePanel::TimeToX(float seconds) const
	{
		return m_CanvasLeft + (seconds - m_ScrollSeconds) * m_PixelsPerSecond * Theme::GetScale();
	}

	float TimelinePanel::XToTime(float x) const
	{
		return m_ScrollSeconds + (x - m_CanvasLeft) / (m_PixelsPerSecond * Theme::GetScale());
	}

	float TimelinePanel::Snapped(float seconds, float length) const
	{
		if (!ImGui::GetIO().KeyAlt)
			seconds = std::round(seconds * c_FrameRate) / c_FrameRate;
		return std::clamp(seconds, 0.0f, length);
	}

	void TimelinePanel::BeforeChange(const Timeline& timeline)
	{
		m_UndoStack.push_back(timeline.ToJson());
		if (m_UndoStack.size() > MaxUndo)
			m_UndoStack.erase(m_UndoStack.begin());
		m_RedoStack.clear();
	}

	void TimelinePanel::Changed()
	{
		m_PendingSave = true;
		m_PreviewDirty = true;
	}

	void TimelinePanel::SaveWhenIdle()
	{
		if (!m_PendingSave || ImGui::IsAnyItemActive() || !m_Timeline)
			return;
		if (!AssetManager::SaveTimeline(m_Timeline, m_Path))
			BW_CORE_ERROR("Couldn't save the timeline '{}'", m_Path);
		m_PendingSave = false;
	}

	void TimelinePanel::Undo()
	{
		if (!m_Timeline || m_UndoStack.empty())
			return;
		m_RedoStack.push_back(m_Timeline->ToJson());
		m_Timeline->Assign(*Timeline::FromJson(m_UndoStack.back()));
		m_UndoStack.pop_back();
		m_SelectedKey = -1;
		Changed();
	}

	void TimelinePanel::Redo()
	{
		if (!m_Timeline || m_RedoStack.empty())
			return;
		m_UndoStack.push_back(m_Timeline->ToJson());
		m_Timeline->Assign(*Timeline::FromJson(m_RedoStack.back()));
		m_RedoStack.pop_back();
		m_SelectedKey = -1;
		Changed();
	}

	void TimelinePanel::RememberRestValue(Entity target, const TweenProperty* property)
	{
		if (!target || !property)
			return;
		for (const RestValue& rest : m_RestValues)
		{
			if (rest.Entity == target.GetUUID() && rest.Property == property)
				return;
		}
		try
		{
			m_RestValues.push_back({ target.GetUUID(), property, property->Get(target) });
		}
		catch (const std::exception&)
		{
		}
	}

	void TimelinePanel::StartPreview(Entity player, const Timeline& timeline)
	{
		if (m_Previewing)
			return;
		m_Previewing = true;
		m_RestValues.clear();
		for (const TimelineTrack& track : timeline.GetTracks())
		{
			if (track.Type == TimelineTrackType::Property)
				RememberRestValue(TimelineSystem::FindTarget(player, track.Target), FindProperty(track.Property));
		}
	}

	void TimelinePanel::EndPreview(bool restore)
	{
		if (!m_Previewing)
			return;
		m_Previewing = false;
		m_PreviewPlaying = false;
		const Ref<Scene>& scene = m_Editor.GetEditorScene();
		if (!restore)
		{
			m_RestValues.clear();
			return;
		}
		if (scene)
		{
			for (const RestValue& rest : m_RestValues)
			{
				Entity entity = scene->TryGetEntityByUUID(rest.Entity);
				if (!entity)
					continue;
				try
				{
					rest.Property->Set(entity, rest.Value);
				}
				catch (const std::exception&)
				{
				}
			}
		}
		m_RestValues.clear();
		// An edit made while previewing recorded the previewed values; this puts the scene back as it was.
		m_Editor.CommitChange("Timeline preview");
	}

	void TimelinePanel::ApplyPreview(Entity player, const Timeline& timeline)
	{
		if (!m_Previewing || !m_PreviewDirty)
			return;
		m_PreviewDirty = false;
		for (const TimelineTrack& track : timeline.GetTracks())
		{
			if (track.Type != TimelineTrackType::Property || track.Muted || track.Keys.empty())
				continue;
			Entity target = TimelineSystem::FindTarget(player, track.Target);
			const TweenProperty* property = FindProperty(track.Property);
			if (!target || !property)
				continue;
			// A track added during the preview gets its value back too.
			RememberRestValue(target, property);
			try
			{
				property->Set(target, Timeline::Sample(track, m_Time));
			}
			catch (const std::exception&)
			{
			}
		}
	}

	void TimelinePanel::AddKeyAtPlayhead(Entity player, Timeline& timeline, size_t trackIndex)
	{
		TimelineTrack track = timeline.GetTracks()[trackIndex];
		TimelineKey key;
		key.Time = Snapped(m_Time, timeline.GetLength());
		Entity target = TimelineSystem::FindTarget(player, track.Target);
		switch (track.Type)
		{
			case TimelineTrackType::Property:
			{
				const TweenProperty* property = FindProperty(track.Property);
				if (!target || !property || !HasProperty(target, *property))
					return;
				key.Value = property->Get(target);
				break;
			}
			case TimelineTrackType::Event:
				key.Text = "event";
				break;
			case TimelineTrackType::Clip:
			{
				const std::vector<std::string> names = PlayableNames(target);
				key.Text = names.empty() ? std::string() : names.front();
				break;
			}
		}
		// A key at the same time is replaced (the value now is what the user means at this moment).
		auto same = std::find_if(track.Keys.begin(), track.Keys.end(), [&](const TimelineKey& existing) { return std::abs(existing.Time - key.Time) < 0.5f / c_FrameRate; });
		BeforeChange(timeline);
		int selected = 0;
		if (same != track.Keys.end())
		{
			key.Ease = same->Ease;
			if (track.Type != TimelineTrackType::Property)
				key.Text = same->Text;
			*same = key;
			selected = static_cast<int>(same - track.Keys.begin());
		}
		else
		{
			track.Keys.push_back(key);
			std::stable_sort(track.Keys.begin(), track.Keys.end(), [](const TimelineKey& a, const TimelineKey& b) { return a.Time < b.Time; });
			for (size_t i = 0; i < track.Keys.size(); i++)
			{
				if (track.Keys[i].Time == key.Time)
					selected = static_cast<int>(i);
			}
		}
		timeline.SetTrack(trackIndex, track);
		m_SelectedTrack = static_cast<int>(trackIndex);
		m_SelectedKey = selected;
		Changed();
	}

	void TimelinePanel::OnImGuiRender(bool* open)
	{
		UI::PrepareDockedBackground(WindowName);
		m_ItemActive = false;
		if (!ImGui::Begin(WindowName, open))
		{
			m_Focused = false;
			m_Visible = false;
			ImGui::End();
			EndPreview();
			return;
		}
		m_Visible = true;
		m_Focused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);

		const bool editing = m_Editor.GetSceneState() == SceneState::Edit;
		Entity player = m_Editor.GetPrimarySelection();
		// In play mode the selection is the game's copy; the editor still edits the timeline file.
		TimelineComponent* component = player ? player.TryGetComponent<TimelineComponent>() : nullptr;
		if (!component || !editing)
			EndPreview();
		if (!component)
		{
			m_Player = 0;
			if (player && editing)
			{
				UI::CenteredText("This entity has no Timeline. Add one to animate it and the entities under it.", -14.0f * Theme::GetScale());
				const char* label = ICON_PLUS "  Add Timeline";
				const float width = ImGui::CalcTextSize(label).x + ImGui::GetStyle().FramePadding.x * 2.0f;
				ImGui::SetCursorPosX((ImGui::GetWindowWidth() - width) * 0.5f);
				UI::PushPrimaryButtonColors();
				if (ImGui::Button(label))
				{
					// A timeline file named after the entity, next to the scene's other timelines.
					const std::filesystem::path folder = AssetManager::GetAbsolutePath("Timelines");
					std::filesystem::create_directories(folder);
					std::string name = player.GetName();
					std::replace_if(name.begin(), name.end(), [](char c) { return std::string_view("\\/:*?\"<>|").find(c) != std::string_view::npos; }, '_');
					std::filesystem::path path = folder / (name + ".btimeline");
					for (int n = 2; std::filesystem::exists(path); n++)
						path = folder / (name + " " + std::to_string(n) + ".btimeline");
					const std::string assetPath = AssetManager::GetAssetPath(path);
					if (AssetManager::SaveTimeline(CreateRef<Timeline>(), assetPath))
					{
						TimelineComponent& added = player.AddComponent<TimelineComponent>();
						added.TimelinePath = assetPath;
						m_Editor.CommitChange("Add Timeline");
					}
				}
				UI::PopPrimaryButtonColors();
			}
			else
				UI::CenteredText(editing ? "Select an entity to animate it with a timeline" : "Timelines are edited while the game isn't playing");
			ImGui::End();
			return;
		}

		if (player.GetUUID() != m_Player || component->TimelinePath != m_Path)
		{
			EndPreview();
			if (component->TimelinePath != m_Path)
			{
				m_UndoStack.clear();
				m_RedoStack.clear();
			}
			m_Player = player.GetUUID();
			m_Path = component->TimelinePath;
			m_Time = 0.0f;
			m_ScrollSeconds = 0.0f;
			m_SelectedTrack = -1;
			m_SelectedKey = -1;
		}
		m_Timeline = m_Path.empty() ? nullptr : AssetManager::GetTimeline(m_Path);
		if (!m_Timeline)
		{
			UI::CenteredText(m_Path.empty() ? "Pick a timeline (.btimeline) in this entity's Timeline component, or make one with the Content panel's + > Timeline"
				: "This entity's timeline file couldn't be read");
			ImGui::End();
			return;
		}
		Timeline& timeline = *m_Timeline;
		if (m_SelectedTrack >= static_cast<int>(timeline.GetTracks().size()))
			m_SelectedTrack = -1;
		if (m_SelectedTrack < 0 || m_SelectedKey >= static_cast<int>(timeline.GetTracks()[m_SelectedTrack].Keys.size()))
			m_SelectedKey = -1;

		// Play advances the playhead in the editor; it stops at the end unless the timeline loops.
		if (m_PreviewPlaying && editing)
		{
			m_Time += ImGui::GetIO().DeltaTime;
			if (m_Time >= timeline.GetLength())
			{
				if (timeline.IsLooping())
					m_Time = std::fmod(m_Time, timeline.GetLength());
				else
				{
					m_Time = timeline.GetLength();
					m_PreviewPlaying = false;
				}
			}
			m_PreviewDirty = true;
		}
		m_Time = std::clamp(m_Time, 0.0f, timeline.GetLength());

		DrawToolbar(player, timeline);
		const float detailsHeight = c_DetailsHeight * Theme::GetScale();
		if (ImGui::BeginChild("##Tracks", ImVec2(0.0f, -detailsHeight), ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollWithMouse))
			DrawTracks(player, timeline);
		ImGui::EndChild();
		// Each key gets its own widget IDs, so an edit in progress doesn't carry over to the next key picked.
		const std::string playerID = std::to_string(static_cast<uint64_t>(player.GetUUID()));
		ImGui::PushID(playerID.c_str());
		ImGui::PushID(m_SelectedTrack);
		ImGui::PushID(m_SelectedKey);
		DrawKeyDetails(player, timeline);
		ImGui::PopID();
		ImGui::PopID();
		ImGui::PopID();

		if (editing)
			ApplyPreview(player, timeline);
		SaveWhenIdle();
		m_ItemActive = ImGui::IsAnyItemActive() && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
		ImGui::End();
	}

	void TimelinePanel::DrawToolbar(Entity player, Timeline& timeline)
	{
		const bool editing = m_Editor.GetSceneState() == SceneState::Edit;
		ImGui::BeginDisabled(!editing);
		if (UI::IconButton(ICON_SKIP_BACK, "To the start"))
		{
			StartPreview(player, timeline);
			m_Time = 0.0f;
			m_PreviewDirty = true;
		}
		ImGui::SameLine();
		if (UI::IconButton(m_PreviewPlaying ? ICON_PAUSE : ICON_PLAY, m_PreviewPlaying ? "Pause the preview" : "Play the timeline on the scene (a preview: Done puts the scene back)", m_PreviewPlaying))
		{
			StartPreview(player, timeline);
			if (!m_PreviewPlaying && m_Time >= timeline.GetLength())
				m_Time = 0.0f;
			m_PreviewPlaying = !m_PreviewPlaying;
		}
		ImGui::SameLine();
		if (UI::IconButton(ICON_SKIP_FORWARD, "To the end"))
		{
			StartPreview(player, timeline);
			m_Time = timeline.GetLength();
			m_PreviewDirty = true;
		}
		ImGui::EndDisabled();
		ImGui::SameLine();
		ImGui::AlignTextToFramePadding();
		ImGui::TextUnformatted(FormatSeconds(m_Time).c_str());

		ImGui::SameLine(0.0f, 24.0f * Theme::GetScale());
		ImGui::AlignTextToFramePadding();
		UI::TextMuted("Length");
		ImGui::SameLine();
		float length = timeline.GetLength();
		ImGui::SetNextItemWidth(80.0f * Theme::GetScale());
		const bool lengthChanged = ImGui::DragFloat("##Length", &length, 0.05f, Timeline::MinLength, Timeline::MaxLength, "%.2f s");
		// The undo step is the timeline before the drag, taken before its first change goes in.
		if (ImGui::IsItemActivated())
			BeforeChange(timeline);
		if (lengthChanged)
		{
			timeline.SetLength(length);
			Changed();
		}
		if (ImGui::IsItemHovered())
			UI::Tooltip("How long the timeline runs, in seconds. Keys past a shorter end move to it");
		ImGui::SameLine();
		bool loop = timeline.IsLooping();
		if (ImGui::Checkbox("Loop", &loop))
		{
			BeforeChange(timeline);
			timeline.SetLooping(loop);
			Changed();
		}
		if (ImGui::IsItemHovered())
			UI::Tooltip("Starts over at its end; off, it stops there and sends 'timeline finished'");

		ImGui::SameLine(0.0f, 24.0f * Theme::GetScale());
		ImGui::BeginDisabled(!editing);
		if (ImGui::Button(ICON_PLUS "  Track"))
			ImGui::OpenPopup("##AddTrack");
		ImGui::EndDisabled();
		if (ImGui::BeginPopup("##AddTrack"))
		{
			DrawAddTrackMenu(player, timeline);
			ImGui::EndPopup();
		}

		if (m_Previewing)
		{
			const char* label = ICON_CIRCLE_CHECK "  Done";
			const float width = ImGui::CalcTextSize(label).x + ImGui::GetStyle().FramePadding.x * 2.0f;
			const char* note = "Previewing on the scene";
			const float noteWidth = ImGui::CalcTextSize(note).x + ImGui::GetStyle().ItemSpacing.x;
			ImGui::SameLine();
			const float right = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
			ImGui::SetCursorPosX(std::max(right - width - noteWidth, ImGui::GetCursorPosX()));
			ImGui::AlignTextToFramePadding();
			ImGui::PushStyleColor(ImGuiCol_Text, Theme::ToVec4(Theme::Accent));
			ImGui::TextUnformatted(note);
			ImGui::PopStyleColor();
			ImGui::SameLine();
			if (ImGui::Button(label))
				EndPreview();
			if (ImGui::IsItemHovered())
				UI::Tooltip("Ends the preview: everything the timeline moved goes back as it was");
		}
	}

	void TimelinePanel::DrawAddTrackMenu(Entity player, Timeline& timeline)
	{
		std::vector<std::pair<Entity, std::string>> entities;
		CollectEntities(player, "", entities);
		const auto addTrack = [&](TimelineTrack track)
		{
			BeforeChange(timeline);
			if (timeline.AddTrack(std::move(track)))
			{
				m_SelectedTrack = static_cast<int>(timeline.GetTracks().size()) - 1;
				m_SelectedKey = -1;
				// The new track starts with a key of what it moves now; adding both is one undo step.
				const size_t steps = m_UndoStack.size();
				AddKeyAtPlayhead(player, timeline, timeline.GetTracks().size() - 1);
				if (m_UndoStack.size() > steps)
					m_UndoStack.pop_back();
			}
			Changed();
		};
		for (const auto& [entity, path] : entities)
		{
			const std::string label = path.empty() ? entity.GetName() + " (this entity)" : path;
			if (!ImGui::BeginMenu(label.c_str()))
				continue;
			// Properties first, then what any entity can have. local_position leads: it moves the entity with
			// whatever it's under, as rotation and scale do, while position is the world's.
			int shown = 0;
			std::vector<const TweenProperty*> properties;
			for (const TweenProperty& property : Scripting::GetTweenProperties())
			{
				// The Transform's properties are the entity's own (position, rotation, scale...), listed once.
				if (property.Name.rfind("Transform.", 0) == 0 || !HasProperty(entity, property))
					continue;
				if (property.Name == "local_position")
					properties.insert(properties.begin(), &property);
				else
					properties.push_back(&property);
			}
			for (const TweenProperty* each : properties)
			{
				const TweenProperty& property = *each;
				shown++;
				const std::string itemLabel = property.Name == "position" ? "position (in the world)" : property.Name;
				if (ImGui::MenuItem(itemLabel.c_str()))
				{
					TimelineTrack track;
					track.Target = path;
					track.Property = property.Name;
					addTrack(std::move(track));
				}
			}
			if (shown > 0)
				ImGui::Separator();
			if (ImGui::MenuItem(ICON_FLAG "  Events"))
			{
				TimelineTrack track;
				track.Type = TimelineTrackType::Event;
				track.Target = path;
				addTrack(std::move(track));
			}
			if (entity.HasComponent<AnimatorComponent>() && ImGui::MenuItem(ICON_PERSON_STANDING "  Animator clips"))
			{
				TimelineTrack track;
				track.Type = TimelineTrackType::Clip;
				track.Target = path;
				addTrack(std::move(track));
			}
			ImGui::EndMenu();
		}
	}

	void TimelinePanel::DrawTracks(Entity player, Timeline& timeline)
	{
		const float scale = Theme::GetScale();
		const bool editing = m_Editor.GetSceneState() == SceneState::Edit;
		const float rowHeight = c_RowHeight * scale;
		const float rulerHeight = c_RulerHeight * scale;
		const float listWidth = c_TrackListWidth * scale;
		const ImVec2 origin = ImGui::GetCursorScreenPos();
		const ImVec2 available = ImGui::GetContentRegionAvail();
		const float length = timeline.GetLength();
		ImDrawList* draw = ImGui::GetWindowDrawList();
		const std::vector<TimelineTrack>& tracks = timeline.GetTracks();

		m_CanvasLeft = origin.x + listWidth + 8.0f * scale;
		const float canvasRight = origin.x + available.x;
		const float canvasWidth = std::max(canvasRight - m_CanvasLeft, 50.0f);
		const float pixelsPerSecond = m_PixelsPerSecond * scale;
		// The ruler stays at the top while the rows scroll under it; its button comes first, so it takes the
		// mouse over a row scrolled beneath it.
		const float rulerTop = origin.y + ImGui::GetScrollY();
		const float viewBottom = rulerTop + ImGui::GetWindowHeight();
		const ImVec2 rulerMin(m_CanvasLeft, rulerTop);
		const ImVec2 rulerMax(canvasRight, rulerTop + rulerHeight);
		ImGui::SetCursorScreenPos(rulerMin);
		ImGui::InvisibleButton("##Ruler", ImVec2(canvasWidth, rulerHeight));
		if (editing && ImGui::IsItemActive())
		{
			StartPreview(player, timeline);
			m_PreviewPlaying = false;
			m_Time = Snapped(XToTime(ImGui::GetIO().MousePos.x), length);
			m_PreviewDirty = true;
		}
		if (ImGui::IsItemHovered())
			UI::Tooltip("Drag to see any moment of the timeline on the scene (Alt: between frames)");

		// The rows, under the ruler.
		draw->PushClipRect(ImVec2(origin.x, rulerMax.y), ImVec2(canvasRight, viewBottom), true);
		int removeTrack = -1;
		for (size_t index = 0; index < tracks.size(); index++)
		{
			const TimelineTrack& track = tracks[index];
			ImGui::PushID(static_cast<int>(index));
			const float top = origin.y + rulerHeight + 4.0f * scale + static_cast<float>(index) * rowHeight;
			const ImVec2 rowMin(origin.x, top);
			const ImVec2 rowMax(canvasRight, top + rowHeight);
			const bool selected = m_SelectedTrack == static_cast<int>(index);
			if (selected)
				draw->AddRectFilled(rowMin, rowMax, Theme::Selection, 4.0f * scale);
			else if (index % 2 == 1)
				draw->AddRectFilled(rowMin, rowMax, IM_COL32(255, 255, 255, 6), 4.0f * scale);

			// The track list: what it moves, and its buttons.
			Entity target = TimelineSystem::FindTarget(player, track.Target);
			const bool missing = !target || (track.Type == TimelineTrackType::Property && (!FindProperty(track.Property) || !HasProperty(target, *FindProperty(track.Property))));
			ImGui::SetCursorScreenPos(ImVec2(origin.x + 6.0f * scale, top + (rowHeight - ImGui::GetFrameHeight()) * 0.5f));
			ImGui::AlignTextToFramePadding();
			ImGui::PushStyleColor(ImGuiCol_Text, Theme::ToVec4(TrackColor(track.Type)));
			ImGui::TextUnformatted(TrackIcon(track.Type));
			ImGui::PopStyleColor();
			ImGui::SameLine();
			const std::string label = TrackLabel(player, track);
			const float buttonsWidth = (track.Type == TimelineTrackType::Property ? 3.0f : 2.0f) * (ImGui::GetFrameHeight() + 2.0f * scale);
			const float labelWidth = std::max(listWidth - buttonsWidth - ImGui::GetCursorScreenPos().x + origin.x - 4.0f * scale, 20.0f);
			ImGui::PushStyleColor(ImGuiCol_Text, Theme::ToVec4(missing ? Theme::Error : track.Muted ? Theme::TextDisabled : Theme::Text));
			if (ImGui::Selectable(label.c_str(), false, ImGuiSelectableFlags_None, ImVec2(labelWidth, 0.0f)))
			{
				m_SelectedTrack = static_cast<int>(index);
				m_SelectedKey = -1;
			}
			ImGui::PopStyleColor();
			if (ImGui::IsItemHovered())
			{
				const std::string tip = missing ? "'" + (track.Target.empty() ? player.GetName() : track.Target) + "' isn't under this entity, or has no '" + track.Property + "': the track is passed over"
					: (track.Target.empty() ? player.GetName() : track.Target) + (track.Type == TimelineTrackType::Property ? ", " + track.Property : "");
				UI::Tooltip(tip.c_str());
			}
			ImGui::SameLine(listWidth - buttonsWidth + 4.0f * scale + (origin.x - ImGui::GetWindowPos().x));
			ImGui::BeginDisabled(!editing);
			if (track.Type == TimelineTrackType::Property)
			{
				if (UI::IconButton(ICON_DIAMOND_PLUS, "Key its value now at the playhead"))
					AddKeyAtPlayhead(player, timeline, index);
				ImGui::SameLine(0.0f, 2.0f * scale);
			}
			if (UI::IconButton(track.Muted ? ICON_EYE_OFF : ICON_EYE, track.Muted ? "Muted: it does nothing. Click to turn it on" : "Mute: it does nothing until turned on again"))
			{
				BeforeChange(timeline);
				TimelineTrack muted = track;
				muted.Muted = !muted.Muted;
				timeline.SetTrack(index, muted);
				Changed();
			}
			ImGui::SameLine(0.0f, 2.0f * scale);
			if (UI::IconButton(ICON_X, "Remove this track"))
				removeTrack = static_cast<int>(index);
			ImGui::EndDisabled();

			// The keys. Double-click an empty spot to add one there.
			const float keyY = top + rowHeight * 0.5f;
			ImGui::SetCursorScreenPos(ImVec2(m_CanvasLeft, top));
			ImGui::InvisibleButton("##Row", ImVec2(canvasWidth, rowHeight));
			const bool rowHovered = ImGui::IsItemHovered();
			const ImVec2 mouse = ImGui::GetIO().MousePos;
			int hoveredKey = -1;
			draw->PushClipRect(ImVec2(m_CanvasLeft - c_KeyRadius * scale, top), ImVec2(canvasRight, top + rowHeight), true);
			const ImU32 color = track.Muted ? Theme::TextDisabled : TrackColor(track.Type);
			for (size_t k = 0; k < track.Keys.size(); k++)
			{
				const TimelineKey& key = track.Keys[k];
				const float x = TimeToX(key.Time);
				const float radius = c_KeyRadius * scale;
				const bool keySelected = selected && m_SelectedKey == static_cast<int>(k);
				if (std::abs(mouse.x - x) <= radius + 2.0f * scale && std::abs(mouse.y - keyY) <= radius + 2.0f * scale && rowHovered)
					hoveredKey = static_cast<int>(k);
				// A straight line to the next key shows the value moving; a held key's line is dashed.
				if (track.Type == TimelineTrackType::Property && k + 1 < track.Keys.size())
				{
					const float nextX = TimeToX(track.Keys[k + 1].Time);
					if (key.Ease == "hold")
					{
						for (float dash = x + radius; dash < nextX - radius; dash += 6.0f * scale)
							draw->AddLine(ImVec2(dash, keyY), ImVec2(std::min(dash + 3.0f * scale, nextX - radius), keyY), (color & 0x00FFFFFF) | 0x80000000, 1.5f * scale);
					}
					else
						draw->AddLine(ImVec2(x + radius, keyY), ImVec2(nextX - radius, keyY), (color & 0x00FFFFFF) | 0x80000000, 1.5f * scale);
				}
				const ImU32 fill = keySelected ? Theme::Text : color;
				if (track.Type == TimelineTrackType::Property)
				{
					draw->AddQuadFilled(ImVec2(x, keyY - radius), ImVec2(x + radius, keyY), ImVec2(x, keyY + radius), ImVec2(x - radius, keyY), fill);
					if (keySelected)
						draw->AddQuad(ImVec2(x, keyY - radius - 2.0f * scale), ImVec2(x + radius + 2.0f * scale, keyY), ImVec2(x, keyY + radius + 2.0f * scale),
							ImVec2(x - radius - 2.0f * scale, keyY), Theme::Accent, 2.0f * scale);
				}
				else
				{
					// Events and clips are flags with their name beside them.
					draw->AddRectFilled(ImVec2(x - 1.0f * scale, keyY - radius), ImVec2(x + 1.0f * scale, keyY + radius), fill);
					draw->AddTriangleFilled(ImVec2(x, keyY - radius), ImVec2(x + radius * 1.3f, keyY - radius * 0.5f), ImVec2(x, keyY), fill);
					draw->AddText(ImVec2(x + radius * 1.5f, keyY - ImGui::GetFontSize() * 0.5f), keySelected ? Theme::Text : Theme::TextMuted,
						key.Text.empty() ? "(unnamed)" : key.Text.c_str());
					if (keySelected)
						draw->AddRect(ImVec2(x - radius * 0.6f, keyY - radius - 2.0f * scale), ImVec2(x + radius * 1.5f, keyY + radius + 2.0f * scale), Theme::Accent, 2.0f * scale, 1.5f * scale);
				}
			}
			draw->PopClipRect();

			if (editing && ImGui::IsItemClicked(ImGuiMouseButton_Left))
			{
				m_SelectedTrack = static_cast<int>(index);
				m_SelectedKey = hoveredKey;
				if (hoveredKey >= 0)
				{
					m_DragTrack = static_cast<int>(index);
					m_DragKey = hoveredKey;
					m_DragOffset = track.Keys[hoveredKey].Time - XToTime(mouse.x);
					BeforeChange(timeline);
				}
			}
			if (editing && rowHovered && hoveredKey < 0 && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
			{
				// The playhead goes there, and the key takes the value shown there.
				StartPreview(player, timeline);
				m_Time = Snapped(XToTime(mouse.x), length);
				m_PreviewDirty = true;
				ApplyPreview(player, timeline);
				AddKeyAtPlayhead(player, timeline, index);
			}
			if (editing && rowHovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right))
			{
				m_SelectedTrack = static_cast<int>(index);
				m_SelectedKey = hoveredKey;
				if (hoveredKey >= 0)
					ImGui::OpenPopup("##KeyMenu");
			}
			if (ImGui::BeginPopup("##KeyMenu"))
			{
				if (m_SelectedKey >= 0 && m_SelectedKey < static_cast<int>(track.Keys.size()))
				{
					if (track.Type == TimelineTrackType::Property)
					{
						UI::TextMuted("To the next key");
						const std::string current = track.Keys[m_SelectedKey].Ease;
						for (const std::string& ease : EaseChoices())
						{
							if (ImGui::MenuItem(EaseLabel(ease).c_str(), nullptr, current == ease))
							{
								BeforeChange(timeline);
								TimelineTrack changed = track;
								changed.Keys[m_SelectedKey].Ease = ease;
								timeline.SetTrack(index, changed);
								Changed();
							}
						}
						ImGui::Separator();
					}
					if (ImGui::MenuItem(ICON_TRASH_2 "  Delete Key", "Delete"))
					{
						BeforeChange(timeline);
						TimelineTrack changed = track;
						changed.Keys.erase(changed.Keys.begin() + m_SelectedKey);
						timeline.SetTrack(index, changed);
						m_SelectedKey = -1;
						Changed();
					}
				}
				ImGui::EndPopup();
			}
			ImGui::PopID();
		}

		// Moving a key: it follows the mouse, on frames, and stays selected wherever it lands among the others.
		if (m_DragKey >= 0)
		{
			if (!ImGui::IsMouseDown(ImGuiMouseButton_Left) || m_DragTrack >= static_cast<int>(tracks.size()))
			{
				// A click that didn't move anything isn't an undo step.
				if (!m_UndoStack.empty() && m_UndoStack.back() == timeline.ToJson())
					m_UndoStack.pop_back();
				m_DragKey = -1;
				m_DragTrack = -1;
			}
			else if (ImGui::IsMouseDragging(ImGuiMouseButton_Left, 2.0f) && m_DragKey < static_cast<int>(tracks[m_DragTrack].Keys.size()))
			{
				TimelineTrack moved = tracks[m_DragTrack];
				const float time = Snapped(XToTime(ImGui::GetIO().MousePos.x) + m_DragOffset, length);
				if (time != moved.Keys[m_DragKey].Time)
				{
					TimelineKey key = moved.Keys[m_DragKey];
					key.Time = time;
					moved.Keys.erase(moved.Keys.begin() + m_DragKey);
					auto at = std::upper_bound(moved.Keys.begin(), moved.Keys.end(), time, [](float t, const TimelineKey& k) { return t < k.Time; });
					m_DragKey = static_cast<int>(at - moved.Keys.begin());
					moved.Keys.insert(at, key);
					timeline.SetTrack(static_cast<size_t>(m_DragTrack), moved);
					m_SelectedTrack = m_DragTrack;
					m_SelectedKey = m_DragKey;
					Changed();
				}
			}
		}

		if (removeTrack >= 0)
		{
			BeforeChange(timeline);
			timeline.RemoveTrack(static_cast<size_t>(removeTrack));
			m_SelectedTrack = -1;
			m_SelectedKey = -1;
			Changed();
		}

		// Past the end is shaded, so the timeline's length shows.
		const float endX = TimeToX(length);
		if (endX < canvasRight)
			draw->AddRectFilled(ImVec2(std::max(endX, m_CanvasLeft), rulerMax.y), ImVec2(canvasRight, viewBottom), IM_COL32(0, 0, 0, 60));
		draw->PopClipRect();

		// The ruler: seconds marked at a step that suits the zoom, over whatever scrolled under it.
		draw->AddRectFilled(ImVec2(origin.x, rulerTop), ImVec2(canvasRight, rulerMax.y + 4.0f * scale), ImGui::GetColorU32(ImGuiCol_WindowBg));
		draw->AddRectFilled(rulerMin, rulerMax, Theme::Field, 4.0f * scale);
		draw->AddText(ImVec2(origin.x + 6.0f * scale, rulerTop + (rulerHeight - ImGui::GetFontSize()) * 0.5f), Theme::TextMuted,
			tracks.size() == 1 ? "1 track" : (std::to_string(tracks.size()) + " tracks").c_str());
		float step = 0.1f;
		for (float candidate : { 0.1f, 0.25f, 0.5f, 1.0f, 2.0f, 5.0f, 10.0f, 30.0f, 60.0f, 300.0f })
		{
			step = candidate;
			if (candidate * pixelsPerSecond >= 70.0f * scale)
				break;
		}
		draw->PushClipRect(rulerMin, rulerMax, true);
		for (float t = std::floor(m_ScrollSeconds / step) * step; t <= std::min(length, XToTime(canvasRight)) + 1e-4f; t += step)
		{
			if (t < -1e-4f)
				continue;
			const float x = TimeToX(t);
			draw->AddLine(ImVec2(x, rulerMax.y - 6.0f * scale), ImVec2(x, rulerMax.y), Theme::TextDisabled);
			char text[16];
			std::snprintf(text, sizeof(text), step < 1.0f ? "%.2f" : "%.0f", t);
			draw->AddText(ImVec2(x + 3.0f * scale, rulerTop + 3.0f * scale), Theme::TextMuted, text);
		}
		draw->PopClipRect();

		// The playhead over everything.
		const float playheadX = TimeToX(m_Time);
		const float bottom = origin.y + rulerHeight + 4.0f * scale + static_cast<float>(tracks.size()) * rowHeight;
		if (playheadX >= m_CanvasLeft - 1.0f && playheadX <= canvasRight + 1.0f)
		{
			draw->AddLine(ImVec2(playheadX, rulerTop), ImVec2(playheadX, std::max(viewBottom, bottom)), Theme::Accent, 1.5f * scale);
			draw->AddTriangleFilled(ImVec2(playheadX - 5.0f * scale, rulerTop), ImVec2(playheadX + 5.0f * scale, rulerTop), ImVec2(playheadX, rulerTop + 7.0f * scale), Theme::Accent);
		}
		if (tracks.empty())
		{
			ImGui::SetCursorScreenPos(ImVec2(origin.x + 8.0f * scale, origin.y + rulerHeight + 10.0f * scale));
			UI::TextMutedWrapped("No tracks yet. + Track adds one: a property of this entity or one under it (its position, a light's intensity...), events for scripts, or an Animator's clips.");
		}

		// The wheel scrolls the rows; Ctrl + wheel zooms around the mouse, Shift + wheel moves through time.
		const ImVec2 mouse = ImGui::GetIO().MousePos;
		const ImGuiIO& io = ImGui::GetIO();
		if (ImGui::IsWindowHovered() && (io.MouseWheel != 0.0f || io.MouseWheelH != 0.0f))
		{
			const float wheel = io.MouseWheel != 0.0f ? io.MouseWheel : io.MouseWheelH;
			if (io.KeyCtrl && mouse.x >= m_CanvasLeft)
			{
				const float at = XToTime(mouse.x);
				m_PixelsPerSecond = std::clamp(m_PixelsPerSecond * std::pow(1.15f, wheel), 5.0f, 2000.0f);
				m_ScrollSeconds = at - (mouse.x - m_CanvasLeft) / (m_PixelsPerSecond * scale);
			}
			else if (io.KeyShift || io.MouseWheelH != 0.0f)
				m_ScrollSeconds -= wheel * 40.0f * scale / pixelsPerSecond;
			else
				ImGui::SetScrollY(ImGui::GetScrollY() - wheel * rowHeight * 2.0f);
			m_ScrollSeconds = std::clamp(m_ScrollSeconds, 0.0f, std::max(length - canvasWidth / (m_PixelsPerSecond * scale) * 0.5f, 0.0f));
		}

		// Delete removes the selected key while the panel has the keyboard.
		if (editing && m_Focused && m_SelectedTrack >= 0 && m_SelectedKey >= 0 && !ImGui::GetIO().WantTextInput && ImGui::IsKeyPressed(ImGuiKey_Delete, false))
		{
			BeforeChange(timeline);
			TimelineTrack changed = tracks[m_SelectedTrack];
			changed.Keys.erase(changed.Keys.begin() + m_SelectedKey);
			timeline.SetTrack(static_cast<size_t>(m_SelectedTrack), changed);
			m_SelectedKey = -1;
			Changed();
		}
		ImGui::SetCursorScreenPos(ImVec2(origin.x, bottom));
		ImGui::Dummy(ImVec2(1.0f, 4.0f * scale));
	}

	void TimelinePanel::DrawKeyDetails(Entity player, Timeline& timeline)
	{
		ImGui::Separator();
		const bool editing = m_Editor.GetSceneState() == SceneState::Edit;
		if (m_SelectedTrack < 0 || m_SelectedKey < 0)
		{
			UI::TextMuted("Double-click a row to key it there; drag keys to move them, right-click one for its ease. Ctrl + wheel zooms, Shift + wheel moves through time.");
			return;
		}
		TimelineTrack track = timeline.GetTracks()[m_SelectedTrack];
		TimelineKey& key = track.Keys[m_SelectedKey];
		bool changed = false;
		bool activated = false;
		ImGui::BeginDisabled(!editing);
		ImGui::PushItemWidth(90.0f * Theme::GetScale());
		ImGui::AlignTextToFramePadding();
		UI::TextMuted("Time");
		ImGui::SameLine();
		changed |= ImGui::DragFloat("##Time", &key.Time, 1.0f / c_FrameRate, 0.0f, timeline.GetLength(), "%.3f s");
		activated |= ImGui::IsItemActivated();
		ImGui::SameLine(0.0f, 18.0f * Theme::GetScale());
		switch (track.Type)
		{
			case TimelineTrackType::Property:
			{
				const TweenProperty* property = FindProperty(track.Property);
				const int count = property ? static_cast<int>(property->Type) : 4;
				ImGui::AlignTextToFramePadding();
				UI::TextMuted("Value");
				ImGui::SameLine();
				ImGui::PushItemWidth(std::max(70.0f * Theme::GetScale() * static_cast<float>(count), 90.0f * Theme::GetScale()));
				changed |= ImGui::DragScalarN("##Value", ImGuiDataType_Float, &key.Value.x, count, 0.01f, nullptr, nullptr, "%.3f");
				activated |= ImGui::IsItemActivated();
				ImGui::PopItemWidth();
				ImGui::SameLine(0.0f, 18.0f * Theme::GetScale());
				ImGui::AlignTextToFramePadding();
				UI::TextMuted("To the next key");
				ImGui::SameLine();
				ImGui::SetNextItemWidth(120.0f * Theme::GetScale());
				if (ImGui::BeginCombo("##Ease", EaseLabel(key.Ease).c_str()))
				{
					for (const std::string& ease : EaseChoices())
					{
						if (ImGui::Selectable(EaseLabel(ease).c_str(), ease == key.Ease))
						{
							activated = true;
							changed = true;
							key.Ease = ease;
						}
					}
					ImGui::EndCombo();
				}
				break;
			}
			case TimelineTrackType::Event:
				ImGui::AlignTextToFramePadding();
				UI::TextMuted("Event");
				ImGui::SameLine();
				ImGui::SetNextItemWidth(200.0f * Theme::GetScale());
				changed |= ImGui::InputText("##Event", &key.Text);
				activated |= ImGui::IsItemActivated();
				if (Scripting::IsEngineEventName(key.Text))
				{
					ImGui::SameLine();
					ImGui::PushStyleColor(ImGuiCol_Text, Theme::ToVec4(Theme::Error));
					ImGui::TextUnformatted("The engine's own event: pick another name");
					ImGui::PopStyleColor();
				}
				break;
			case TimelineTrackType::Clip:
			{
				ImGui::AlignTextToFramePadding();
				UI::TextMuted("Clip");
				ImGui::SameLine();
				const std::vector<std::string> names = PlayableNames(TimelineSystem::FindTarget(player, track.Target));
				ImGui::SetNextItemWidth(180.0f * Theme::GetScale());
				if (ImGui::BeginCombo("##Clip", key.Text.empty() ? "(none)" : key.Text.c_str()))
				{
					for (const std::string& name : names)
					{
						if (ImGui::Selectable(name.c_str(), name == key.Text))
						{
							activated = true;
							changed = true;
							key.Text = name;
						}
					}
					ImGui::EndCombo();
				}
				ImGui::SameLine(0.0f, 18.0f * Theme::GetScale());
				ImGui::AlignTextToFramePadding();
				UI::TextMuted("Fade");
				ImGui::SameLine();
				changed |= ImGui::DragFloat("##Fade", &key.Fade, 0.01f, 0.0f, 10.0f, "%.2f s");
				activated |= ImGui::IsItemActivated();
				break;
			}
		}
		ImGui::PopItemWidth();
		ImGui::EndDisabled();
		if (activated)
			BeforeChange(timeline);
		if (changed)
		{
			const float time = key.Time;
			timeline.SetTrack(static_cast<size_t>(m_SelectedTrack), track);
			// The key may have moved past another: find it again.
			const std::vector<TimelineKey>& keys = timeline.GetTracks()[m_SelectedTrack].Keys;
			for (size_t i = 0; i < keys.size(); i++)
			{
				if (keys[i].Time == std::clamp(time, 0.0f, timeline.GetLength()) && (i == static_cast<size_t>(m_SelectedKey) || keys[i] == key))
					m_SelectedKey = static_cast<int>(i);
			}
			Changed();
		}
	}

}
