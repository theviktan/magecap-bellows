#pragma once

#include "Bellows/Animation/AnimationClip.h"
#include "Bellows/Animation/BlendSpace.h"
#include "Bellows/Animation/Skeleton.h"
#include "Bellows/Core/Base.h"

#include <glm/glm.hpp>

#include <string>
#include <vector>

namespace Bellows {

	// What an AnimationPlayer plays: a clip, or a blend space of clips (one of them, or neither for nothing).
	struct AnimationMotion
	{
		Ref<AnimationClip> Clip;
		Ref<const BlendSpaceMotion> Space;

		explicit operator bool() const { return Clip || Space; }
		bool operator==(const AnimationMotion& other) const { return Clip == other.Clip && Space == other.Space; }
		const std::string& GetName() const;
	};

	// How far a clip moved its root bone in one Update: the movement root motion takes out of the pose
	// and gives the entity.
	struct RootMotionDelta
	{
		glm::vec3 Translation { 0.0f };		// In the model's space, turned to the root's facing where the step began
		float Yaw = 0.0f;					// Radians about the model's up (+Y), counterclockwise seen from above
	};

	// The turn of a rotation about 'axis' (a unit vector; its twist), in radians: -pi to pi.
	float TwistAngle(const glm::quat& rotation, const glm::vec3& axis);

	// Which joint root motion follows, and how its space sits in the model's.
	struct RootMotionJoint
	{
		int32_t Joint = -1;					// -1: no root motion
		JointPose Rest;						// Its pose where clips don't animate it
		glm::vec3 Up { 0.0f, 1.0f, 0.0f };	// The model's up (+Y), in the joint's parent space (a unit vector)
		glm::mat3 ToModel { 1.0f };			// The joint's parent space to the model's
	};

	// Plays a skeleton's clips, or blend spaces of them, one at a time, crossfading from the pose on
	// screen to the next. Speed and looping are passed to Update each frame, so they can change while it
	// plays; a blend space's input (its parameters' values) is set before each Update.
	class AnimationPlayer
	{
	public:
		static constexpr float MaxSpeed = 10.0f;		// Either way; negative plays backward
		static constexpr float MaxFadeSeconds = 10.0f;

		// Starts 'clip' from its start (or its end, when 'speed' is negative), blending from the current
		// pose over 'fade' seconds (0 cuts). Asking for the clip that is already playing changes nothing.
		void Play(const Ref<AnimationClip>& clip, float fade = 0.0f, float speed = 1.0f);
		// The same for a blend space: its clips play together, in step, by how much each shows.
		void Play(const Ref<const BlendSpaceMotion>& space, float fade = 0.0f, float speed = 1.0f);
		void Play(const AnimationMotion& motion, float fade = 0.0f, float speed = 1.0f);
		// Holds the current pose; Play starts again.
		void Stop();
		void Pause() { m_Paused = true; }
		void Resume() { m_Paused = false; }
		// Back to the rest pose, with nothing playing.
		void Reset();

		// The joint whose movement Update measures for root motion (Joint -1: none).
		void SetRootMotionJoint(const RootMotionJoint& root) { m_Root = root; }
		// The root bone's movement in the last Update (nothing without a root motion joint).
		const RootMotionDelta& GetRootMotion() const { return m_RootMotion; }

		// Where a blend space is: its parameters' values (y unused by a 1D space).
		void SetBlendInput(glm::vec2 input) { m_Input = input; }
		glm::vec2 GetBlendInput() const { return m_Input; }

		// Moves the clip on by 'seconds' times 'speed'. A looping clip wraps around; one that doesn't stops
		// at its end (its start, played backward) and gives back true that once. The clip's events it
		// plays past are added to 'outEvents', in the order met (each at most once a call); a blend space
		// sends the events of the clip that shows most.
		bool Update(float seconds, float speed, bool loop, std::vector<const AnimationEvent*>* outEvents = nullptr);

