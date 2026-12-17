#pragma once

#include "Bellows/Scene/Components.h"

#include <glm/glm.hpp>

#include <functional>
#include <vector>

namespace Bellows {

	class Mesh;

	// Mesh particles (debris): their shapes, how they bounce off the scene (light collisions) and the
	// dust where they land. The scene loads the models, supplies the collision query and plays the
	// landing sounds; this works only on the emitter's data, so it can be tested without a physics world.
	namespace DebrisSystem {

		// Fills the emitter's chunk shapes from its loaded models: one per model in Meshes, or, with
		// MeshParts, one per part of the first model (with the submeshes to hide to draw each part alone).
		// Models that didn't load get a 1-meter cube's shape, so the particle count never changes.
		void SetShapes(ParticleEmitterComponent& emitter, const std::vector<Ref<Mesh>>& meshes);

		// A chunk's middle and half size in its model's space (a 1-meter cube's before the models load).
		glm::vec3 GetChunkCenter(const ParticleEmitterComponent& emitter, const Particle& particle);
		glm::vec3 GetChunkHalfSize(const ParticleEmitterComponent& emitter, const Particle& particle);

		// Where a chunk's model is drawn: turned about its own middle, scaled by the particle's size,
		// with its middle at the particle. 'toWorld' places a local-space emitter's particles.
		glm::mat4 GetChunkTransform(const ParticleEmitterComponent& emitter, const Particle& particle, const glm::mat4& toWorld);

		// How far a chunk's middle sits above a surface it rests on, turned as it is.
		float GetRestHeight(const ParticleEmitterComponent& emitter, const Particle& particle, const glm::vec3& normal);

		// Sweeps a ball of 'radius' from 'origin' along the unit 'direction' up to 'distance'; on a hit
		// fills where it touched, the surface's normal (facing back along the sweep) and how far it went.
		using SweepFunction = std::function<bool(const glm::vec3& origin, const glm::vec3& direction, float distance, float radius,
			glm::vec3& outPoint, glm::vec3& outNormal, float& outDistance)>;

		// A chunk's first hit at least MinImpactSpeed hard.
		struct Landing
		{
			glm::vec3 Position { 0.0f };	// Where it touched
			glm::vec3 Normal { 0.0f, 1.0f, 0.0f };
			float Speed = 0.0f;				// m/s into the surface
		};

		// Light collisions: sweeps each moving chunk from where it was to where it went, and on a hit puts
		// it there, bounces and slows it (Bounce, Friction) and lets it come to rest on ground-like
		// surfaces, where over the next 'seconds' steps it tips over onto its flattest side, so it lies on
		// the surface instead of standing on a corner. Adds each landing to 'outLandings'. Only for
		// world-space mesh emitters with Light collision.
		void Collide(ParticleEmitterComponent& emitter, const SweepFunction& sweep, float seconds, std::vector<Landing>& outLandings);

		// 'orientation' turned the least it takes to lie a side of its box flat on a surface facing 'normal'.
		glm::quat LieFlat(const glm::quat& orientation, const glm::vec3& normal);

		// A puff of dust where a chunk landed, harder landings spreading it faster.
		void AddDust(ParticleEmitterComponent& emitter, const Landing& landing);
		// Ages and drifts the dust, removing puffs that faded.
		void UpdateDust(ParticleEmitterComponent& emitter, float seconds);
		// A dust puff's size (meters across) and color now.
		float GetDustSize(const ParticleEmitterComponent& emitter, const Particle& dust);
		glm::vec4 GetDustColor(const ParticleEmitterComponent& emitter, const Particle& dust);

		// A landing sound's pitch, varied by LandingPitchVariation from the emitter's random state.
		float NextLandingPitch(ParticleEmitterComponent& emitter);

		// Below this speed (m/s) a chunk on a surface facing up at least c_GroundSlope comes to rest.
		constexpr float c_RestSpeed = 0.35f;
		constexpr float c_GroundSlope = 0.6f;	// The normal's up part: about 53 degrees from level
		constexpr float c_SettleRate = 12.0f;
		// Landing sounds one emitter starts in a frame, the hardest landings first: a shower of rocks
		// sounds no thinner, and the frame doesn't load the sound dozens of times at once.
		constexpr size_t c_MaxLandingSounds = 4;	// How quickly a resting chunk tips onto its side (per second)
	}

}
