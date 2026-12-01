#pragma once

#include "Bellows/Core/Base.h"
#include "Bellows/Renderer/Texture.h"
#include "Bellows/Scene/SpriteFrames.h"

#include <glm/glm.hpp>
#include <imgui.h>

#include <optional>
#include <string>

namespace Bellows {

	namespace UI {

		// A sprite frame's image and the part of it the frame is (as texture coordinates).
		struct SpriteFrameImage
		{
			Ref<Texture2D> Texture;
			ImVec2 Uv0 { 0.0f, 0.0f }, Uv1 { 1.0f, 1.0f };
			glm::vec2 Pixels { 0.0f };		// The part's size in pixels
		};
		// Nothing when the frame's image can't be loaded or its sheet has no such cell.
		std::optional<SpriteFrameImage> GetSpriteFrameImage(const SpriteClip& clip, const SpriteFrame& frame);
		// The image drawn sharp, as large as fits in the box (whole pixels when it's enlarged) and centered.
		void DrawSpriteFrameFitted(ImDrawList* drawList, const SpriteFrameImage& image, ImVec2 min, ImVec2 max);

	}

	// The Inspector's editor for a sprite frames set (.bspriteframes): its clips, each clip's sheet and
	// frames, and a preview that plays the clip. Changes go into the set at once (so animators in the
	// scene show them) and are saved to its file when the mouse lets go.
	class SpriteFramesEditor
	{
	public:
		// 'focusClip' selects that clip when another set (or none) was shown before.
		void Draw(const Ref<SpriteFrames>& frames, const std::string& assetPath, const std::string& focusClip = {});
		// Saves a pending change once no widget is held; call every frame.
		void SaveWhenIdle();
		void Save();
	private:
		void SelectClip(int clip);
		void DrawClipList(SpriteFrames& frames);
		bool DrawClipSettings(SpriteFrames& frames, SpriteClip& clip);
		void DrawPreview(const SpriteClip& clip);
		bool DrawFrameStrip(SpriteClip& clip);
		bool DrawSheet(SpriteClip& clip);
		void Changed(const Ref<SpriteFrames>& frames, const std::string& assetPath);
	private:
		const SpriteFrames* m_Shown = nullptr;		// The set the selection below belongs to
		int m_Clip = 0;
		int m_Frame = -1;							// The frame selected in the strip, or -1
		std::string m_EventProblem;				// Why the last event name typed wasn't kept
		int m_LastAddedCell = -1;					// For Shift+click on the sheet
		std::string m_NameEdit;
		int m_NameEditClip = -1;
		bool m_NameTaken = false;					// The last name typed was refused
		std::string m_RefusedName;
		SpriteAnimation::PlayState m_Preview;
		int m_PreviewClip = -1;
		bool m_PreviewPaused = false;

		Ref<SpriteFrames> m_PendingSave;
		std::string m_PendingPath;
	};

}
