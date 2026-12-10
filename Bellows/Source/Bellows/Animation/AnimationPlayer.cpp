#include "bwpch.h"
#include "Bellows/Animation/AnimationPlayer.h"

namespace Bellows {

	namespace {

		float Finite(float value, float fallback) { return std::isfinite(value) ? value : fallback; }

		// An angle's difference the short way round: -pi to pi.
		float ShortAngle(float radians)
		{
			constexpr float pi = 3.14159265358979f;
			radians = std::fmod(radians + pi, 2.0f * pi);
			return (radians < 0.0f ? radians + 2.0f * pi : radians) - pi;
		}

		const std::string c_NoName;

		// The clip that shows most in a blend space, whose events are sent.
		size_t Dominant(const std::vector<float>& weights)
		{
			return weights.empty() ? 0 : static_cast<size_t>(std::max_element(weights.begin(), weights.end()) - weights.begin());
		}

	}

	float TwistAngle(const glm::quat& rotation, const glm::vec3& axis)
	{
		// The rotation's part along the axis, with its w, is a turn about the axis of its own (q and -q
		// are the same turn, so w is taken as positive).
		const float sign = rotation.w < 0.0f ? -1.0f : 1.0f;
		const float along = glm::dot(glm::vec3(rotation.x, rotation.y, rotation.z), axis) * sign;
		const float w = rotation.w * sign;
		return std::abs(along) + w > 1e-6f ? 2.0f * std::atan2(along, w) : 0.0f;
	}

	void AnimationPlayer::Play(const Ref<AnimationClip>& clip, float fade, float speed)
	{
		Motion motion;
		motion.Clip = clip;
		Start(std::move(motion), fade, speed);
	}

	void AnimationPlayer::Play(const Ref<const BlendSpaceMotion>& space, float fade, float speed)
	{
		Motion motion;
		motion.Space = space;
		Start(std::move(motion), fade, speed);
	}

	void AnimationPlayer::Play(const AnimationMotion& source, float fade, float speed)
	{
		Motion motion;
		motion.Clip = source.Clip;
		motion.Space = source.Clip ? nullptr : source.Space;
		Start(std::move(motion), fade, speed);
	}

	const std::string& AnimationMotion::GetName() const
	{
		if (Clip)
			return Clip->GetName();
		if (Space)
			return Space->GetName();
		return c_NoName;
	}

	void AnimationPlayer::Start(Motion motion, float fade, float speed)
	{
		if (!motion)
		{
			Reset();
			return;
		}
		if (motion.IsSame(m_Motion) && m_Playing)
		{
			m_Paused = false;
			return;
		}

		// Fade from what is on screen now: the current motion where it is, or the rest pose.
		fade = std::clamp(Finite(fade, 0.0f), 0.0f, MaxFadeSeconds);
		m_From = fade > 0.0f ? m_Motion : Motion();
		m_FadeSeconds = fade;
		m_FadeElapsed = 0.0f;

		const bool backward = Finite(speed, 1.0f) < 0.0f;
		motion.Time = backward ? (motion.Clip ? motion.Clip->GetDuration() : 1.0f) : 0.0f;
		m_Motion = std::move(motion);
		m_EventClip = m_Motion.Clip;
		m_Playing = true;
		m_Paused = false;
		m_AtStart = true;
		m_Progress = 0.0f;
	}

	void AnimationPlayer::Stop()
	{
		m_Playing = false;
		m_Paused = false;
	}

	void AnimationPlayer::Reset()
	{
		m_Motion = Motion();
		m_From = Motion();
		m_EventClip = nullptr;
		m_FadeSeconds = 0.0f;
		m_FadeElapsed = 0.0f;
		m_Playing = false;
		m_Paused = false;
		m_Progress = 0.0f;
		m_RootMotion = RootMotionDelta();
	}

	const std::string& AnimationPlayer::GetMotionName() const
	{
		return AnimationMotion { m_Motion.Clip, m_Motion.Space }.GetName();
	}

	float AnimationPlayer::Length(const Motion& motion, std::vector<float>& weights) const
	{
		if (motion.Clip)
			return motion.Clip->GetDuration();
		if (!motion.Space)
			return 0.0f;
		motion.Space->ComputeWeights(m_Input, weights);
		return motion.Space->GetDuration(weights);
	}

	float AnimationPlayer::GetTime() const
	{
		if (!m_Motion.Space)
			return m_Motion.Time;
		std::vector<float> weights;
		return m_Motion.Time * Length(m_Motion, weights);
	}

