#pragma once

#include "Bellows/Core/Base.h"
#include "Bellows/Scene/SheetGrid.h"
#include "Bellows/Serialization/JsonUtils.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Bellows {

	// One picture of a clip: a cell of the clip's sheet, or a whole image of its own.
	struct SpriteFrame
	{
		static constexpr float MinDuration = 0.01f, MaxDuration = 100.0f;

		std::string Texture;		// An image of its own, shown whole; empty = 'Cell' of the clip's sheet
		int Cell = 0;				// The sheet's cell, numbered like a tileset's tiles
		float Duration = 1.0f;		// How long it shows, in frames of the clip's rate (2 holds it twice as long)
		std::string Event;			// Sent to scripts when the frame starts to show ("footstep"); empty for none

		static constexpr size_t MaxEventLength = 64;

		bool operator==(const SpriteFrame&) const = default;
	};

	// A named run of frames (Idle, Run, Jump) played at a steady rate.
	struct SpriteClip
	{
		static constexpr float MinFps = 0.1f, MaxFps = 1000.0f;
		static constexpr size_t MaxFrames = 4096;
		static constexpr size_t MaxNameLength = 256;

		std::string Name;
		std::string Texture;		// The sheet its cells come from (empty when every frame has its own image)
		SheetGrid Grid;				// How the sheet is cut into cells
		float Fps = 10.0f;			// Frames a second at Duration 1
		bool Loop = true;			// Off: it stops on its last frame and sends 'animation finished'
		std::vector<SpriteFrame> Frames;

		// Seconds a frame shows (0 for one it doesn't have), and the whole clip.
		float GetFrameSeconds(int frame) const;
		float GetSeconds() const;

		bool operator==(const SpriteClip&) const = default;
	};

	// A set of sprite animation clips (.bspriteframes), one character's or object's: what a
	// SpriteAnimator plays on its entity's SpriteRenderer.
	class SpriteFrames
	{
	public:
		static constexpr size_t MaxClips = 1024;

		SpriteFrames();

		const std::vector<SpriteClip>& GetClips() const { return m_Clips; }
		// The clip's place in GetClips, or -1.
		int FindClip(std::string_view name) const;

		// The clip with every value held to its range (and at most MaxFrames frames).
		static SpriteClip Sanitized(SpriteClip clip);
		// False, changing nothing, for a name that's empty, too long, or another clip's, or when there are
		// MaxClips. A clip is added (or replaced) sanitized.
		bool AddClip(SpriteClip clip);
		bool SetClip(size_t index, SpriteClip clip);
		void RemoveClip(size_t index);
		// Moves a clip to 'to' (both held inside the list).
		void MoveClip(size_t from, size_t to);
		// A name no clip has, from 'base' ("Run", "Run 2", "Run 3"...).
		std::string MakeUniqueName(std::string_view base) const;

		// Different after every change (and for every set ever made), so a SpriteAnimator playing one
		// finds its clip again when the set is edited.
		uint64_t GetVersion() const { return m_Version; }

		Json ToJson() const;
		// Values that are missing or unusable keep their defaults; unusable ones are reported to the
		// active JsonReadIssues. Clips with no name or another clip's name are dropped (and reported).
		static Ref<SpriteFrames> FromJson(const Json& json);
	private:
		bool IsUsableName(std::string_view name, size_t except) const;
		void Changed();
	private:
		std::vector<SpriteClip> m_Clips;
		uint64_t m_Version = 0;
	};

	// Where a clip is while it plays; the timing of SpriteAnimators, apart from any scene.
	namespace SpriteAnimation {

		struct PlayState
		{
			int Frame = 0;				// The frame shown
			float FrameTime = 0.0f;		// Seconds it has shown
			bool Playing = false;		// Moving (not stopped, paused or at the end of a clip that doesn't loop)
			bool Ended = false;			// It reached the end of a clip that doesn't loop (backward: its start), or was
										// stopped: playing the clip again starts it over
			bool Shown = false;			// The frame's event was sent (Start leaves it for the first Advance)
		};

		// Starts a clip at 'frame' (held inside it). Playing backward ('speed' below 0) starts at the
		// end of that frame instead, so the whole frame shows; with frame -1 it starts on the last.
		void Start(const SpriteClip& clip, PlayState& state, int frame, float speed);
		// Moves a playing clip on by 'seconds' times 'speed' (backward when negative). True when a clip
		// that doesn't loop reached its end in this step: it then holds its last frame (backward: its
		// first) and stops. The frames that started to show (the first one, the first time after Start)
		// are added to 'outShown' in order.
		bool Advance(const SpriteClip& clip, PlayState& state, float seconds, float speed, std::vector<int>* outShown = nullptr);

	}

}
