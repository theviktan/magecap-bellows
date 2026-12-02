#pragma once

#include "Bellows/Scene/Entity.h"

#include <string_view>

namespace Bellows {

	struct TimelineComponent;

	// How a Timeline component plays: what scripts call and what Scene::UpdateTimelines uses.
	namespace TimelineSystem {

		// Loads the component's timeline when its path changed, or takes the edited one from the asset
		// cache (the editor saved a change), and remakes the per-track caches when the timeline changed.
		void Refresh(TimelineComponent& timeline);

		// Plays from where it is; from the start when it stopped or reached the end of a timeline that
		// doesn't loop.
		void Play(TimelineComponent& timeline);
		// Holds it where it is; Play goes on from there.
		void Pause(TimelineComponent& timeline);
		// Stops it and goes back to the start for the next Play. The values it set stay as they are.
		void Stop(TimelineComponent& timeline);
		// Jumps to 'seconds' (held to the timeline's length): its values go out on the next update, and
		// events and clips at exactly that time are passed when it plays on.
		void Seek(TimelineComponent& timeline, float seconds);

		// The entity a track names: 'path' is child names from 'player' ("" is 'player' itself,
		// "Door/Panel" its child Door's child Panel). A null entity when there's none.
		Entity FindTarget(Entity player, std::string_view path);

	}

}