	float AnimationPlayer::GetDuration() const
	{
		std::vector<float> weights;
		return Length(m_Motion, weights);
	}

	float AnimationPlayer::Advance(float time, float delta, float length, bool loop)
	{
		if (length <= 0.0f)
			return 0.0f;
		time += delta;
		if (loop)
		{
			time = std::fmod(time, length);
			if (time < 0.0f)
				time += length;
			return time;
		}
		return std::clamp(time, 0.0f, length);
	}

	bool AnimationPlayer::Update(float seconds, float speed, bool loop, std::vector<const AnimationEvent*>* outEvents)
	{
		seconds = std::max(Finite(seconds, 0.0f), 0.0f);
		speed = std::clamp(Finite(speed, 1.0f), -MaxSpeed, MaxSpeed);
		// A frame that doesn't play moves nothing.
		m_RootMotion = RootMotionDelta();
		if (!m_Motion || m_Paused)
			return false;

		const float delta = seconds * speed;
		if (IsFading())
		{
			m_FadeElapsed = std::min(m_FadeElapsed + seconds, m_FadeSeconds);
			if (m_From)
			{
				const float fromLength = Length(m_From, m_FromWeights);
				if (m_From.Space)
					m_From.Time = fromLength > 0.0f ? Advance(m_From.Time, delta / fromLength, 1.0f, loop) : 0.0f;
				else
					m_From.Time = Advance(m_From.Time, delta, fromLength, m_From.Clip->Loops(loop));
			}
		}
		if (!m_Playing)
			return false;
		// A clip whose file says whether it loops plays as it says.
		if (m_Motion.Clip)
			loop = m_Motion.Clip->Loops(loop);

		// A blend space moves through its round (0 to 1) at the speed its clips' lengths give it now.
		const float length = Length(m_Motion, m_Weights);
		const float span = m_Motion.Space ? 1.0f : length;
		const float step = m_Motion.Space ? (length > 0.0f ? delta / length : 0.0f) : delta;
		const float before = m_Motion.Time;
		m_Motion.Time = Advance(m_Motion.Time, step, span, loop);

		// Root motion: how far the root bone went, each clip at its own times, round its end as many
		// times as the step went round.
		if (m_Root.Joint >= 0 && span > 0.0f && step != 0.0f)
		{
			const float wraps = loop ? std::floor((before + step) / span) : 0.0f;
			if (m_Motion.Clip)
				AddRootMotion(*m_Motion.Clip, before, m_Motion.Time, wraps, 1.0f);
			else
			{
				for (size_t i = 0; i < m_Motion.Space->GetCount(); i++)
				{
					if (i < m_Weights.size() && m_Weights[i] > 1e-4f)
					{
						const AnimationClip& clip = *m_Motion.Space->GetClip(i);
						AddRootMotion(clip, before * clip.GetDuration(), m_Motion.Time * clip.GetDuration(), wraps, m_Weights[i]);
					}
				}
			}
		}
		if (span > 0.0f)
			m_Progress += loop ? std::abs(step) / span : std::abs(m_Motion.Time - before) / span;

		// The clip whose events are sent, and its times for the step.
		const Ref<AnimationClip>& eventClip = m_Motion.Space ? m_Motion.Space->GetClip(Dominant(m_Weights)) : m_Motion.Clip;
		m_EventClip = eventClip;
		const float toClip = m_Motion.Space ? eventClip->GetDuration() : 1.0f;

		// A still clip (speed 0, or a step of nothing as the game starts) plays past nothing yet.
		if (delta != 0.0f)
		{
			const bool forward = delta > 0.0f;
			if (outEvents && (length <= 0.0f || toClip <= 0.0f))
				eventClip->CollectEvents(0.0f, 0.0f, forward, false, m_AtStart, *outEvents);	// One moment: heard as it starts
			else if (outEvents)
			{
				// Once round or more in one step: every event once, starting where it was.
				const bool fullCircle = loop && std::abs(step) >= span;
				const bool wrapped = loop && (fullCircle || (forward ? m_Motion.Time < before : m_Motion.Time > before));
				const float from = before * toClip;
				const float to = (fullCircle ? before : m_Motion.Time) * toClip;
				eventClip->CollectEvents(from, to, forward, wrapped, m_AtStart, *outEvents);
			}
			m_AtStart = false;
		}
		if (loop)
			return false;
		// A clip that doesn't loop finishes at the end it was heading for.
		const bool atEnd = speed > 0.0f ? m_Motion.Time >= span : speed < 0.0f && m_Motion.Time <= 0.0f;
		if (atEnd)
			m_Playing = false;
		return atEnd;
	}

