#include "bwpch.h"
#include "Bellows/Physics/Physics2DWorld.h"

#include "Bellows/Math/Math.h"
#include "Bellows/Scene/Entity.h"
#include "Bellows/Scene/Scene.h"

#include <box2d/box2d.h>

#include <glm/gtc/quaternion.hpp>

#include <map>

namespace Bellows {

	namespace {

		// Box2D's recommended number of sub-steps per step: stiff stacks and joints without many iterations.
		constexpr int c_SubSteps = 4;

		// An entity's place in the 2D world: its world X and Y, and how far it's turned around Z.
		struct Pose
		{
			glm::vec2 Position { 0.0f };
			float Angle = 0.0f;
			bool operator==(const Pose&) const = default;
		};

		// The turn around Z of a rotation: where it takes the X axis, seen from the front.
		float AngleAroundZ(const glm::quat& rotation)
		{
			const glm::vec3 axis = rotation * glm::vec3(1.0f, 0.0f, 0.0f);
			return std::atan2(axis.y, axis.x);
		}

		bool ReadPose(Scene& scene, Entity entity, Pose& outPose)
		{
			glm::vec3 translation(0.0f), scale(1.0f);
			glm::quat rotation(1.0f, 0.0f, 0.0f, 0.0f);
			if (!Math::DecomposeTransform(scene.GetWorldTransform(entity), translation, rotation, scale))
				return false;
			outPose = { glm::vec2(translation), AngleAroundZ(rotation) };
			return true;
		}

		// Moves the entity to 'pose' on X and Y and turns it around Z by the difference, keeping its Z,
		// any other rotation it has, and its scale.
		void WritePose(Scene& scene, Entity entity, const Pose& pose)
		{
			glm::vec3 translation(0.0f), scale(1.0f);
			glm::quat rotation(1.0f, 0.0f, 0.0f, 0.0f);
			if (!Math::DecomposeTransform(scene.GetWorldTransform(entity), translation, rotation, scale))
				return;
			const float turn = pose.Angle - AngleAroundZ(rotation);
			const glm::quat turned = glm::angleAxis(turn, glm::vec3(0.0f, 0.0f, 1.0f)) * rotation;
			scene.SetWorldTransform(entity, Math::ComposeTransform(glm::vec3(pose.Position, translation.z), turned, scale));
		}

		b2Vec2 ToBox2D(const glm::vec2& v) { return b2Vec2 { v.x, v.y }; }
		glm::vec2 FromBox2D(const b2Vec2& v) { return glm::vec2(v.x, v.y); }

		std::pair<uint64_t, uint64_t> PairKey(UUID a, UUID b)
		{
			const uint64_t first = static_cast<uint64_t>(a), second = static_cast<uint64_t>(b);
			return first < second ? std::pair(first, second) : std::pair(second, first);
		}

		struct RayContext
		{
			b2BodyId Ignore = b2_nullBodyId;
			bool Hit = false;
			b2ShapeId Shape = b2_nullShapeId;
			b2Vec2 Point { 0.0f, 0.0f };
			b2Vec2 Normal { 0.0f, 0.0f };
			float Fraction = 1.0f;
		};

		float RayCallback(b2ShapeId shape, b2Pos point, b2Vec2 normal, float fraction, void* context)
		{
			RayContext& ray = *static_cast<RayContext*>(context);
			const b2BodyId body = b2Shape_GetBody(shape);
			if (!B2_IS_NULL(ray.Ignore) && B2_ID_EQUALS(body, ray.Ignore))
				return -1.0f;	// Passes through it
			ray.Hit = true;
			ray.Shape = shape;
			ray.Point = b2ToVec2(point);
			ray.Normal = normal;
			ray.Fraction = fraction;
			return fraction;	// Only nearer hits from here on
		}

	}