		// The pose as skin matrices for the shader; false (and nothing written) with nothing playing, when
		// the mesh is drawn in its rest pose.
		bool ComputeSkinMatrices(const Skeleton& skeleton, std::vector<glm::mat4>& outSkin);
		// Each joint's transform in the model's space for the pose shown (the rest pose with nothing playing).
		void ComputeModelMatrices(const Skeleton& skeleton, std::vector<glm::mat4>& outModel);
		// The pose shown, joint by joint (the rest pose with nothing playing), as GetPose then gives it.
		void ComputePose(const Skeleton& skeleton);
		const std::vector<JointPose>& GetPose() const { return m_Pose; }

		// The clip playing (null for a blend space or nothing), the blend space playing, and either one's name.
		const Ref<AnimationClip>& GetClip() const { return m_Motion.Clip; }
		const Ref<const BlendSpaceMotion>& GetBlendSpace() const { return m_Motion.Space; }
		bool HasMotion() const { return static_cast<bool>(m_Motion); }
		AnimationMotion GetMotion() const { return { m_Motion.Clip, m_Motion.Space }; }
		const std::string& GetMotionName() const;
		// The clip whose events the last Update collected (a blend space's clip that showed most).
		const Ref<AnimationClip>& GetEventClip() const { return m_EventClip; }
		// How much each of a blend space's clips shows at its input, as the last Update or pose found.
		const std::vector<float>& GetBlendWeights() const { return m_Weights; }

		// How much of the clip has played since it started: 1 once through, 2.5 halfway through its third
		// time round (a blend space: its rounds). For transitions' exit times.
		float GetProgress() const { return m_Progress; }
		// Seconds into the clip (a blend space: into its round at the current input), and its length.
		float GetTime() const;
		float GetDuration() const;
		// Seconds into the clip, held to its length.
		void SetTime(float time);
		// Playing: started, not stopped, not paused and not at the end of a clip that doesn't loop.
		bool IsPlaying() const { return m_Motion && m_Playing && !m_Paused; }
		bool IsPaused() const { return m_Paused; }
		bool IsFading() const { return m_FadeSeconds > 0.0f && m_FadeElapsed < m_FadeSeconds; }
	private:
		// What plays: a clip (Time in seconds), or a blend space (Time is the round's share done, 0 to 1).
		struct Motion
		{
			Ref<AnimationClip> Clip;
			Ref<const BlendSpaceMotion> Space;
			float Time = 0.0f;

			explicit operator bool() const { return Clip || Space; }
			bool IsSame(const Motion& other) const { return Clip == other.Clip && Space == other.Space; }
		};

		void Start(Motion motion, float fade, float speed);
		// The length of one round: the clip's, or the space's at the input.
		float Length(const Motion& motion, std::vector<float>& weights) const;
		void Sample(const Motion& motion, std::vector<float>& weights, std::vector<JointPose>& pose);
		// Adds one clip's root movement from 'from' to 'to' seconds, round its end 'wraps' times, times 'weight'.
		void AddRootMotion(const AnimationClip& clip, float from, float to, float wraps, float weight);
		static float Advance(float time, float delta, float length, bool loop);
	private:
		Motion m_Motion;
		bool m_Playing = false;
		bool m_Paused = false;
		bool m_AtStart = false;		// Just started (or put at a time): an event right there is still to come
		float m_Progress = 0.0f;
		glm::vec2 m_Input { 0.0f };

		// The motion being faded from (none: the rest pose).
		Motion m_From;
		float m_FadeSeconds = 0.0f;
		float m_FadeElapsed = 0.0f;

		RootMotionJoint m_Root;
		RootMotionDelta m_RootMotion;

		Ref<AnimationClip> m_EventClip;
		std::vector<float> m_Weights;
		std::vector<float> m_FromWeights;
		std::vector<JointPose> m_Pose;
		std::vector<JointPose> m_FromPose;
		std::vector<JointPose> m_Sample;
		std::vector<glm::mat4> m_Model;
	};

}
