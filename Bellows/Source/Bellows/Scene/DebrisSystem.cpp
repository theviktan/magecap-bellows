#include "bwpch.h"
#include "Bellows/Scene/DebrisSystem.h"

#include "Bellows/Renderer/Mesh.h"
#include "Bellows/Scene/ParticleSystem.h"

#include <glm/gtc/constants.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtx/quaternion.hpp>

namespace Bellows::DebrisSystem {

	namespace {

		// Before its model loads, a chunk is a 1-meter cube around its origin.
		const glm::vec3 c_DefaultHalfSize { 0.5f };
		// The smallest ball a chunk is swept as, so a model with no thickness still collides.
		constexpr float c_MinRadius = 0.005f;
		// How far off a surface a chunk is put after a hit, so the next sweep doesn't start inside it.
		constexpr float c_Skin = 0.001f;
		// Sweeps per chunk per step: a hit, then sliding on, then perhaps into a corner.
		constexpr int c_MaxLegs = 3;
		// The longest step dust takes at once, as particles' (a long hitch doesn't fling it away).
		constexpr float c_MaxStep = 0.25f;

		// The emitter's own random number, 0 to 1 (xorshift32, as its particles use).
		float Random01(ParticleEmitterComponent& emitter)
		{
			uint32_t x = emitter.RuntimeRandom != 0 ? emitter.RuntimeRandom : 0x9E3779B9u;
			x ^= x << 13;
			x ^= x >> 17;
			x ^= x << 5;
			emitter.RuntimeRandom = x;
			return static_cast<float>(x >> 8) * (1.0f / 16777216.0f);
		}

		// Any unit vector square to 'normal'.
		glm::vec3 Perpendicular(const glm::vec3& normal)
		{
			const glm::vec3 other = std::abs(normal.y) < 0.9f ? glm::vec3(0.0f, 1.0f, 0.0f) : glm::vec3(1.0f, 0.0f, 0.0f);
			return glm::normalize(glm::cross(normal, other));
		}

	}

	void SetShapes(ParticleEmitterComponent& emitter, const std::vector<Ref<Mesh>>& meshes)
	{
		emitter.RuntimeChunkCenters.clear();
		emitter.RuntimeChunkHalfSizes.clear();
		emitter.RuntimePartHidden.clear();
		if (emitter.MeshParts)
		{
			const Ref<Mesh> model = meshes.empty() ? nullptr : meshes.front();
			if (!model)
				return;
			const std::vector<Submesh>& submeshes = model->GetSubmeshes();
			std::vector<std::string> names;
			names.reserve(submeshes.size());
			for (size_t i = 0; i < submeshes.size(); i++)
				names.push_back(model->GetPartName(i));
			// A particle's part is a 16-bit number.
			const std::vector<std::string> parts = model->GetPartNames();
			const size_t count = std::min<size_t>(parts.size(), std::numeric_limits<uint16_t>::max());
			for (size_t part = 0; part < count; part++)
			{
				AABB bounds;
				std::vector<uint8_t> hidden(submeshes.size(), 1);
				for (size_t i = 0; i < submeshes.size(); i++)
				{
					if (names[i] != parts[part])
						continue;
					hidden[i] = 0;
					bounds.Expand(submeshes[i].BoundingBox.Transformed(submeshes[i].Transform));
				}
				emitter.RuntimeChunkCenters.push_back(bounds.IsValid() ? bounds.GetCenter() : glm::vec3(0.0f));
				emitter.RuntimeChunkHalfSizes.push_back(bounds.IsValid() ? bounds.GetExtents() : c_DefaultHalfSize);
				emitter.RuntimePartHidden.push_back(std::move(hidden));
			}
			return;
		}

		for (size_t i = 0; i < emitter.Meshes.size(); i++)
		{
			const Ref<Mesh> model = i < meshes.size() ? meshes[i] : nullptr;
			const bool known = model && model->GetBoundingBox().IsValid();
			emitter.RuntimeChunkCenters.push_back(known ? model->GetBoundingBox().GetCenter() : glm::vec3(0.0f));
			emitter.RuntimeChunkHalfSizes.push_back(known ? model->GetBoundingBox().GetExtents() : c_DefaultHalfSize);
		}
	}

	glm::vec3 GetChunkCenter(const ParticleEmitterComponent& emitter, const Particle& particle)
	{
		return particle.Mesh < emitter.RuntimeChunkCenters.size() ? emitter.RuntimeChunkCenters[particle.Mesh] : glm::vec3(0.0f);
	}

	glm::vec3 GetChunkHalfSize(const ParticleEmitterComponent& emitter, const Particle& particle)
	{
		return particle.Mesh < emitter.RuntimeChunkHalfSizes.size() ? emitter.RuntimeChunkHalfSizes[particle.Mesh] : c_DefaultHalfSize;
	}