	struct Physics2DWorld::Box2DState
	{
		b2WorldId World = b2_nullWorldId;
		std::unordered_map<UUID, b2BodyId> Bodies;
		std::unordered_map<uint64_t, UUID> Owners;		// b2StoreBodyId(body) to its entity
		std::unordered_map<UUID, glm::mat4> LastStaticTransforms;
		// A dynamic body's pose before its last step and after it; while they differ it's moving.
		struct Interpolation
		{
			Pose Previous;
			Pose Current;
			bool Moving() const { return !(Previous == Current); }
		};
		std::unordered_map<UUID, Interpolation> Interpolations;
		// Touching shape pairs per entity pair, so two bodies touching with several shapes (or in several
		// places) enter and exit once.
		struct PairState
		{
			int Count = 0;
			bool IsTrigger = false;
		};
		std::map<std::pair<uint64_t, uint64_t>, PairState> Pairs;

		UUID OwnerOf(b2ShapeId shape) const
		{
			if (!b2Shape_IsValid(shape))
				return UUID(0);
			auto it = Owners.find(b2StoreBodyId(b2Shape_GetBody(shape)));
			return it != Owners.end() ? it->second : UUID(0);
		}
	};

	Physics2DWorld::Physics2DWorld(Scene& scene)
		: m_Scene(scene)
	{
		m_Box2D = CreateScope<Box2DState>();
		b2WorldDef worldDef = b2DefaultWorldDef();
		const glm::vec3 gravity = scene.GetSettings().Gravity;
		worldDef.gravity = b2Vec2 { gravity.x, gravity.y };
		m_Box2D->World = b2CreateWorld(&worldDef);
	}

	Physics2DWorld::~Physics2DWorld()
	{
		// Destroying the world destroys its bodies.
		b2DestroyWorld(m_Box2D->World);
	}

	void Physics2DWorld::SyncBodies()
	{
		std::vector<Entity> pending;
		std::vector<Entity> deactivated;
		// A body whose RigidBody2D was removed (by a script or the Inspector during play) leaves.
		for (const auto& [uuid, body] : m_Box2D->Bodies)
		{
			Entity entity = m_Scene.TryGetEntityByUUID(uuid);
			if (entity && !entity.HasComponent<RigidBody2DComponent>())
				deactivated.push_back(entity);
		}
		for (entt::entity handle : m_Scene.GetAllEntitiesWith<RigidBody2DComponent>())
		{
			Entity entity(handle, &m_Scene);
			if (m_Scene.IsPendingDestroy(entity))
				continue;
			const bool hasBody = m_Box2D->Bodies.contains(entity.GetUUID());
			if (!m_Scene.IsActiveInHierarchy(entity))
			{
				if (hasBody)
					deactivated.push_back(entity);
			}
			else if (!hasBody)
				pending.push_back(entity);
		}
		for (Entity entity : deactivated)
			DestroyBody(entity);
		for (Entity entity : pending)
			CreateBody(entity);
	}

