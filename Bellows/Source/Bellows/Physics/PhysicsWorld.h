#pragma once

#include "Bellows/Animation/Ragdoll.h"
#include "Bellows/Core/Base.h"
#include "Bellows/Core/UUID.h"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <vector>

namespace Bellows {

	class Scene;
	class Entity;

	enum class ContactEventType : uint8_t
	{
		CollisionEnter = 0,
		CollisionExit,
		TriggerEnter,
		TriggerExit,
	};

	struct ContactEvent
	{
		ContactEventType Type = ContactEventType::CollisionEnter;
		UUID EntityA = 0;
		UUID EntityB = 0;
	};

	struct RaycastHit
	{
		UUID Entity = 0;
		glm::vec3 Point { 0.0f };
		glm::vec3 Normal { 0.0f };
		float Distance = 0.0f;
	};

	// A shape for a cast or an overlap query: a sphere, a box (half extents, turned by Rotation) or an
	// upright capsule (its middle at the query point, HalfHeight being the straight part's half).
	struct QueryShape
	{
		enum class Kind { Sphere, Box, Capsule };
		Kind Type = Kind::Sphere;
		float Radius = 0.5f;
		glm::vec3 HalfExtents { 0.5f };
		float HalfHeight = 0.5f;
		glm::quat Rotation { 1.0f, 0.0f, 0.0f, 0.0f };
	};

	// A debris chunk to make a body for: a box of 'HalfExtents' around 'Position', in the world.
	struct DebrisChunk
	{
		glm::vec3 HalfExtents { 0.5f };
		glm::vec3 Position { 0.0f };
		glm::quat Rotation { 1.0f, 0.0f, 0.0f, 0.0f };
		glm::vec3 Velocity { 0.0f };
		glm::vec3 AngularVelocity { 0.0f };	// Radians per second about each world axis
		float Friction = 0.5f;
		float Bounce = 0.3f;
	};

	// Where a debris chunk's body is shown (between its last two steps) and how it moves.
	struct DebrisState
	{
		glm::vec3 Position { 0.0f };
		glm::quat Rotation { 1.0f, 0.0f, 0.0f, 0.0f };
		glm::vec3 Velocity { 0.0f };
		glm::vec3 AngularVelocity { 0.0f };
		bool Asleep = false;
	};

	// A debris chunk's body starting to touch something, as it came in.
	struct DebrisImpact
	{
		uint64_t Body = 0;
		glm::vec3 Point { 0.0f };
		glm::vec3 Normal { 0.0f, 1.0f, 0.0f };	// Facing back toward the chunk
		float Speed = 0.0f;						// m/s toward what it hit
	};

	// One body of a ragdoll, and how it joins the part above it; all in the world.
	struct RagdollPart
	{
		glm::vec3 Center { 0.0f };
		glm::quat Rotation { 1.0f, 0.0f, 0.0f, 0.0f };	// A capsule runs along its local Y
		float Radius = 0.1f;
		float HalfHeight = 0.0f;			// Of a capsule's straight part; 0: a sphere
		float Mass = 1.0f;
		int Parent = -1;					// The part it joins; -1: none
		RagdollJoint Joint = RagdollJoint::Ball;
		glm::vec3 Anchor { 0.0f };			// Where it joins its parent
		// Ball: the twist axis and a direction square to it, as the parent holds them at rest and as this
		// part has them now; the part may swing SwingLimit degrees from the parent's and twist TwistLimit.
		glm::vec3 RestTwistAxis { 0.0f, 1.0f, 0.0f }, RestPlaneAxis { 1.0f, 0.0f, 0.0f };
		glm::vec3 TwistAxis { 0.0f, 1.0f, 0.0f }, PlaneAxis { 1.0f, 0.0f, 0.0f };
		// Hinges: the axis, the parent's direction and this part's, both square to the axis; the angle
		// between them is how far it's bent, MinAngle to MaxAngle.
		glm::vec3 HingeAxis { 1.0f, 0.0f, 0.0f }, ParentNormal { 0.0f, 1.0f, 0.0f }, Normal { 0.0f, 1.0f, 0.0f };
		float SwingLimit = 45.0f, TwistLimit = 20.0f, MinAngle = -5.0f, MaxAngle = 140.0f;
		glm::vec3 Velocity { 0.0f };
		glm::vec3 AngularVelocity { 0.0f };
	};