	glm::mat4 GetChunkTransform(const ParticleEmitterComponent& emitter, const Particle& particle, const glm::mat4& toWorld)
	{
		const float size = ParticleSystem::GetSize(emitter, particle);
		glm::mat4 transform = glm::translate(glm::mat4(1.0f), particle.Position) * glm::mat4_cast(particle.Orientation);
		transform = glm::scale(transform, glm::vec3(size));
		transform = glm::translate(transform, -GetChunkCenter(emitter, particle));
		return emitter.WorldSpace ? transform : toWorld * transform;
	}

	float GetRestHeight(const ParticleEmitterComponent& emitter, const Particle& particle, const glm::vec3& normal)
	{
		// Half the turned box's depth along the normal.
		const glm::mat3 turn = glm::mat3_cast(particle.Orientation);
		const glm::vec3 half = GetChunkHalfSize(emitter, particle) * ParticleSystem::GetSize(emitter, particle);
		float height = 0.0f;
		for (int axis = 0; axis < 3; axis++)
			height += std::abs(glm::dot(turn[axis], normal)) * half[axis];
		return height;
	}

	glm::quat LieFlat(const glm::quat& orientation, const glm::vec3& normal)
	{
		// The box side facing most nearly along the normal goes flat against the surface.
		const glm::mat3 turn = glm::mat3_cast(orientation);
		int best = 0;
		for (int axis = 1; axis < 3; axis++)
			if (std::abs(glm::dot(turn[axis], normal)) > std::abs(glm::dot(turn[best], normal)))
				best = axis;
		const glm::vec3 side = turn[best] * (glm::dot(turn[best], normal) < 0.0f ? -1.0f : 1.0f);
		return glm::normalize(glm::rotation(side, normal) * orientation);
	}

	void Collide(ParticleEmitterComponent& emitter, const SweepFunction& sweep, float seconds, std::vector<Landing>& outLandings)
	{
		if (emitter.Look != ParticleLook::Mesh || emitter.Collision != ParticleCollision::Light || !emitter.WorldSpace || !sweep)
			return;
		seconds = std::isfinite(seconds) ? std::clamp(seconds, 0.0f, c_MaxStep) : 0.0f;
		const float settle = 1.0f - std::exp(-c_SettleRate * seconds);
		for (Particle& particle : emitter.RuntimeParticles)
		{
			if (particle.Body != 0)
				continue;
			if (particle.Resting)
			{
				// Tipping over onto its side, staying on the surface as it turns.
				if (glm::abs(glm::dot(particle.Orientation, particle.RestOrientation)) < 0.99999f)
					particle.Orientation = glm::normalize(glm::slerp(particle.Orientation, particle.RestOrientation, settle));
				else
					particle.Orientation = particle.RestOrientation;
				particle.Position = particle.RestPoint + particle.RestNormal * (GetRestHeight(emitter, particle, particle.RestNormal) + c_Skin);
				continue;
			}
			// A chunk is swept as the ball inside its box (its thinnest half), so it never stops short
			// of what it hits; resting puts it the right height off the surface.
			const glm::vec3 half = GetChunkHalfSize(emitter, particle) * ParticleSystem::GetSize(emitter, particle);
			const float radius = std::max(std::min({ half.x, half.y, half.z }), c_MinRadius);
			// The step's move, swept in up to three legs: after a hit, what's left of it carries on along
			// the surface (sliding), slowed as the chunk was.
			glm::vec3 from = particle.PreviousPosition;
			glm::vec3 move = particle.Position - from;
			for (int leg = 0; leg < c_MaxLegs; leg++)
			{
				const float distance = glm::length(move);
				if (distance < 1e-6f)
				{
					particle.Position = from;
					break;
				}
				const glm::vec3 direction = move / distance;
				glm::vec3 point(0.0f);
				glm::vec3 normal(0.0f);
				float travelled = 0.0f;
				if (!sweep(from, direction, distance, radius, point, normal, travelled) || !std::isfinite(travelled))
				{
					particle.Position = from + move;
					break;
				}
				const float normalLength = glm::length(normal);
				if (!(normalLength > 1e-6f))
				{
					particle.Position = from + move;
					break;
				}
				normal /= normalLength;
				travelled = std::clamp(travelled, 0.0f, distance);
				from += direction * travelled + normal * c_Skin;
				particle.Position = from;

				const float into = -glm::dot(particle.Velocity, normal);
				float keep = 1.0f;
				if (into > 0.0f)
				{
					const glm::vec3 along = particle.Velocity + normal * into;
					// The push that stops it also rubs against the surface, taking away up to Friction times
					// that push from its sliding speed (Coulomb friction, as an impulse).
					const float alongSpeed = glm::length(along);
					const float rub = emitter.Friction * into * (1.0f + emitter.Bounce);
					keep = alongSpeed > 1e-6f ? std::max(alongSpeed - rub, 0.0f) / alongSpeed : 0.0f;
					particle.Velocity = along * keep + normal * (into * emitter.Bounce);
					particle.AngularVelocity *= 0.5f + 0.5f * keep;
					if (!particle.Landed && into >= emitter.MinImpactSpeed)
					{
						particle.Landed = true;
						outLandings.push_back({ point, normal, into });
					}
				}
				if (normal.y >= c_GroundSlope && glm::length(particle.Velocity) < c_RestSpeed)
				{
					particle.Resting = true;
					particle.Velocity = glm::vec3(0.0f);
					particle.AngularVelocity = glm::vec3(0.0f);
					particle.RestPoint = point;
					particle.RestNormal = normal;
					particle.RestOrientation = LieFlat(particle.Orientation, normal);
					particle.Position = point + normal * (GetRestHeight(emitter, particle, normal) + c_Skin);
					break;
				}
				// What's left of the move, without the part into the surface.
				move = direction * (distance - travelled);
				move -= normal * std::min(glm::dot(move, normal), 0.0f);
				move *= keep;
			}
		}
	}