	void AnimationPlayer::AddRootMotion(const AnimationClip& clip, float from, float to, float wraps, float weight)
	{
		const auto sample = [&](float time)
		{
			JointPose pose = m_Root.Rest;
			clip.SampleJoint(time, static_cast<uint32_t>(m_Root.Joint), pose);
			return pose;
		};
		const auto yaw = [&](const JointPose& pose) { return TwistAngle(pose.Rotation, m_Root.Up); };
		const JointPose start = sample(from), end = sample(to);
		glm::vec3 moved = end.Translation - start.Translation;
		float turned = ShortAngle(yaw(end) - yaw(start));
		if (wraps != 0.0f)
		{
			const JointPose first = sample(0.0f), last = sample(clip.GetDuration());
			moved += (last.Translation - first.Translation) * wraps;
			turned += ShortAngle(yaw(last) - yaw(first)) * wraps;
		}
		// Into the model's space, then as the root saw it facing where it was: the entity turns with
		// the clip, so the clip's facing comes off.
		moved = m_Root.ToModel * moved;
		const float facing = yaw(start);
		const float c = std::cos(facing), s = std::sin(facing);
		moved = glm::vec3(c * moved.x - s * moved.z, moved.y, s * moved.x + c * moved.z);
		m_RootMotion.Translation += moved * weight;
		m_RootMotion.Yaw += turned * weight;
	}

	void AnimationPlayer::Sample(const Motion& motion, std::vector<float>& weights, std::vector<JointPose>& pose)
	{
		if (motion.Clip)
		{
			motion.Clip->Sample(motion.Time, pose);
			return;
		}
		if (!motion.Space)
			return;
		// Each clip at the same share of its round, blended by how much it shows.
		motion.Space->ComputeWeights(m_Input, weights);
		const std::vector<JointPose> rest = pose;
		float shown = 0.0f;
		for (size_t i = 0; i < motion.Space->GetCount(); i++)
		{
			const float weight = weights[i];
			if (weight <= 1e-4f)
				continue;
			const Ref<AnimationClip>& clip = motion.Space->GetClip(i);
			m_Sample = rest;
			clip->Sample(motion.Time * clip->GetDuration(), m_Sample);
			if (shown <= 0.0f)
				pose = m_Sample;
			else
			{
				const float t = weight / (shown + weight);
				for (size_t joint = 0; joint < pose.size(); joint++)
					pose[joint] = JointPose::Blend(pose[joint], m_Sample[joint], t);
			}
			shown += weight;
		}
	}

	void AnimationPlayer::ComputePose(const Skeleton& skeleton)
	{
		m_Pose = skeleton.GetRestPose();
		if (!m_Motion)
			return;
		Sample(m_Motion, m_Weights, m_Pose);
		if (IsFading())
		{
			m_FromPose = skeleton.GetRestPose();
			Sample(m_From, m_FromWeights, m_FromPose);
			const float t = m_FadeElapsed / m_FadeSeconds;
			for (size_t joint = 0; joint < m_Pose.size(); joint++)
				m_Pose[joint] = JointPose::Blend(m_FromPose[joint], m_Pose[joint], t);
		}
	}

	bool AnimationPlayer::ComputeSkinMatrices(const Skeleton& skeleton, std::vector<glm::mat4>& outSkin)
	{
		if (!m_Motion)
			return false;
		ComputePose(skeleton);
		skeleton.ComputeModelMatrices(m_Pose, m_Model);
		skeleton.ComputeSkinMatrices(m_Model, outSkin);
		return true;
	}

	void AnimationPlayer::ComputeModelMatrices(const Skeleton& skeleton, std::vector<glm::mat4>& outModel)
	{
		ComputePose(skeleton);
		skeleton.ComputeModelMatrices(m_Pose, outModel);
	}

	void AnimationPlayer::SetTime(float time)
	{
		if (!m_Motion)
			return;
		std::vector<float> weights;
		const float length = Length(m_Motion, weights);
		const float seconds = std::clamp(Finite(time, 0.0f), 0.0f, std::max(length, 0.0f));
		m_Motion.Time = m_Motion.Space ? (length > 0.0f ? seconds / length : 0.0f) : seconds;
		m_AtStart = true;
	}

}