	void Physics2DWorld::CreateBody(Entity entity)
	{
		const RigidBody2DComponent& rigidBody = entity.GetComponent<RigidBody2DComponent>();
		glm::vec3 translation(0.0f), scale(1.0f);
		glm::quat rotation(1.0f, 0.0f, 0.0f, 0.0f);
		if (!Math::DecomposeTransform(m_Scene.GetWorldTransform(entity), translation, rotation, scale))
		{
			BW_CORE_ERROR("Physics 2D: entity '{}' has a degenerate transform; no body created", entity.GetName());
			return;
		}
		const glm::vec2 scale2D = glm::max(glm::abs(glm::vec2(scale)), glm::vec2(1e-4f));

		const auto* box = entity.TryGetComponent<BoxCollider2DComponent>();
		const auto* circle = entity.TryGetComponent<CircleCollider2DComponent>();
		const auto* capsule = entity.TryGetComponent<CapsuleCollider2DComponent>();
		if (!box && !circle && !capsule)
		{
			BW_CORE_WARN("Physics 2D: '{}' has a RigidBody2D but no 2D collider; it will not simulate", entity.GetName());
			return;
		}

		b2BodyDef bodyDef = b2DefaultBodyDef();
		bodyDef.type = rigidBody.Type == RigidBodyType::Static ? b2_staticBody
			: rigidBody.Type == RigidBodyType::Kinematic ? b2_kinematicBody : b2_dynamicBody;
		bodyDef.position = b2Pos { translation.x, translation.y };
		bodyDef.rotation = b2MakeRot(AngleAroundZ(rotation));
		bodyDef.linearDamping = std::max(rigidBody.LinearDamping, 0.0f);
		bodyDef.angularDamping = std::max(rigidBody.AngularDamping, 0.0f);
		bodyDef.gravityScale = rigidBody.GravityScale;
		bodyDef.motionLocks.angularZ = rigidBody.FixedRotation;
		bodyDef.isBullet = rigidBody.ContinuousCollision;
		const b2BodyId body = b2CreateBody(m_Box2D->World, &bodyDef);

		b2ShapeDef shapeDef = b2DefaultShapeDef();
		shapeDef.density = 1.0f;	// Scaled to the body's Mass below
		shapeDef.material.friction = std::max(rigidBody.Friction, 0.0f);
		shapeDef.material.restitution = std::max(rigidBody.Restitution, 0.0f);
		shapeDef.isSensor = rigidBody.IsTrigger;
		// Both shapes of a pair need these for their events.
		shapeDef.enableSensorEvents = true;
		shapeDef.enableContactEvents = true;
		if (box)
		{
			const glm::vec2 halfExtents = glm::max(box->HalfExtents * scale2D, glm::vec2(0.001f));
			const b2Polygon polygon = b2MakeOffsetBox(halfExtents.x, halfExtents.y, ToBox2D(box->Offset * scale2D), b2MakeRot(0.0f));
			b2CreatePolygonShape(body, &shapeDef, &polygon);
		}
		if (circle)
		{
			b2Circle shape;
			shape.center = ToBox2D(circle->Offset * scale2D);
			shape.radius = std::max(circle->Radius * std::max(scale2D.x, scale2D.y), 0.001f);
			b2CreateCircleShape(body, &shapeDef, &shape);
		}
		if (capsule)
		{
			const glm::vec2 center = capsule->Offset * scale2D;
			const float halfHeight = std::max(capsule->HalfHeight * scale2D.y, 0.0f);
			b2Capsule shape;
			shape.center1 = ToBox2D(center - glm::vec2(0.0f, halfHeight));
			shape.center2 = ToBox2D(center + glm::vec2(0.0f, halfHeight));
			shape.radius = std::max(capsule->Radius * scale2D.x, 0.001f);
			b2CreateCapsuleShape(body, &shapeDef, &shape);
		}

		// The shapes' density gives the mass's spread; the body's Mass sets how much there is.
		if (bodyDef.type == b2_dynamicBody)
		{
			b2MassData mass = b2Body_GetMassData(body);
			if (mass.mass > 0.0f)
			{
				const float factor = std::max(rigidBody.Mass, 0.001f) / mass.mass;
				mass.mass *= factor;
				mass.rotationalInertia *= factor;
				b2Body_SetMassData(body, mass);
			}
		}

		m_Box2D->Bodies[entity.GetUUID()] = body;
		m_Box2D->Owners[b2StoreBodyId(body)] = entity.GetUUID();
		if (bodyDef.type == b2_staticBody)
			m_Box2D->LastStaticTransforms[entity.GetUUID()] = m_Scene.GetWorldTransform(entity);
	}

	void Physics2DWorld::DestroyBody(Entity entity)
	{
		auto it = m_Box2D->Bodies.find(entity.GetUUID());
		if (it == m_Box2D->Bodies.end())
			return;
		// Its touches end with it, without exit events (as in 3D).
		const uint64_t id = static_cast<uint64_t>(it->first);
		std::erase_if(m_Box2D->Pairs, [id](const auto& pair) { return pair.first.first == id || pair.first.second == id; });
		m_Box2D->Owners.erase(b2StoreBodyId(it->second));
		b2DestroyBody(it->second);
		m_Box2D->LastStaticTransforms.erase(it->first);
		m_Box2D->Interpolations.erase(it->first);
		m_Box2D->Bodies.erase(it);
	}

