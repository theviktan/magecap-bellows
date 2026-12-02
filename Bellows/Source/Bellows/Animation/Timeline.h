#pragma once

#include "Bellows/Core/Base.h"
#include "Bellows/Serialization/JsonUtils.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Bellows {

	// What a track of a timeline does over time.
	enum class TimelineTrackType : uint8_t
	{
		Property,	// Moves a number or vector property of an entity between its keys ("position", "PointLight.intensity")
		Event,		// Sends each key's event to scripts as the timeline passes it
		Clip,		// Plays each key's clip on the target's Animator as the timeline passes it
	};

	const char* TimelineTrackTypeToString(TimelineTrackType type);
	std::optional<TimelineTrackType> TimelineTrackTypeFromString(std::string_view text);

	// One key of a track. A property key holds Value and how it moves on to the next key (Ease); an event
	// key names its event (Text); a clip key names its clip (Text) and how long it fades in.
	struct TimelineKey
	{
		static constexpr size_t MaxTextLength = 128;

		float Time = 0.0f;			// Seconds from the timeline's start
		glm::vec4 Value { 0.0f };	// Property: as many numbers as the property holds; the rest are 0
		std::string Ease;			// Property: "" (straight), "hold" (keeps this value until the next key), or a
									// ForgeScript ease style ("in out", "back out"...)
		std::string Text;			// Event: the event's name. Clip: the clip's name
		float Fade = 0.2f;			// Clip: seconds it fades in, 0 to 10

		bool operator==(const TimelineKey&) const = default;
	};

	// The keys of one property of one entity, or a row of events or clips. The entity is found by Target,
	// a path of child names from the entity that plays the timeline ("" is that entity; "Door/Panel" is
	// its child Door's child Panel), so the same timeline plays on any copy of the scene it was made for.
	struct TimelineTrack
	{
		static constexpr size_t MaxKeys = 10000;
		static constexpr size_t MaxPathLength = 512;

		TimelineTrackType Type = TimelineTrackType::Property;
		std::string Target;
		std::string Property;		// Property tracks: as tweens and scripts name it
		bool Muted = false;			// Off for now: it does nothing as the timeline plays
		std::vector<TimelineKey> Keys;	// In time order

		bool operator==(const TimelineTrack&) const = default;
	};

	// Keyframed animation of a scene (.btimeline): a cutscene, a door's opening, a camera move, the
	// lights of a show. A Timeline component plays it on its entity.
	class Timeline
	{
	public:
		static constexpr size_t MaxTracks = 1024;
		static constexpr float MinLength = 0.01f, MaxLength = 3600.0f;

		Timeline();

		float GetLength() const { return m_Length; }
		bool IsLooping() const { return m_Loop; }
		const std::vector<TimelineTrack>& GetTracks() const { return m_Tracks; }

		// Held to MinLength to MaxLength.
		void SetLength(float seconds);
		void SetLooping(bool loop);
		// False, changing nothing, when there are MaxTracks. Tracks are added (and set) sanitized.
		bool AddTrack(TimelineTrack track);
		bool SetTrack(size_t index, TimelineTrack track);
		void RemoveTrack(size_t index);
		void MoveTrack(size_t from, size_t to);

		// Takes another timeline's length, looping and tracks (undo puts an earlier copy back this way, so
		// every player of this one sees it).
		void Assign(const Timeline& other);

		// The track with every value held to its range, its text trimmed and its keys in time order (and at
		// most MaxKeys of them).
		static TimelineTrack Sanitized(TimelineTrack track, float length);

		// A property track's value at 'seconds' (before its first key, the first key's; after its last, the
		// last's). Angles move as numbers, so a key at 0 and one at 720 degrees turns twice around.
		static glm::vec4 Sample(const TimelineTrack& track, float seconds);
		// The keys of a track whose time is in the span: after 'from' and up to 'to', or from 'from' itself
		// when 'fromIncluded'. Indices into track.Keys, in time order.
		static void KeysPassed(const TimelineTrack& track, float from, float to, bool fromIncluded, std::vector<size_t>& outKeys);

		// Different after every change (and for every timeline ever made), so a player finds its tracks'
		// entities again when the timeline is edited.
		uint64_t GetVersion() const { return m_Version; }

		Json ToJson() const;
		// Values that are missing or unusable keep their defaults; unusable ones are reported to the active
		// JsonReadIssues. Tracks of an unknown type are dropped (and reported).
		static Ref<Timeline> FromJson(const Json& json);
	private:
		void Changed();
	private:
		float m_Length = 5.0f;
		bool m_Loop = false;
		std::vector<TimelineTrack> m_Tracks;
		uint64_t m_Version = 0;
	};

}
