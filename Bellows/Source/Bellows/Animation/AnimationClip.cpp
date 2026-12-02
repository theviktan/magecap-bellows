#include "bwpch.h"
#include "Bellows/Animation/AnimationClip.h"

namespace Bellows {

	namespace {

		glm::vec4 Hermite(const glm::vec4& value0, const glm::vec4& out0, const glm::vec4& value1, const glm::vec4& in1, float t, float span)
		{
			const float t2 = t * t;
			const float t3 = t2 * t;
			return (2.0f * t3 - 3.0f * t2 + 1.0f) * value0 + (t3 - 2.0f * t2 + t) * span * out0
				+ (-2.0f * t3 + 3.0f * t2) * value1 + (t3 - t2) * span * in1;
		}

		glm::vec4 SampleTrack(const AnimationTrack& track, float time)
		{
			const std::vector<float>& times = track.Times;
			const bool cubic = track.Interpolation == AnimationInterpolation::CubicSpline;
			const auto value = [&](size_t key) { return track.Values[cubic ? key * 3 + 1 : key]; };
			if (time <= times.front())
				return value(0);
			if (time >= times.back())
				return value(times.size() - 1);

			// The key at or before 'time', and the one after it.
			const size_t next = static_cast<size_t>(std::upper_bound(times.begin(), times.end(), time) - times.begin());
			const size_t key = next - 1;
			const float span = times[next] - times[key];
			const float t = span > 0.0f ? (time - times[key]) / span : 0.0f;
			switch (track.Interpolation)
			{
				case AnimationInterpolation::Step:
					return value(key);
				case AnimationInterpolation::CubicSpline:
					return Hermite(value(key), track.Values[key * 3 + 2], value(next), track.Values[next * 3], t, span);
				case AnimationInterpolation::Linear:
					break;
			}
			if (track.Path != AnimationPath::Rotation)
				return glm::mix(value(key), value(next), t);
			const glm::vec4 a = value(key);
			const glm::vec4 b = value(next);
			const JointPose from { glm::vec3(0.0f), glm::quat(a.w, a.x, a.y, a.z), glm::vec3(1.0f) };
			const JointPose to { glm::vec3(0.0f), glm::quat(b.w, b.x, b.y, b.z), glm::vec3(1.0f) };
			const glm::quat q = JointPose::Blend(from, to, t).Rotation;
			return glm::vec4(q.x, q.y, q.z, q.w);
		}

	}

	AnimationClip::AnimationClip(std::string name, std::vector<AnimationTrack> tracks)
		: m_Name(std::move(name)), m_Tracks(std::move(tracks))
	{
		for (const AnimationTrack& track : m_Tracks)
		{
			const size_t valuesPerKey = track.Interpolation == AnimationInterpolation::CubicSpline ? 3 : 1;
			BW_CORE_ASSERT(!track.Times.empty() && track.Values.size() == track.Times.size() * valuesPerKey, "A track needs its values");
			m_Duration = std::max(m_Duration, track.Times.back());
		}
	}

	namespace {

		void Apply(const AnimationTrack& track, const glm::vec4& value, JointPose& joint)
		{
			switch (track.Path)
			{
				case AnimationPath::Translation:	joint.Translation = glm::vec3(value); break;
				case AnimationPath::Scale:			joint.Scale = glm::vec3(value); break;
				case AnimationPath::Rotation:
				{
					const glm::quat q(value.w, value.x, value.y, value.z);
					const float length = glm::length(q);
					joint.Rotation = length > 1e-6f ? q / length : glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
					break;
				}
			}
		}

	}

	void AnimationClip::Sample(float time, std::vector<JointPose>& pose) const
	{
		time = std::clamp(std::isfinite(time) ? time : 0.0f, 0.0f, m_Duration);
		for (const AnimationTrack& track : m_Tracks)
		{
			if (track.Joint < pose.size())
				Apply(track, SampleTrack(track, time), pose[track.Joint]);
		}
	}

	void AnimationClip::SampleJoint(float time, uint32_t joint, JointPose& pose) const
	{
		time = std::clamp(std::isfinite(time) ? time : 0.0f, 0.0f, m_Duration);
		for (const AnimationTrack& track : m_Tracks)
		{
			if (track.Joint == joint)
				Apply(track, SampleTrack(track, time), pose);
		}
	}