	void Physics2DWorld::Step(float timestep)
	{
		// Kinematic and static bodies go where scripts and animations put their entities.
		for (const auto& [uuid, body] : m_Box2D->Bodies)
		{
			Entity entity = m_Scene.TryGetEntityByUUID(uuid);
			const auto* rigidBody = entity ? entity.TryGetComponent<RigidBody2DComponent>() : nullptr;
			if (!rigidBody)
				continue;
			const RigidBodyType type = rigidBody->Type;
			if (type == RigidBodyType::Dynamic)
				continue;
			Pose pose;
			if (!ReadPose(m_Scene, entity, pose))
				continue;
			const b2WorldTransform target { b2Pos { pose.Position.x, pose.Position.y }, b2MakeRot(pose.Angle) };
			if (type == RigidBodyType::Kinematic)
			{
				b2Body_SetTargetTransform(body, target, timestep, true);
			}
			else
			{
				glm::mat4& last = m_Box2D->LastStaticTransforms[uuid];
				const glm::mat4 world = m_Scene.GetWorldTransform(entity);
				if (last != world)
				{
					b2Body_SetTransform(body, target.p, target.q);
					last = world;
				}
			}
		}

		b2World_Step(m_Box2D->World, timestep, c_SubSteps);

		// Moving dynamic bodies move their entities.
		for (const auto& [uuid, body] : m_Box2D->Bodies)
		{
			Entity entity = m_Scene.TryGetEntityByUUID(uuid);
			const auto* rigidBody = entity ? entity.TryGetComponent<RigidBody2DComponent>() : nullptr;
			if (!rigidBody || rigidBody->Type != RigidBodyType::Dynamic || !b2Body_IsAwake(body))
				continue;
			Pose before;
			if (!ReadPose(m_Scene, entity, before))
				continue;
			const b2WorldTransform transform = b2Body_GetTransform(body);
			const Pose pose { glm::vec2(b2ToVec2(transform.p).x, b2ToVec2(transform.p).y), b2Rot_GetAngle(transform.q) };
			WritePose(m_Scene, entity, pose);
			// Before this step it was where the entity stood (physics' own pose: RestoreSimulatedPoses ran).
			auto [interpolation, added] = m_Box2D->Interpolations.try_emplace(uuid);
			interpolation->second.Previous = added ? before : interpolation->second.Current;
			interpolation->second.Current = pose;
		}
		// A body that went to sleep this step stays where it stopped.
		for (auto& [uuid, interpolation] : m_Box2D->Interpolations)
		{
			auto body = m_Box2D->Bodies.find(uuid);
			if (body == m_Box2D->Bodies.end() || !b2Body_IsAwake(body->second))
				interpolation.Previous = interpolation.Current;
		}

		// Shape touches to one enter and exit per entity pair.
		m_ContactEvents.clear();
		auto touch = [&](b2ShapeId a, b2ShapeId b, bool begin, bool trigger)
		{
			const UUID entityA = m_Box2D->OwnerOf(a), entityB = m_Box2D->OwnerOf(b);
			if (!entityA.IsValid() || !entityB.IsValid() || entityA == entityB)
				return;
			const auto key = PairKey(entityA, entityB);
			auto it = m_Box2D->Pairs.find(key);
			if (begin)
			{
				Box2DState::PairState& state = m_Box2D->Pairs[key];
				state.IsTrigger = trigger;
				if (++state.Count == 1)
					m_ContactEvents.push_back({ trigger ? ContactEventType::TriggerEnter : ContactEventType::CollisionEnter, entityA, entityB });
			}
			else if (it != m_Box2D->Pairs.end() && --it->second.Count <= 0)
			{
				m_ContactEvents.push_back({ it->second.IsTrigger ? ContactEventType::TriggerExit : ContactEventType::CollisionExit, entityA, entityB });
				m_Box2D->Pairs.erase(it);
			}
		};
		const b2ContactEvents contacts = b2World_GetContactEvents(m_Box2D->World);
		for (int i = 0; i < contacts.beginCount; i++)
			touch(contacts.beginEvents[i].shapeIdA, contacts.beginEvents[i].shapeIdB, true, false);
		for (int i = 0; i < contacts.endCount; i++)
			touch(contacts.endEvents[i].shapeIdA, contacts.endEvents[i].shapeIdB, false, false);
		const b2SensorEvents sensors = b2World_GetSensorEvents(m_Box2D->World);
		for (int i = 0; i < sensors.beginCount; i++)
			touch(sensors.beginEvents[i].sensorShapeId, sensors.beginEvents[i].visitorShapeId, true, true);
		for (int i = 0; i < sensors.endCount; i++)
			touch(sensors.endEvents[i].sensorShapeId, sensors.endEvents[i].visitorShapeId, false, true);
	}