	void AddDust(ParticleEmitterComponent& emitter, const Landing& landing)
	{
		if (!emitter.Dust || emitter.DustSize <= 0.0f)
			return;
		const glm::vec3 normal = glm::length(landing.Normal) > 1e-6f ? glm::normalize(landing.Normal) : glm::vec3(0.0f, 1.0f, 0.0f);
		const glm::vec3 side = Perpendicular(normal);
		const glm::vec3 other = glm::cross(normal, side);
		// Harder landings throw the dust out faster, up to about twice as fast.
		const float spread = emitter.DustSize * (0.6f + 0.6f * std::min(landing.Speed / 10.0f, 1.0f));
		// The dust kept at once is bounded like the particles are.
		const size_t limit = static_cast<size_t>(emitter.MaxParticles) * ParticleEmitterComponent::DustPerLanding;
		for (uint32_t i = 0; i < ParticleEmitterComponent::DustPerLanding && emitter.RuntimeDust.size() < limit; i++)
		{
			const float angle = (static_cast<float>(i) + Random01(emitter)) * glm::two_pi<float>() / ParticleEmitterComponent::DustPerLanding;
			const glm::vec3 out = side * std::cos(angle) + other * std::sin(angle);
			Particle dust;
			dust.Position = landing.Position + normal * (emitter.DustSize * 0.15f);
			dust.PreviousPosition = dust.Position;
			dust.Velocity = out * (spread * (0.6f + 0.8f * Random01(emitter))) + normal * (spread * 0.35f);
			dust.Lifetime = ParticleEmitterComponent::DustLifetime * (0.75f + 0.5f * Random01(emitter));
			dust.Rotation = Random01(emitter) * glm::two_pi<float>();
			dust.Spin = (Random01(emitter) - 0.5f) * 1.5f;
			dust.Random = Random01(emitter);
			emitter.RuntimeDust.push_back(dust);
		}
	}

	void UpdateDust(ParticleEmitterComponent& emitter, float seconds)
	{
		seconds = std::isfinite(seconds) ? std::clamp(seconds, 0.0f, c_MaxStep) : 0.0f;
		// Dust slows quickly in the air and drifts up a little as it spreads.
		const float keep = std::exp(-4.0f * seconds);
		std::erase_if(emitter.RuntimeDust, [&](Particle& dust)
		{
			dust.Age += seconds;
			if (dust.Age >= dust.Lifetime)
				return true;
			dust.Velocity = dust.Velocity * keep + glm::vec3(0.0f, 0.25f, 0.0f) * seconds;
			dust.Position += dust.Velocity * seconds;
			dust.Rotation = std::fmod(dust.Rotation + dust.Spin * seconds, glm::two_pi<float>());
			return false;
		});
	}

	float GetDustSize(const ParticleEmitterComponent& emitter, const Particle& dust)
	{
		const float t = dust.Lifetime > 0.0f ? std::clamp(dust.Age / dust.Lifetime, 0.0f, 1.0f) : 1.0f;
		// Grows fast, then slows (ease out), to DustSize.
		const float grow = 1.0f - (1.0f - t) * (1.0f - t);
		return emitter.DustSize * (0.35f + 0.65f * grow) * (0.85f + 0.3f * dust.Random);
	}

	glm::vec4 GetDustColor(const ParticleEmitterComponent& emitter, const Particle& dust)
	{
		const float t = dust.Lifetime > 0.0f ? std::clamp(dust.Age / dust.Lifetime, 0.0f, 1.0f) : 1.0f;
		// Fades in over the first tenth of its life and out over the rest.
		const float fadeIn = std::min(t / 0.1f, 1.0f);
		const float fadeOut = (1.0f - t) * (1.0f - t);
		glm::vec4 color = emitter.DustColor;
		color.a *= fadeIn * fadeOut;
		return color;
	}

	float NextLandingPitch(ParticleEmitterComponent& emitter)
	{
		return 1.0f + emitter.LandingPitchVariation * (Random01(emitter) * 2.0f - 1.0f);
	}

}
