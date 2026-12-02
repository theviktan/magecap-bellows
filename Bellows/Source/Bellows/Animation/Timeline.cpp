#include "bwpch.h"
#include "Bellows/Animation/Timeline.h"

#include "Bellows/Animation/AnimationPlayer.h"
#include "Bellows/Math/Easing.h"

#include <algorithm>
#include <atomic>
#include <cmath>

namespace Bellows {

	namespace {

		uint64_t NextVersion()
		{
			static std::atomic<uint64_t> s_Counter = 0;
			return ++s_Counter;
		}

		float HeldOr(float value, float low, float high, float fallback)
		{
			return std::isfinite(value) ? std::clamp(value, low, high) : fallback;
		}

		std::string Trimmed(const std::string& text, size_t maxLength)
		{
			const size_t first = text.find_first_not_of(" \t\r\n");
			std::string trimmed = first == std::string::npos ? std::string() : text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1);
			if (trimmed.size() > maxLength)
				trimmed.resize(maxLength);
			return trimmed;
		}

		// A key's ease as saved: "" for straight, "hold", or one of ForgeScript's style names as it spells
		// them. A name it doesn't know moves straight.
		std::string CleanEase(const std::string& ease)
		{
			const std::string trimmed = Trimmed(ease, TimelineKey::MaxTextLength);
			std::string lower = trimmed;
			std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
			if (lower.empty() || lower == "linear")
				return {};
			if (lower == "hold")
				return "hold";
			const Math::EaseCurve curve = Math::FindEaseCurve(trimmed);
			return curve ? std::string(curve.GetStyle()) : std::string();
		}

		constexpr float c_MaxValue = 1e9f;

