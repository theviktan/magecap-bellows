#pragma once

#include "Bellows/Renderer/ShaderInterop.h"
#include "Bellows/Scene/Components.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <optional>
#include <string_view>

namespace Bellows {

	// "point", "sphere", "box", "ring", "line"; "additive", "alpha"; "camera", "stretched", "flat"
	// (how scenes and scripts name them). Unknown text: none.
	const char* ParticleShapeToString(ParticleShape shape);
	std::optional<ParticleShape> ParticleShapeFromString(std::string_view text);
	const char* ParticleBlendToString(ParticleBlend blend);
	std::optional<ParticleBlend> ParticleBlendFromString(std::string_view text);
	const char* ParticleFacingToString(ParticleFacing facing);
	std::optional<ParticleFacing> ParticleFacingFromString(std::string_view text);
	// "sprite", "mesh"; "none", "light", "full".
	const char* ParticleLookToString(ParticleLook look);
	std::optional<ParticleLook> ParticleLookFromString(std::string_view text);
	const char* ParticleCollisionToString(ParticleCollision collision);
	std::optional<ParticleCollision> ParticleCollisionFromString(std::string_view text);

	// Particle emitters on the CPU: the scene calls Update once a frame for each emitter; scripts call
	// Play, Stop and Emit. Each emitter keeps its own random state, so a run is the same every time.
	namespace ParticleSystem {

		// Forgets every particle and the emitter's progress, as a fresh start of play needs. 'seed'
		// picks the emitter's random sequence (the scene passes the entity's UUID, so emitters differ).
		void Reset(ParticleEmitterComponent& emitter, uint64_t seed);

		// Picks the emitter's random sequence from 'seed' and leaves everything else as it is.
		void Seed(ParticleEmitterComponent& emitter, uint64_t seed);

		// Starts a cycle (sending its Burst), whether or not it was playing.
		void Play(ParticleEmitterComponent& emitter);
		// Stops sending new particles. With 'clear', the live ones go too; otherwise they live out their lives.
		void Stop(ParticleEmitterComponent& emitter, bool clear);
		// Sends 'count' particles at the next update, playing or not.
		void Emit(ParticleEmitterComponent& emitter, uint32_t count);
		// Sends 'count' particles now from 'transform' (its shape placed there) instead of from the emitter's
		// entity: debris where voxels were dug. Only for a WorldSpace emitter; MaxParticles still holds.
		void SpawnAt(ParticleEmitterComponent& emitter, const glm::mat4& transform, uint32_t count);

		// Ages and moves the live particles by 'seconds', removes the ones that died and sends new
		// ones. 'transform' is the emitter's world transform; 'gravity' the scene's (m/s²).
		void Update(ParticleEmitterComponent& emitter, const glm::mat4& transform, const glm::vec3& gravity, float seconds);

		// An emitter that SimulateOnGpu as its next GPU step needs it: where it is, the step's time and
		// particles to send (from Update), and every setting of how they move and look.
		ShaderInterop::GpuParticleData GetGpuData(const ParticleEmitterComponent& emitter, const glm::mat4& transform, const glm::vec3& gravity);

		// A particle's size (meters) and color (with Intensity applied to RGB) at its age, from the
		// curve and gradient when they have keys.
		float GetSize(const ParticleEmitterComponent& emitter, const Particle& particle);
		glm::vec4 GetColor(const ParticleEmitterComponent& emitter, const Particle& particle);
		// The part of the texture a particle shows now (its flipbook frame): u0, v0, u1, v1.
		glm::vec4 GetFrameRect(const ParticleEmitterComponent& emitter, const Particle& particle);

		// A curve or gradient at 't' (0-1), straight between keys and level past the ends. Keys are in
		// time order (Clamp sorts them); no keys gives 'fallback'.
		float EvaluateCurve(const std::vector<ParticleCurveKey>& keys, float t, float fallback);
		glm::vec4 EvaluateGradient(const std::vector<ParticleColorKey>& keys, float t, const glm::vec4& fallback);

	}

}