	struct RagdollMaterial
	{
		float Friction = 0.6f;
		float LinearDamping = 0.05f;
		float AngularDamping = 0.4f;
		bool CollideWithOwnBody = false;
	};

	struct RagdollPose
	{
		glm::vec3 Position { 0.0f };
		glm::quat Rotation { 1.0f, 0.0f, 0.0f, 0.0f };
	};

	// Rigid-body simulation for one running scene, backed by Jolt Physics.
	// Bodies are created from RigidBody + collider components when play starts or when they appear later.
	class PhysicsWorld
	{
	public:
		explicit PhysicsWorld(Scene& scene);
		~PhysicsWorld();

		PhysicsWorld(const PhysicsWorld&) = delete;
		PhysicsWorld& operator=(const PhysicsWorld&) = delete;

		// Creates bodies for entities that do not have one yet, then the joints (JointComponent) whose
		// bodies are there, and drops joints whose entity lost its JointComponent or was turned off.
		void SyncBodies();
		void DestroyBody(Entity entity);

		// Pushes kinematic/static transforms to Jolt, steps the simulation and writes dynamic transforms back.
		void Step(float timestep);

		// Interpolation (Scene::OnUpdateRuntime, when the scene's PhysicsInterpolation is on). Physics steps
		// at a fixed rate, so between steps a moving body is shown where it is that far between its last two
		// steps, which keeps motion smooth at any frame rate. Before the frame's steps, RestoreSimulatedPoses
		// puts each such body back where physics has it, so fixed updates and contacts see the real pose;
		// after them, InterpolatePoses shows it 'alpha' (0 to 1) of the way from its previous step to its last.
		void RestoreSimulatedPoses();
		void InterpolatePoses(float alpha);

		// Contact events collected during the last Step (in order).
		const std::vector<ContactEvent>& GetContactEvents() const { return m_ContactEvents; }

		// The nearest body along the ray, other than 'ignore''s (a beam leaving its own entity's collider).
		bool Raycast(const glm::vec3& origin, const glm::vec3& direction, float maxDistance, RaycastHit& outHit, UUID ignore = 0) const;
		// The same, hitting only the ground a navmesh is baked from: static bodies that aren't triggers,
		// other than 'ignore''s.
		bool RaycastStatic(const glm::vec3& origin, const glm::vec3& direction, float maxDistance, RaycastHit& outHit, UUID ignore = 0) const;
		// Sweeps 'shape' from 'origin' along 'direction' for up to 'maxDistance' meters; the first thing it
		// meets, other than 'ignore''s bodies (a character's or a ragdoll's included). Its Point is where it
		// touched, its Normal faces back toward the sweep and its Distance is how far the shape went: 0 when
		// it starts already touching. Triggers are passed through unless 'triggers'.
		bool ShapeCast(const QueryShape& shape, const glm::vec3& origin, const glm::vec3& direction, float maxDistance, RaycastHit& outHit,
			UUID ignore = 0, bool triggers = false) const;
		// Every entity with a body overlapping 'shape' placed at 'center', nearest first, once each, other
		// than 'ignore'. Triggers count only with 'triggers'.
		std::vector<UUID> Overlap(const QueryShape& shape, const glm::vec3& center, UUID ignore = 0, bool triggers = false) const;

		void SetGravity(const glm::vec3& gravity);
		glm::vec3 GetGravity() const;

		// Body control (no-ops for entities without a body)
		void AddForce(Entity entity, const glm::vec3& force);
		void AddImpulse(Entity entity, const glm::vec3& impulse);
		void AddTorque(Entity entity, const glm::vec3& torque);
		void SetLinearVelocity(Entity entity, const glm::vec3& velocity);
		glm::vec3 GetLinearVelocity(Entity entity) const;
		void SetAngularVelocity(Entity entity, const glm::vec3& velocity);
		glm::vec3 GetAngularVelocity(Entity entity) const;
		// Teleports the body, or the character controller, to the entity's current world transform (with no
		// interpolation across the jump).
		void TeleportToEntity(Entity entity);
		// Applies the RigidBody's friction, restitution, damping and gravity scale to the live body.
		// (Type, mass, locks and colliders take effect when the body is created.)
		void ApplyBodySettings(Entity entity);
		bool HasBody(Entity entity) const;