		// A key's value: a number, or a list of 1 to 4 numbers (the rest are 0). Anything else is reported
		// and the value stays 0.
		void ReadValue(const Json& key, glm::vec4& value)
		{
			auto it = key.find("Value");
			if (it == key.end())
				return;
			if (it->is_number())
			{
				value = glm::vec4(it->get<float>(), 0.0f, 0.0f, 0.0f);
				return;
			}
			if (!it->is_array() || it->empty() || it->size() > 4)
			{
				JsonReadIssues::Report(key, "Value");
				return;
			}
			glm::vec4 read(0.0f);
			for (size_t i = 0; i < it->size(); i++)
			{
				if (!(*it)[i].is_number())
				{
					JsonReadIssues::Report(key, "Value");
					return;
				}
				read[static_cast<int>(i)] = (*it)[i].get<float>();
			}
			value = read;
		}

	}

	const char* TimelineTrackTypeToString(TimelineTrackType type)
	{
		switch (type)
		{
			case TimelineTrackType::Property: return "Property";
			case TimelineTrackType::Event: return "Event";
			case TimelineTrackType::Clip: return "Clip";
		}
		return "Property";
	}

	std::optional<TimelineTrackType> TimelineTrackTypeFromString(std::string_view text)
	{
		for (TimelineTrackType type : { TimelineTrackType::Property, TimelineTrackType::Event, TimelineTrackType::Clip })
		{
			if (text == TimelineTrackTypeToString(type))
				return type;
		}
		return std::nullopt;
	}

	Timeline::Timeline()
		: m_Version(NextVersion())
	{
	}

	void Timeline::Changed()
	{
		m_Version = NextVersion();
	}

	void Timeline::SetLength(float seconds)
	{
		const float length = HeldOr(seconds, MinLength, MaxLength, m_Length);
		if (length == m_Length)
			return;
		m_Length = length;
		// Keys past the new end are kept at it, so shortening never loses one.
		for (TimelineTrack& track : m_Tracks)
			track = Sanitized(std::move(track), m_Length);
		Changed();
	}

	void Timeline::SetLooping(bool loop)
	{
		if (loop == m_Loop)
			return;
		m_Loop = loop;
		Changed();
	}

	void Timeline::Assign(const Timeline& other)
	{
		if (&other == this)
			return;
		m_Length = other.m_Length;
		m_Loop = other.m_Loop;
		m_Tracks = other.m_Tracks;
		Changed();
	}

	TimelineTrack Timeline::Sanitized(TimelineTrack track, float length)
	{
		length = HeldOr(length, MinLength, MaxLength, MinLength);
		track.Target = Trimmed(track.Target, TimelineTrack::MaxPathLength);
		// "/Door/" and "Door//Panel" name the same entity as "Door/Panel".
		std::string path;
		size_t start = 0;
		while (start <= track.Target.size())
		{
			const size_t slash = std::min(track.Target.find('/', start), track.Target.size());
			if (slash > start)
				path += (path.empty() ? "" : "/") + track.Target.substr(start, slash - start);
			start = slash + 1;
		}
		track.Target = std::move(path);
		track.Property = track.Type == TimelineTrackType::Property ? Trimmed(track.Property, TimelineKey::MaxTextLength) : std::string();
		if (track.Keys.size() > TimelineTrack::MaxKeys)
			track.Keys.resize(TimelineTrack::MaxKeys);
		for (TimelineKey& key : track.Keys)
		{
			key.Time = HeldOr(key.Time, 0.0f, length, 0.0f);
			if (track.Type == TimelineTrackType::Property)
			{
				for (int i = 0; i < 4; i++)
					key.Value[i] = HeldOr(key.Value[i], -c_MaxValue, c_MaxValue, 0.0f);
				key.Ease = CleanEase(key.Ease);
				key.Text.clear();
				key.Fade = TimelineKey().Fade;
			}
			else
			{
				key.Value = glm::vec4(0.0f);
				key.Ease.clear();
				key.Text = Trimmed(key.Text, TimelineKey::MaxTextLength);
				key.Fade = track.Type == TimelineTrackType::Clip ? HeldOr(key.Fade, 0.0f, AnimationPlayer::MaxFadeSeconds, TimelineKey().Fade) : TimelineKey().Fade;
			}
		}
		// Keys at the same time keep the order they were given.
		std::stable_sort(track.Keys.begin(), track.Keys.end(), [](const TimelineKey& a, const TimelineKey& b) { return a.Time < b.Time; });
		return track;
	}

	bool Timeline::AddTrack(TimelineTrack track)
	{
		if (m_Tracks.size() >= MaxTracks)
			return false;
		m_Tracks.push_back(Sanitized(std::move(track), m_Length));
		Changed();
		return true;
	}

	bool Timeline::SetTrack(size_t index, TimelineTrack track)
	{
		if (index >= m_Tracks.size())
			return false;
		track = Sanitized(std::move(track), m_Length);
		if (track == m_Tracks[index])
			return true;
		m_Tracks[index] = std::move(track);
		Changed();
		return true;
	}

	void Timeline::RemoveTrack(size_t index)
	{
		if (index >= m_Tracks.size())
			return;
		m_Tracks.erase(m_Tracks.begin() + static_cast<std::ptrdiff_t>(index));
		Changed();
	}

	void Timeline::MoveTrack(size_t from, size_t to)
	{
		if (m_Tracks.empty() || from >= m_Tracks.size())
			return;
		to = std::min(to, m_Tracks.size() - 1);
		if (from == to)
			return;
		TimelineTrack track = std::move(m_Tracks[from]);
		m_Tracks.erase(m_Tracks.begin() + static_cast<std::ptrdiff_t>(from));
		m_Tracks.insert(m_Tracks.begin() + static_cast<std::ptrdiff_t>(to), std::move(track));
		Changed();
	}

	glm::vec4 Timeline::Sample(const TimelineTrack& track, float seconds)
	{
		const std::vector<TimelineKey>& keys = track.Keys;
		if (keys.empty())
			return glm::vec4(0.0f);
		if (!(seconds > keys.front().Time))
			return keys.front().Value;
		if (seconds >= keys.back().Time)
			return keys.back().Value;
		// The last key at or before 'seconds'; the one after it is later.
		const auto next = std::upper_bound(keys.begin(), keys.end(), seconds, [](float time, const TimelineKey& key) { return time < key.Time; });
		const TimelineKey& to = *next;
		const TimelineKey& from = *(next - 1);
		if (from.Ease == "hold")
			return from.Value;
		const float span = to.Time - from.Time;
		double t = span > 0.0f ? static_cast<double>(seconds - from.Time) / static_cast<double>(span) : 1.0;
		if (!from.Ease.empty())
			t = Math::FindEaseCurve(from.Ease)(t);
		return glm::mix(from.Value, to.Value, static_cast<float>(t));
	}

	void Timeline::KeysPassed(const TimelineTrack& track, float from, float to, bool fromIncluded, std::vector<size_t>& outKeys)
	{
		for (size_t index = 0; index < track.Keys.size(); index++)
		{
			const float time = track.Keys[index].Time;
			if ((fromIncluded ? time >= from : time > from) && time <= to)
				outKeys.push_back(index);
		}
	}

	Json Timeline::ToJson() const
	{
		Json json;
		json["Length"] = m_Length;
		json["Loop"] = m_Loop;
		Json tracks = Json::array();
		for (const TimelineTrack& track : m_Tracks)
		{
			Json entry;
			entry["Type"] = TimelineTrackTypeToString(track.Type);
			entry["Target"] = track.Target;
			if (track.Type == TimelineTrackType::Property)
				entry["Property"] = track.Property;
			if (track.Muted)
				entry["Muted"] = true;
			Json keys = Json::array();
			for (const TimelineKey& key : track.Keys)
			{
				Json k;
				k["Time"] = key.Time;
				switch (track.Type)
				{
					case TimelineTrackType::Property:
						k["Value"] = Json::array({ key.Value.x, key.Value.y, key.Value.z, key.Value.w });
						if (!key.Ease.empty())
							k["Ease"] = key.Ease;
						break;
					case TimelineTrackType::Event:
						k["Event"] = key.Text;
						break;
					case TimelineTrackType::Clip:
						k["Clip"] = key.Text;
						k["Fade"] = key.Fade;
						break;
				}
				keys.push_back(std::move(k));
			}
			entry["Keys"] = std::move(keys);
			tracks.push_back(std::move(entry));
		}
		json["Tracks"] = std::move(tracks);
		return json;
	}

	Ref<Timeline> Timeline::FromJson(const Json& json)
	{
		Ref<Timeline> timeline = CreateRef<Timeline>();
		if (!json.is_object())
			return timeline;
		float length = timeline->m_Length;
		JsonRead(json, "Length", length);
		timeline->m_Length = HeldOr(length, MinLength, MaxLength, timeline->m_Length);
		JsonRead(json, "Loop", timeline->m_Loop);

		auto tracks = json.find("Tracks");
		if (tracks == json.end())
			return timeline;
		if (!tracks->is_array())
		{
			JsonReadIssues::Report(json, "Tracks");
			return timeline;
		}
		for (const Json& entry : *tracks)
		{
			if (timeline->m_Tracks.size() >= MaxTracks)
				break;
			if (!entry.is_object())
			{
				JsonReadIssues::Report(json, "Tracks");
				continue;
			}
			std::string typeName = TimelineTrackTypeToString(TimelineTrackType::Property);
			JsonRead(entry, "Type", typeName);
			const std::optional<TimelineTrackType> type = TimelineTrackTypeFromString(typeName);
			if (!type)
			{
				JsonReadIssues::Report(entry, "Type");
				continue;
			}
			TimelineTrack track;
			track.Type = *type;
			JsonRead(entry, "Target", track.Target);
			JsonRead(entry, "Property", track.Property);
			JsonRead(entry, "Muted", track.Muted);
			if (auto keys = entry.find("Keys"); keys != entry.end())
			{
				if (!keys->is_array())
					JsonReadIssues::Report(entry, "Keys");
				else
				{
					for (const Json& k : *keys)
					{
						if (track.Keys.size() >= TimelineTrack::MaxKeys)
							break;
						if (!k.is_object())
						{
							JsonReadIssues::Report(entry, "Keys");
							continue;
						}
						TimelineKey key;
						JsonRead(k, "Time", key.Time);
						ReadValue(k, key.Value);
						JsonRead(k, "Ease", key.Ease);
						JsonRead(k, "Event", key.Text);
						if (track.Type == TimelineTrackType::Clip)
							JsonRead(k, "Clip", key.Text);
						JsonRead(k, "Fade", key.Fade);
						track.Keys.push_back(std::move(key));
					}
				}
			}
			timeline->m_Tracks.push_back(Sanitized(std::move(track), timeline->m_Length));
		}
		return timeline;
	}

}
