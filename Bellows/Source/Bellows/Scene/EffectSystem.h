#pragma once

#include "Bellows/Scene/Components.h"
#include "Bellows/Scene/Entity.h"

#include <glm/glm.hpp>

#include <string>

namespace Bellows {

	// How Effect components play their .beffect: what scripts call and what Scene::UpdateEffects uses.
	namespace EffectSystem {

		// Plays from the start: a running effect's layers start over, and particles already sent are cleared.
		void Play(Entity entity);
		// Stops it: every layer ends now (emitters stop sending). With 'clear', particles already sent go too.
		void Stop(Entity entity, bool clear);

		// Makes an entity at 'position' that plays the effect once and removes itself when it finishes;
		// with a 'parent', the entity is placed under it (at 'position' in the parent's space) and follows it.
		// A null entity, and the reason in 'outError', when the effect can't be read.
		Entity PlayAt(Scene& scene, const std::string& effectPath, const glm::vec3& position, Entity parent, std::string& outError);

		// Steps every Effect component by 'seconds': makes their layers when the effect or its path changed,
		// starts and ends layers as the time passes them, fades lights, starts camera shakes, loops or finishes
		// effects, and sends 'effect finished' (once every particle of a finished effect has died).
		void Update(Scene& scene, float seconds);

		// The editor's preview of an effect being edited, whose layers are the children of 'root' (not made
		// by an Effect). PreviewStart turns every layer off, ready to start; PreviewStep plays them as an
		// Effect would, looping, from 'time' by 'seconds'; PreviewStop turns every layer back on, as
		// it's edited, with its particles cleared.
		void PreviewStart(Scene& scene, Entity root);
		void PreviewStep(Scene& scene, Entity root, float length, float& time, float seconds);
		void PreviewStop(Scene& scene, Entity root);

		// Where a layer ends on its effect's timeline: Start + Duration, or the effect's end when Duration is 0.
		float GetLayerEnd(const EffectLayerComponent& layer, float effectLength);
		// A light's brightness multiplier 'time' seconds into the effect: 1 before its keys or with none.
		float GetFade(const EffectLayerComponent& layer, float time, float effectLength);
		// A layer's shake strength felt 'distance' meters away: all of it within the radius's start, fading
		// straight to nothing at the radius (a radius of 0 is felt everywhere).
		float GetShakeStrength(const EffectLayerComponent& layer, float distance);

		// Holds every value to its range and puts the fade's keys in order (at most MaxFadeKeys).
		void Clamp(EffectLayerComponent& layer);

	}

}
