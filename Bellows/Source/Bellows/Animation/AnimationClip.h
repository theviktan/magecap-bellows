#pragma once

#include "Bellows/Animation/Skeleton.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace Bellows {

	enum class AnimationPath : uint8_t
	{
		Translation = 0,
		Rotation,
		Scale,
	};

	enum class AnimationInterpolation : uint8_t
	{
		Linear = 0,
		Step,			// Holds each key until the next
		CubicSpline,	// Hermite curves; each key stores an in-tangent, the value and an out-tangent
	};

	// One joint's translation, rotation or scale over time. Rotations are quaternions stored x, y, z, w.
	struct AnimationTrack
	{
		uint32_t Joint = 0;
		AnimationPath Path = AnimationPath::Translation;
		AnimationInterpolation Interpolation = AnimationInterpolation::Linear;
		std::vector<float> Times;			// Seconds, increasing
		std::vector<glm::vec4> Values;		// One per time (three for CubicSpline)
	};

	// A moment of a clip that scripts hear about as it plays past: "footstep" at 0.25 seconds, or the
	// frame a hit lands. Kept in the model's import settings, so it belongs to the clip wherever it plays.
	struct AnimationEvent
	{
		float Time = 0.0f;		// Seconds into the clip
		std::string Name;		// The script event sent; 1 to 64 characters

		static constexpr size_t MaxNameLength = 64;
		static constexpr size_t MaxEvents = 256;	// A clip's

		bool operator==(const AnimationEvent&) const = default;
	};

	// A named animation of a skeleton ("Walk"), as imported from a model.
	class AnimationClip
	{
	public:
		static constexpr size_t MaxClips = 256;

		AnimationClip(std::string name, std::vector<AnimationTrack> tracks);

		const std::string& GetName() const { return m_Name; }
		// Seconds: the last key of any track.
		float GetDuration() const { return m_Duration; }
		const std::vector<AnimationTrack>& GetTracks() const { return m_Tracks; }

		// Sets the animated parts of 'pose' to the clip at 'time' (held to 0 to the duration). Joints and
		// parts the clip doesn't animate keep the values they had.
		void Sample(float time, std::vector<JointPose>& pose) const;
		// The same for one joint: its tracks set the parts of 'pose' they animate.
		void SampleJoint(float time, uint32_t joint, JointPose& pose) const;

		// The clip's events in time order. SetEvents keeps the usable ones: each name trimmed and cut to
		// MaxNameLength, empty names dropped, times held to the clip, at most MaxEvents.
		const std::vector<AnimationEvent>& GetEvents() const { return m_Events; }
		void SetEvents(std::vector<AnimationEvent> events);
		// The events played past going from 'from' to 'to' seconds, in the order met: forward when 'to'
		// is later, backward when it's earlier. 'wrapped' means a looping clip went round its end once
		// (from 'from' to the end, then from the start to 'to'; backward, the other way). An event exactly
		// at 'from' was already met, unless 'includeFrom' (the clip has just started there).
		void CollectEvents(float from, float to, bool forward, bool wrapped, bool includeFrom, std::vector<const AnimationEvent*>& out) const;

		// Whether the file that holds it says it loops (a glTF animation's extras, or a name ending in
		// "-loop"); none when it doesn't say, and the Animator's own Loop decides. A mark overrides the
		// Animator's, its layers' and its states' Loop for this clip (Ron, December 9, 2026).
		const std::optional<bool>& GetLoop() const { return m_Loop; }
		void SetLoop(std::optional<bool> loop) { m_Loop = loop; }
		// Whether it loops when played by something whose own setting is 'loop'.
		bool Loops(bool loop) const { return m_Loop.value_or(loop); }
	private:
		std::string m_Name;
		std::vector<AnimationTrack> m_Tracks;
		std::vector<AnimationEvent> m_Events;
		float m_Duration = 0.0f;
		std::optional<bool> m_Loop;
	};

	// Where a looping clip's last moment doesn't meet its first: the bone that differs most, and by how
	// much. A clip that loops seamlessly ends on the pose it starts with; one that doesn't pops once per
	// loop.
	struct LoopSeam
	{
		std::string Bone;
		float Degrees = 0.0f;	// How far it turns between the two
		float Meters = 0.0f;	// How far it moves, in its parent's space
	};

	// The clip's loop seam on this skeleton, or none when every bone meets within the tolerances.
	std::optional<LoopSeam> FindLoopSeam(const AnimationClip& clip, const Skeleton& skeleton, float degrees = 0.5f, float meters = 0.005f);
	// The same for a clip's first and last poses, already sampled (and adjusted, as root motion does).
	std::optional<LoopSeam> FindLoopSeam(const std::vector<JointPose>& first, const std::vector<JointPose>& last, const Skeleton& skeleton,
		float degrees = 0.5f, float meters = 0.005f);

}