	void Physics2DWorld::RestoreSimulatedPoses()
	{
		for (auto it = m_Box2D->Interpolations.begin(); it != m_Box2D->Interpolations.end();)
		{
			// A body turned off stays where it was shown; SyncBodies takes it out of the simulation.
			Entity entity = m_Scene.TryGetEntityByUUID(it->first);
			if (!entity || !m_Scene.IsActiveInHierarchy(entity))
			{
				it = m_Box2D->Interpolations.erase(it);
				continue;
			}
			if (it->second.Moving())
				WritePose(m_Scene, entity, it->second.Current);
			++it;
		}
	}

	void Physics2DWorld::InterpolatePoses(float alpha)
	{
		alpha = std::isfinite(alpha) ? std::clamp(alpha, 0.0f, 1.0f) : 1.0f;
		for (const auto& [uuid, interpolation] : m_Box2D->Interpolations)
		{
			if (!interpolation.Moving())
				continue;
			Entity entity = m_Scene.TryGetEntityByUUID(uuid);
			if (!entity)
				continue;
			// The shorter way round, so a body turning past half a turn doesn't spin back the long way.
			const float turn = std::remainder(interpolation.Current.Angle - interpolation.Previous.Angle, glm::two_pi<float>());
			const Pose shown { glm::mix(interpolation.Previous.Position, interpolation.Current.Position, alpha),
				interpolation.Previous.Angle + turn * alpha };
			WritePose(m_Scene, entity, shown);
		}
	}

	bool Physics2DWorld::Raycast(const glm::vec2& origin, const glm::vec2& direction, float maxDistance, RaycastHit& outHit, UUID ignore) const
	{
		const float length = glm::length(direction);
		if (!std::isfinite(length) || length < 1e-6f || !std::isfinite(maxDistance) || maxDistance <= 0.0f
			|| !std::isfinite(origin.x) || !std::isfinite(origin.y))
			return false;
		RayContext ray;
		if (auto it = m_Box2D->Bodies.find(ignore); ignore != 0 && it != m_Box2D->Bodies.end())
			ray.Ignore = it->second;
		const glm::vec2 translation = direction / length * maxDistance;
		b2World_CastRay(m_Box2D->World, b2Pos { origin.x, origin.y }, ToBox2D(translation), b2DefaultQueryFilter(), RayCallback, &ray);
		if (!ray.Hit)
			return false;
		outHit.Entity = m_Box2D->OwnerOf(ray.Shape);
		outHit.Point = glm::vec3(FromBox2D(ray.Point), 0.0f);
		outHit.Normal = glm::vec3(FromBox2D(ray.Normal), 0.0f);
		outHit.Distance = ray.Fraction * maxDistance;
		return true;
	}

	void Physics2DWorld::SetGravity(const glm::vec2& gravity)
	{
		b2World_SetGravity(m_Box2D->World, ToBox2D(gravity));
	}

	glm::vec2 Physics2DWorld::GetGravity() const
	{
		return FromBox2D(b2World_GetGravity(m_Box2D->World));
	}

	void Physics2DWorld::AddForce(Entity entity, const glm::vec2& force)
	{
		if (auto it = m_Box2D->Bodies.find(entity.GetUUID()); it != m_Box2D->Bodies.end())
			b2Body_ApplyForceToCenter(it->second, ToBox2D(force), true);
	}

