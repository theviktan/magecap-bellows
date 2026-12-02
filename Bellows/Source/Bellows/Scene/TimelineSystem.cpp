#include "bwpch.h"
#include "Bellows/Scene/TimelineSystem.h"

#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Scene/Components.h"
#include "Bellows/Scripting/TweenProperties.h"

#include <algorithm>

namespace Bellows::TimelineSystem {

	void Refresh(TimelineComponent& timeline)
	{
		if (timeline.LoadedTimelinePath != timeline.TimelinePath)
		{
			timeline.RuntimeTimeline = timeline.TimelinePath.empty() ? nullptr : AssetManager::GetTimeline(timeline.TimelinePath);
			timeline.LoadedTimelinePath = timeline.TimelinePath;
			timeline.RuntimeTime = 0.0f;
			timeline.RuntimePlaying = false;
			timeline.RuntimeFromKeyTime = true;
			timeline.RuntimeVersion = 0;
		}
		else if (Ref<Timeline> loaded = AssetManager::FindLoadedTimeline(timeline.TimelinePath); loaded && loaded != timeline.RuntimeTimeline)
			timeline.RuntimeTimeline = loaded;

		if (!timeline.RuntimeTimeline)
		{
			timeline.RuntimeProperties.clear();
			timeline.RuntimeWarned.clear();
			return;
		}
		const Timeline& asset = *timeline.RuntimeTimeline;
		if (timeline.RuntimeVersion == asset.GetVersion())
			return;
		timeline.RuntimeVersion = asset.GetVersion();
		timeline.RuntimeTime = std::min(timeline.RuntimeTime, asset.GetLength());
		const std::vector<TimelineTrack>& tracks = asset.GetTracks();
		timeline.RuntimeProperties.assign(tracks.size(), nullptr);
		timeline.RuntimeWarned.assign(tracks.size(), 0);
		const std::vector<TweenProperty>& properties = Scripting::GetTweenProperties();
		for (size_t index = 0; index < tracks.size(); index++)
		{
			if (tracks[index].Type != TimelineTrackType::Property)
				continue;
			auto it = std::find_if(properties.begin(), properties.end(), [&](const TweenProperty& property) { return property.Name == tracks[index].Property; });
			if (it != properties.end())
				timeline.RuntimeProperties[index] = &*it;
		}
	}

	void Play(TimelineComponent& timeline)
	{
		const float length = timeline.RuntimeTimeline ? timeline.RuntimeTimeline->GetLength() : 0.0f;
		if (timeline.RuntimeTime >= length)
			timeline.RuntimeTime = 0.0f;
		if (timeline.RuntimeTime == 0.0f)
			timeline.RuntimeFromKeyTime = true;
		timeline.RuntimePlaying = true;
	}

	void Pause(TimelineComponent& timeline)
	{
		timeline.RuntimePlaying = false;
	}

	void Stop(TimelineComponent& timeline)
	{
		timeline.RuntimePlaying = false;
		timeline.RuntimeTime = 0.0f;
		timeline.RuntimeFromKeyTime = true;
	}

	void Seek(TimelineComponent& timeline, float seconds)
	{
		const float length = timeline.RuntimeTimeline ? timeline.RuntimeTimeline->GetLength() : 0.0f;
		timeline.RuntimeTime = std::isfinite(seconds) ? std::clamp(seconds, 0.0f, length) : 0.0f;
		timeline.RuntimeFromKeyTime = true;
		timeline.RuntimeApplyOnce = true;
	}

	Entity FindTarget(Entity player, std::string_view path)
	{
		Entity at = player;
		size_t start = 0;
		while (at && start < path.size())
		{
			const size_t slash = std::min(path.find('/', start), path.size());
			const std::string_view name = path.substr(start, slash - start);
			Entity found;
			for (Entity child : at.GetChildren())
			{
				if (child.GetName() == name)
				{
					found = child;
					break;
				}
			}
			at = found;
			start = slash + 1;
		}
		return at;
	}

}
