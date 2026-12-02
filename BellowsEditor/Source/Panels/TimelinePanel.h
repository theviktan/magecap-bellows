#pragma once

#include "Bellows/Animation/Timeline.h"
#include "Bellows/Core/UUID.h"
#include "Bellows/Scene/Entity.h"
#include "Bellows/Serialization/JsonUtils.h"

#include <glm/glm.hpp>

#include <string>
#include <vector>

namespace Bellows {

	class EditorLayer;
	struct TweenProperty;

	// The Animation workspace's timeline editor: the selected entity's Timeline, its tracks as rows and
	// their keys on a time ruler. Moving the playhead (or Play) previews the timeline on the edited scene;
	// the values it changed go back as they were when the preview ends (Done, another entity, Play or
	// Save), so a previewed pose is never saved by accident. Edits save the .btimeline as they're made,
	// with their own undo (Ctrl+Z while the panel is focused).
	class TimelinePanel
	{
	public:
		static constexpr const char* WindowName = "Timeline";

		explicit TimelinePanel(EditorLayer& editor)
			: m_Editor(editor) {}

		void OnImGuiRender(bool* open);

		bool IsFocused() const { return m_Focused; }
		bool IsPreviewing() const { return m_Previewing; }
		// Puts back every value the preview changed. Called before the scene is saved or played. Without
		// 'restore' it only stops previewing: undo then loads a whole earlier scene anyway.
		void EndPreview(bool restore = true);
		bool IsVisible() const { return m_Visible; }
		// One of the panel's own widgets is held (the playhead, a key, a field): it edits the timeline
		// file, not the scene, so it isn't a scene edit.
		bool HasActiveItem() const { return m_ItemActive; }
		void Undo();
		void Redo();
	private:
		struct RestValue
		{
			UUID Entity = 0;
			const TweenProperty* Property = nullptr;
			glm::vec4 Value { 0.0f };
		};

		void DrawToolbar(Entity player, Timeline& timeline);
		void DrawTracks(Entity player, Timeline& timeline);
		void DrawKeyDetails(Entity player, Timeline& timeline);
		void DrawAddTrackMenu(Entity player, Timeline& timeline);

		// Records the timeline as it is now for Undo, then marks it to be saved.
		void BeforeChange(const Timeline& timeline);
		void Changed();
		void SaveWhenIdle();

		void StartPreview(Entity player, const Timeline& timeline);
		void ApplyPreview(Entity player, const Timeline& timeline);
		void RememberRestValue(Entity target, const TweenProperty* property);
		void AddKeyAtPlayhead(Entity player, Timeline& timeline, size_t track);

		float TimeToX(float seconds) const;
		float XToTime(float x) const;
		// Holds a time to the timeline and, unless snapping is off, to a frame at 60 a second.
		float Snapped(float seconds, float length) const;
	private:
		EditorLayer& m_Editor;
		UUID m_Player = 0;					// The entity whose Timeline is shown
		std::string m_Path;					// Its timeline's asset path
		Ref<Timeline> m_Timeline;
		bool m_Focused = false;
		bool m_Visible = false;
		bool m_ItemActive = false;

		float m_Time = 0.0f;				// The playhead, in seconds
		bool m_Previewing = false;
		bool m_PreviewPlaying = false;
		bool m_PreviewDirty = false;		// The preview's values go out this frame
		std::vector<RestValue> m_RestValues;

		float m_PixelsPerSecond = 120.0f;
		float m_ScrollSeconds = 0.0f;		// The time at the ruler's left edge
		float m_CanvasLeft = 0.0f;			// The ruler's left edge on screen, this frame

		int m_SelectedTrack = -1;
		int m_SelectedKey = -1;
		int m_DragTrack = -1;				// Moving a key: its track and key, and where it was grabbed
		int m_DragKey = -1;
		float m_DragOffset = 0.0f;
		bool m_DraggingPlayhead = false;

		std::vector<Json> m_UndoStack;
		std::vector<Json> m_RedoStack;
		bool m_PendingSave = false;

		static constexpr size_t MaxUndo = 200;
	};

}
