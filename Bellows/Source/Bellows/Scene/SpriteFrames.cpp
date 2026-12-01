#include "bwpch.h"
#include "Bellows/Scene/SpriteFrames.h"

#include <algorithm>
#include <atomic>
#include <cmath>

namespace Bellows {

	namespace {

		// Cell numbers run like a tileset's tiles.
		constexpr int c_MaxCell = (1 << 20) - 1;

		uint64_t NextVersion()
		{
			static std::atomic<uint64_t> s_Counter = 0;
			return ++s_Counter;
		}

		Json ToJsonPair(glm::ivec2 value)
		{
			return Json::array({ value.x, value.y });
		}

		// A pair of whole numbers; anything else is reported and 'value' is kept.
		void ReadPair(const Json& json, const char* key, glm::ivec2& value)
		{
			glm::vec2 read(value);
			JsonRead(json, key, read);
			value = glm::ivec2(glm::round(glm::clamp(read, glm::vec2(-1e7f), glm::vec2(1e7f))));
		}

		float HeldOr(float value, float low, float high, float fallback)
		{
			return std::isfinite(value) ? std::clamp(value, low, high) : fallback;
		}

	}

	float SpriteClip::GetFrameSeconds(int frame) const
	{
		if (frame < 0 || static_cast<size_t>(frame) >= Frames.size())
			return 0.0f;
		const float fps = HeldOr(Fps, MinFps, MaxFps, 10.0f);
		const float duration = HeldOr(Frames[frame].Duration, SpriteFrame::MinDuration, SpriteFrame::MaxDuration, 1.0f);
		return duration / fps;
	}

	float SpriteClip::GetSeconds() const
	{
		float seconds = 0.0f;
		for (size_t frame = 0; frame < Frames.size(); frame++)
			seconds += GetFrameSeconds(static_cast<int>(frame));
		return seconds;
	}

	SpriteFrames::SpriteFrames()
		: m_Version(NextVersion())
	{
	}

	void SpriteFrames::Changed()
	{
		m_Version = NextVersion();
	}

	int SpriteFrames::FindClip(std::string_view name) const
	{
		for (size_t index = 0; index < m_Clips.size(); index++)
		{
			if (m_Clips[index].Name == name)
				return static_cast<int>(index);
		}
		return -1;
	}

	SpriteClip SpriteFrames::Sanitized(SpriteClip clip)
	{
		clip.Grid = clip.Grid.Clamped();
		clip.Fps = HeldOr(clip.Fps, SpriteClip::MinFps, SpriteClip::MaxFps, 10.0f);
		if (clip.Frames.size() > SpriteClip::MaxFrames)
			clip.Frames.resize(SpriteClip::MaxFrames);
		for (SpriteFrame& frame : clip.Frames)
		{
			frame.Cell = std::clamp(frame.Cell, 0, c_MaxCell);
			frame.Duration = HeldOr(frame.Duration, SpriteFrame::MinDuration, SpriteFrame::MaxDuration, 1.0f);
			const size_t first = frame.Event.find_first_not_of(" \t\r\n");
			frame.Event = first == std::string::npos ? std::string() : frame.Event.substr(first, frame.Event.find_last_not_of(" \t\r\n") - first + 1);
			if (frame.Event.size() > SpriteFrame::MaxEventLength)
				frame.Event.resize(SpriteFrame::MaxEventLength);
		}
		return clip;
	}

	bool SpriteFrames::IsUsableName(std::string_view name, size_t except) const
	{
		if (name.empty() || name.size() > SpriteClip::MaxNameLength)
			return false;
		const int existing = FindClip(name);
		return existing < 0 || static_cast<size_t>(existing) == except;
	}

	bool SpriteFrames::AddClip(SpriteClip clip)
	{
		if (m_Clips.size() >= MaxClips || !IsUsableName(clip.Name, m_Clips.size()))
			return false;
		m_Clips.push_back(Sanitized(std::move(clip)));
		Changed();
		return true;
	}