	void AnimationClip::SetEvents(std::vector<AnimationEvent> events)
	{
		m_Events.clear();
		for (AnimationEvent& event : events)
		{
			if (m_Events.size() >= AnimationEvent::MaxEvents)
				break;
			const size_t first = event.Name.find_first_not_of(" \t\r\n");
			if (first == std::string::npos)
				continue;
			event.Name = event.Name.substr(first, event.Name.find_last_not_of(" \t\r\n") - first + 1);
			if (event.Name.size() > AnimationEvent::MaxNameLength)
				event.Name.resize(AnimationEvent::MaxNameLength);
			event.Time = std::isfinite(event.Time) ? std::clamp(event.Time, 0.0f, m_Duration) : 0.0f;
			m_Events.push_back(std::move(event));
		}
		std::stable_sort(m_Events.begin(), m_Events.end(), [](const AnimationEvent& a, const AnimationEvent& b) { return a.Time < b.Time; });
	}

	void AnimationClip::CollectEvents(float from, float to, bool forward, bool wrapped, bool includeFrom, std::vector<const AnimationEvent*>& out) const
	{
		// Forward, an event fires once its time is reached: from < time <= to (from <= time when the clip
		// has just started at 'from'). Backward, the same the other way.
		auto between = [&](float low, float high, bool lowOpen, bool highOpen)
		{
			if (forward)
			{
				for (const AnimationEvent& event : m_Events)
				{
					if ((lowOpen ? event.Time > low : event.Time >= low) && (highOpen ? event.Time < high : event.Time <= high))
						out.push_back(&event);
				}
			}
			else
			{
				for (auto event = m_Events.rbegin(); event != m_Events.rend(); ++event)
				{
					if ((lowOpen ? event->Time > low : event->Time >= low) && (highOpen ? event->Time < high : event->Time <= high))
						out.push_back(&*event);
				}
			}
		};
		if (m_Events.empty())
			return;
		if (forward)
		{
			if (!wrapped)
				between(from, to, !includeFrom, false);
			else
			{
				// To the end, then round from the start, where the clip begins again. A whole circle in
				// one step comes back to 'from', which it meets once.
				between(from, m_Duration, !includeFrom, false);
				between(0.0f, to, false, includeFrom && to >= from);
			}
		}
		else
		{
			if (!wrapped)
				between(to, from, false, !includeFrom);
			else
			{
				between(0.0f, from, false, !includeFrom);
				between(to, m_Duration, includeFrom && to <= from, false);
			}
		}
	}

	std::optional<LoopSeam> FindLoopSeam(const AnimationClip& clip, const Skeleton& skeleton, float degrees, float meters)
	{
		if (clip.GetDuration() <= 0.0f)
			return std::nullopt;
		std::vector<JointPose> first = skeleton.GetRestPose(), last = first;
		clip.Sample(0.0f, first);
		clip.Sample(clip.GetDuration(), last);
		return FindLoopSeam(first, last, skeleton, degrees, meters);
	}

	std::optional<LoopSeam> FindLoopSeam(const std::vector<JointPose>& first, const std::vector<JointPose>& last, const Skeleton& skeleton,
		float degrees, float meters)
	{
		if (first.size() != skeleton.GetJointCount() || last.size() != first.size())
			return std::nullopt;
		// The worst bone, by how far past its tolerance it is.
		std::optional<LoopSeam> worst;
		float worstExcess = 1.0f;
		for (size_t j = 0; j < first.size(); j++)
		{
			const float dot = std::min(1.0f, std::abs(glm::dot(first[j].Rotation, last[j].Rotation)));
			const float turned = glm::degrees(2.0f * std::acos(dot));
			const float moved = glm::length(first[j].Translation - last[j].Translation);
			const float excess = std::max(degrees > 0.0f ? turned / degrees : 0.0f, meters > 0.0f ? moved / meters : 0.0f);
			if (excess > worstExcess)
			{
				worstExcess = excess;
				worst = LoopSeam { skeleton.GetJoints()[j].Name, turned, moved };
			}
		}
		return worst;
	}

}