		// Joints. A joint is made from where its bodies are when it's made; ApplyJointSettings makes the
		// entity's joint again from its JointComponent (a script changed it), from where they are now,
		// except that a motor's target or a joint's limits change in place.
		void ApplyJointSettings(Entity entity);
		bool HasJoint(Entity entity) const;
		// A hinge's angle in degrees, or a slider's position in meters, from where it started; 0 for others.
		float GetJointAngle(Entity entity) const;
		float GetJointPosition(Entity entity) const;
		uint32_t GetJointCount() const;

		// Ragdolls: bodies with no entity of their own, joined part to part, that belong to an entity.
		// They collide with the world but not with the parts they join (nor the entity's own body, unless
		// asked), raycasts report the entity, and they send no collision events.
		bool CreateRagdoll(Entity entity, const std::vector<RagdollPart>& parts, const RagdollMaterial& material);
		void DestroyRagdoll(Entity entity);
		bool HasRagdoll(Entity entity) const;
		std::vector<UUID> GetRagdollOwners() const;
		// Where the parts are shown: between their last two steps when interpolating.
		bool GetRagdollPoses(Entity entity, std::vector<RagdollPose>& outPoses) const;
		// Pushes one part, or with 'part' -1 every part by its mass (the whole body).
		void AddRagdollImpulse(Entity entity, int part, const glm::vec3& impulse);

		// Debris chunks (a mesh emitter with Full collision): box bodies with no entity of their own, belonging
		// to the emitter's entity. They collide with the world and with each other, push dynamic bodies, send
		// no collision events, and raycasts report the emitter. A body is named by a nonzero number.
		uint64_t AddDebrisBody(UUID owner, const DebrisChunk& chunk);
		bool GetDebrisBody(uint64_t body, DebrisState& outState) const;
		// Removes the owner's bodies that aren't in 'keep' (all of them with an empty 'keep').
		void KeepDebrisBodies(UUID owner, const std::vector<uint64_t>& keep);
		std::vector<UUID> GetDebrisOwners() const;
		uint32_t GetDebrisBodyCount() const;
		// The debris bodies' first touches since the last call, the hardest for each body.
		std::vector<DebrisImpact> TakeDebrisImpacts();

		// Character controllers (CharacterControllerComponent): capsules physics moves without letting them
		// turn, each with a kinematic body inside so raycasts hit it, triggers notice it and dynamic bodies
		// bump into it. Made by SyncBodies; each Step moves them first, by the velocity scripts set plus
		// gravity, and sends a collision event when one starts or stops touching something. A change to a
		// controller's settings takes effect at the next step.
		bool HasCharacter(Entity entity) const;
		uint32_t GetCharacterCount() const;

		uint32_t GetBodyCount() const;

		// Jolt global state (allocator, factory, type registry); reference counted.
		static void InitializeGlobals();
		static void ShutdownGlobals();
	private:
		bool CastRay(const glm::vec3& origin, const glm::vec3& direction, float maxDistance, bool staticOnly, UUID ignore, RaycastHit& outHit) const;
		// A static height-field body for each active Terrain with Collision on, rebuilt when its data, size
		// or transform changes and dropped when it goes. Called by SyncBodies.
		void SyncTerrains();
		// A static body per Voxel Terrain chunk with a surface, built again when its chunk mesh is.
		void SyncVoxelTerrains();
		void DestroyTerrainBody(UUID owner);
		// A static mesh body for each active Path Mesh with Collider on, rebuilt when its mesh is built
		// again or its transform changes, and dropped when it goes. Called by SyncBodies.
		// Builds the shape of a body with a mesh collider again when its mesh changed (another mesh, or a
		// script's mesh with new points), keeping the body.
		void SyncMeshColliders();
		void SyncPathMeshes();
		void DestroyPathMeshBody(UUID owner);
		void CreateBody(Entity entity);
		void CreateCharacter(Entity entity);
		void DestroyCharacter(UUID owner);
		// Moves every character for one step, before the bodies' step; their contact changes go to 'outEvents'.
		void StepCharacters(float timestep, std::vector<ContactEvent>& outEvents);
		void SyncJoints();
		void CreateJoint(Entity entity);
		void DestroyJoint(UUID owner);
		// Breaks joints whose force or torque in the last step went over their limits.
		void BreakOverloadedJoints(float timestep);
	private:
		struct JoltState;
		Scope<JoltState> m_Jolt;
		Scene& m_Scene;
		std::vector<ContactEvent> m_ContactEvents;
		float m_InterpolationAlpha = 1.0f;		// How far between its last two steps a ragdoll is shown
	};

}