	bool SpriteFrames::SetClip(size_t index, SpriteClip clip)
	{
		if (index >= m_Clips.size() || !IsUsableName(clip.Name, index))
			return false;
		clip = Sanitized(std::move(clip));
		if (clip == m_Clips[index])
			return true;
		m_Clips[index] = std::move(clip);
		Changed();
		return true;
	}

	void SpriteFrames::RemoveClip(size_t index)
	{
		if (index >= m_Clips.size())
			return;
		m_Clips.erase(m_Clips.begin() + static_cast<std::ptrdiff_t>(index));
		Changed();
	}

	void SpriteFrames::MoveClip(size_t from, size_t to)
	{
		if (m_Clips.empty())
			return;
		from = std::min(from, m_Clips.size() - 1);
		to = std::min(to, m_Clips.size() - 1);
		if (from == to)
			return;
		SpriteClip clip = std::move(m_Clips[from]);
		m_Clips.erase(m_Clips.begin() + static_cast<std::ptrdiff_t>(from));
		m_Clips.insert(m_Clips.begin() + static_cast<std::ptrdiff_t>(to), std::move(clip));
		Changed();
	}

	std::string SpriteFrames::MakeUniqueName(std::string_view base) const
	{
		std::string start(base.empty() ? std::string_view("Clip") : base);
		if (start.size() > SpriteClip::MaxNameLength - 8)
			start.resize(SpriteClip::MaxNameLength - 8);
		if (FindClip(start) < 0)
			return start;
		for (size_t number = 2;; number++)
		{
			std::string name = start + " " + std::to_string(number);
			if (FindClip(name) < 0)
				return name;
		}
	}

	Json SpriteFrames::ToJson() const
	{
		Json clips = Json::array();
		for (const SpriteClip& clip : m_Clips)
		{
			Json frames = Json::array();
			for (const SpriteFrame& frame : clip.Frames)
			{
				Json entry;
				if (frame.Texture.empty())
					entry["Cell"] = frame.Cell;
				else
					entry["Texture"] = frame.Texture;
				entry["Duration"] = frame.Duration;
				if (!frame.Event.empty())
					entry["Event"] = frame.Event;
				frames.push_back(std::move(entry));
			}
			Json entry;
			entry["Name"] = clip.Name;
			entry["Texture"] = clip.Texture;
			entry["CellSize"] = ToJsonPair(clip.Grid.CellSize);
			entry["Margin"] = ToJsonPair(clip.Grid.Margin);
			entry["Spacing"] = ToJsonPair(clip.Grid.Spacing);
			entry["Fps"] = clip.Fps;
			entry["Loop"] = clip.Loop;
			entry["Frames"] = std::move(frames);
			clips.push_back(std::move(entry));
		}
		Json json;
		json["Clips"] = std::move(clips);
		return json;
	}