	void Physics2DWorld::AddImpulse(Entity entity, const glm::vec2& impulse)
	{
		if (auto it = m_Box2D->Bodies.find(entity.GetUUID()); it != m_Box2D->Bodies.end())
			b2Body_ApplyLinearImpulseToCenter(it->second, ToBox2D(impulse), true);
	}

	void Physics2DWorld::AddTorque(Entity entity, float torque)
	{
		if (auto it = m_Box2D->Bodies.find(entity.GetUUID()); it != m_Box2D->Bodies.end())
			b2Body_ApplyTorque(it->second, torque, true);
	}

	void Physics2DWorld::SetLinearVelocity(Entity entity, const glm::vec2& velocity)
	{
		if (auto it = m_Box2D->Bodies.find(entity.GetUUID()); it != m_Box2D->Bodies.end())
			b2Body_SetLinearVelocity(it->second, ToBox2D(velocity));
	}

	glm::vec2 Physics2DWorld::GetLinearVelocity(Entity entity) const
	{
		if (auto it = m_Box2D->Bodies.find(entity.GetUUID()); it != m_Box2D->Bodies.end())
			return FromBox2D(b2Body_GetLinearVelocity(it->second));
		return glm::vec2(0.0f);
	}

	void Physics2DWorld::SetAngularVelocity(Entity entity, float radiansPerSecond)
	{
		if (auto it = m_Box2D->Bodies.find(entity.GetUUID()); it != m_Box2D->Bodies.end())
			b2Body_SetAngularVelocity(it->second, radiansPerSecond);
	}

	float Physics2DWorld::GetAngularVelocity(Entity entity) const
	{
		if (auto it = m_Box2D->Bodies.find(entity.GetUUID()); it != m_Box2D->Bodies.end())
			return b2Body_GetAngularVelocity(it->second);
		return 0.0f;
	}

	void Physics2DWorld::TeleportToEntity(Entity entity)
	{
		auto it = m_Box2D->Bodies.find(entity.GetUUID());
		Pose pose;
		if (it == m_Box2D->Bodies.end() || !ReadPose(m_Scene, entity, pose))
			return;
		b2Body_SetTransform(it->second, b2Pos { pose.Position.x, pose.Position.y }, b2MakeRot(pose.Angle));
		b2Body_SetAwake(it->second, true);
		if (auto staticTransform = m_Box2D->LastStaticTransforms.find(it->first); staticTransform != m_Box2D->LastStaticTransforms.end())
			staticTransform->second = m_Scene.GetWorldTransform(entity);
		// It's where it was put: nothing to blend from.
		if (auto interpolation = m_Box2D->Interpolations.find(it->first); interpolation != m_Box2D->Interpolations.end())
			interpolation->second.Previous = interpolation->second.Current = pose;
	}

	void Physics2DWorld::ApplyBodySettings(Entity entity)
	{
		auto it = m_Box2D->Bodies.find(entity.GetUUID());
		if (it == m_Box2D->Bodies.end() || !entity.HasComponent<RigidBody2DComponent>())
			return;
		const RigidBody2DComponent& rigidBody = entity.GetComponent<RigidBody2DComponent>();
		b2Body_SetLinearDamping(it->second, std::max(rigidBody.LinearDamping, 0.0f));
		b2Body_SetAngularDamping(it->second, std::max(rigidBody.AngularDamping, 0.0f));
		b2Body_SetGravityScale(it->second, rigidBody.GravityScale);
		b2ShapeId shapes[3];
		const int count = b2Body_GetShapes(it->second, shapes, 3);
		for (int i = 0; i < count; i++)
		{
			b2Shape_SetFriction(shapes[i], std::max(rigidBody.Friction, 0.0f));
			b2Shape_SetRestitution(shapes[i], std::max(rigidBody.Restitution, 0.0f));
		}
		b2Body_SetAwake(it->second, true);
	}

	bool Physics2DWorld::HasBody(Entity entity) const
	{
		return entity && m_Box2D->Bodies.contains(entity.GetUUID());
	}

	uint32_t Physics2DWorld::GetBodyCount() const
	{
		return static_cast<uint32_t>(m_Box2D->Bodies.size());
	}

}
