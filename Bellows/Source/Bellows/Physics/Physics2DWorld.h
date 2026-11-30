#pragma once

#include "Bellows/Core/Base.h"
#include "Bellows/Core/UUID.h"
#include "Bellows/Physics/PhysicsWorld.h"

#include <glm/glm.hpp>

#include <vector>

namespace Bellows {

	class Scene;
	class Entity;

	// 2D rigid-body simulation for one running scene, backed by Box2D. Bodies come from RigidBody2D plus
	// 2D collider components when play starts or when they appear later. A TileMap whose tiles collide
	// is a body too (static, unless it has a RigidBody2D): its solid and platform tiles are its shapes,
	// rebuilt when they change. One-way shapes (a OneWay body's colliders, Platform tiles) hold bodies up
	// from above only. A body moves its entity on X and Y and turns it around Z; the entity's Z, its
	// other rotation and its scale stay as they are.
	// Contact and trigger events use the 3D world's ContactEvent, so scripts hear them the same way.
	class Physics2DWorld
	{
	public:
		explicit Physics2DWorld(Scene& scene);
		~Physics2DWorld();

		Physics2DWorld(const Physics2DWorld&) = delete;
		Physics2DWorld& operator=(const Physics2DWorld&) = delete;

		// Creates bodies for active entities that don't have one yet, and takes out the bodies of
		// entities turned off (they come back afresh, at rest, when turned on again).
		void SyncBodies();
		void DestroyBody(Entity entity);

		// Moves kinematic and static bodies to where scripts put their entities, steps the simulation,
		// and writes moving dynamic bodies back to their entities.
		void Step(float timestep);

		// Interpolation, as PhysicsWorld's: before the frame's steps, moving bodies go back to physics'
		// own pose; after them, they're shown 'alpha' (0 to 1) of the way from their previous step to their last.
		void RestoreSimulatedPoses();
		void InterpolatePoses(float alpha);

		// Collision and trigger enter and exit events from the last Step, one per entity pair.
		const std::vector<ContactEvent>& GetContactEvents() const { return m_ContactEvents; }

		// The nearest collider along the ray (triggers too), other than 'ignore''s. The hit's Z is 0.
		bool Raycast(const glm::vec2& origin, const glm::vec2& direction, float maxDistance, RaycastHit& outHit, UUID ignore = 0) const;

		void SetGravity(const glm::vec2& gravity);
		glm::vec2 GetGravity() const;

		// Body control (no-ops for entities without a body). Angles are in radians.
		void AddForce(Entity entity, const glm::vec2& force);
		void AddImpulse(Entity entity, const glm::vec2& impulse);
		void AddTorque(Entity entity, float torque);
		void SetLinearVelocity(Entity entity, const glm::vec2& velocity);
		glm::vec2 GetLinearVelocity(Entity entity) const;
		void SetAngularVelocity(Entity entity, float radiansPerSecond);
		float GetAngularVelocity(Entity entity) const;
		// Puts the body where its entity is now (with no interpolation across the jump).
		void TeleportToEntity(Entity entity);
		// Applies the RigidBody2D's friction, restitution, damping, gravity scale and one-way setting to the
		// live body. (Type, mass, the trigger setting, fixed rotation and colliders take effect when it's created.)
		void ApplyBodySettings(Entity entity);
		// The body passes through one-way platforms (both ways) for 'seconds': a platformer's "drop down".
		// 0 or less ends it now.
		void DropThrough(Entity entity, float seconds);
		bool IsDroppingThrough(Entity entity) const;
		bool HasBody(Entity entity) const;
		uint32_t GetBodyCount() const;
	private:
		void CreateBody(Entity entity);
		// A TileMap's solid tiles as boxes on its body (merged into few rectangles).
		bool TileShapesOutdated(Entity entity);
		void BuildTileShapes(Entity entity);
		void RebuildTileShapes(Entity entity);
		// Touching shape pairs between two bodies now.
		int CountTouches(UUID first, UUID second, bool trigger) const;
	private:
		struct Box2DState;
		Scope<Box2DState> m_Box2D;
		Scene& m_Scene;
		std::vector<ContactEvent> m_ContactEvents;
	};

}