	Ref<SpriteFrames> SpriteFrames::FromJson(const Json& json)
	{
		if (!json.is_object())
			return nullptr;
		Ref<SpriteFrames> set = CreateRef<SpriteFrames>();
		auto clips = json.find("Clips");
		if (clips == json.end())
			return set;
		if (!clips->is_array())
		{
			JsonReadIssues::Report(json, "Clips");
			return set;
		}
		for (const Json& entry : *clips)
		{
			if (!entry.is_object())
			{
				JsonReadIssues::Report(json, "Clips");
				continue;
			}
			SpriteClip clip;
			JsonRead(entry, "Name", clip.Name);
			JsonRead(entry, "Texture", clip.Texture);
			ReadPair(entry, "CellSize", clip.Grid.CellSize);
			ReadPair(entry, "Margin", clip.Grid.Margin);
			ReadPair(entry, "Spacing", clip.Grid.Spacing);
			JsonRead(entry, "Fps", clip.Fps);
			JsonRead(entry, "Loop", clip.Loop);
			auto frames = entry.find("Frames");
			if (frames != entry.end() && frames->is_array())
			{
				for (const Json& item : *frames)
				{
					if (clip.Frames.size() >= SpriteClip::MaxFrames || !item.is_object())
					{
						JsonReadIssues::Report(entry, "Frames");
						break;
					}
					SpriteFrame frame;
					double cell = 0.0;
					JsonRead(item, "Texture", frame.Texture);
					JsonRead(item, "Cell", cell);
					JsonRead(item, "Duration", frame.Duration);
					JsonRead(item, "Event", frame.Event);
					if (frame.Texture.empty() && (cell < 0.0 || cell > c_MaxCell || cell != std::floor(cell)))
					{
						JsonReadIssues::Report(entry, "Frames");
						continue;
					}
					frame.Cell = frame.Texture.empty() ? static_cast<int>(cell) : 0;
					clip.Frames.push_back(std::move(frame));
				}
			}
			else if (frames != entry.end())
				JsonReadIssues::Report(entry, "Frames");
			if (!set->AddClip(std::move(clip)))
				JsonReadIssues::Report(json, "Clips");
		}
		return set;
	}

	namespace SpriteAnimation {

		void Start(const SpriteClip& clip, PlayState& state, int frame, float speed)
		{
			state = PlayState();
			if (clip.Frames.empty())
				return;
			const int last = static_cast<int>(clip.Frames.size()) - 1;
			state.Frame = frame < 0 ? last : std::min(frame, last);
			state.FrameTime = speed < 0.0f ? clip.GetFrameSeconds(state.Frame) : 0.0f;
			state.Playing = true;
		}

		bool Advance(const SpriteClip& clip, PlayState& state, float seconds, float speed, std::vector<int>* outShown)
		{
			if (!state.Playing || clip.Frames.empty())
				return false;
			const int count = static_cast<int>(clip.Frames.size());
			// The clip may have been edited since the frame was chosen.
			state.Frame = std::clamp(state.Frame, 0, count - 1);
			state.FrameTime = std::clamp(state.FrameTime, 0.0f, clip.GetFrameSeconds(state.Frame));
			if (!state.Shown)
			{
				state.Shown = true;
				if (outShown)
					outShown->push_back(state.Frame);
			}

			float step = seconds * std::abs(speed);
			if (!std::isfinite(step) || step <= 0.0f)
				return false;
			// Whole times round a looping clip change nothing; this also bounds the loop below.
			const float total = clip.GetSeconds();
			if (clip.Loop && step >= total)
				step = std::fmod(step, total);

			const bool backward = speed < 0.0f;
			for (int guard = 0; guard <= 2 * count + 2; guard++)
			{
				if (!backward)
				{
					const float remaining = clip.GetFrameSeconds(state.Frame) - state.FrameTime;
					if (step < remaining)
					{
						state.FrameTime += step;
						return false;
					}
					step -= remaining;
					if (state.Frame + 1 < count)
						state.Frame++;
					else if (clip.Loop)
						state.Frame = 0;
					else
					{
						state.FrameTime = clip.GetFrameSeconds(state.Frame);
						state.Playing = false;
						state.Ended = true;
						return true;
					}
					state.FrameTime = 0.0f;
					if (outShown)
						outShown->push_back(state.Frame);
				}
				else
				{
					if (step < state.FrameTime)
					{
						state.FrameTime -= step;
						return false;
					}
					step -= state.FrameTime;
					if (state.Frame > 0)
						state.Frame--;
					else if (clip.Loop)
						state.Frame = count - 1;
					else
					{
						state.FrameTime = 0.0f;
						state.Playing = false;
						state.Ended = true;
						return true;
					}
					state.FrameTime = clip.GetFrameSeconds(state.Frame);
					if (outShown)
						outShown->push_back(state.Frame);
				}
			}
			return false;
		}

	}

}
