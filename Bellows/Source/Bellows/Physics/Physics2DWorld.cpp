#include "bwpch.h"
#include "Bellows/Physics/Physics2DWorld.h"

#include "Bellows/Math/Math.h"
#include "Bellows/Scene/Entity.h"
#include "Bellows/Scene/Scene.h"
#include "Bellows/Scene/TileMapSystem.h"

#include <box2d/box2d.h>

#include <glm/gtc/quaternion.hpp>

#include <map>
#include <vector>

namespace Bellows {

	namespace {

		// Box2D's recommended number of sub-steps per step: stiff stacks and joints without many iterations.
		constexpr int c_SubSteps = 4;

		// One-way platforms. A body lands on one when the contact's normal (from the platform to the
		// body) is within 60 degrees of the platform's up, it isn't rising off the platform, and it's no
		// deeper into it than it could have come from above in a step (plus a margin for resting and
		// contact softness). Anything deeper came from below or the side, and passes through.
		constexpr float c_OneWayFacing = 0.5f;		// cos(60 degrees)
		constexpr float c_OneWayMargin = 0.08f;		// World units
		constexpr float c_OneWayLeaving = 0.25f;	// Rising faster than this (units per second) is leaving

		// Shape user data: which shapes are one-way. A body's colliders follow its OneWay setting;
		// a TileMap's Platform tiles always are.
		char s_OneWayShape = 0;
		char s_PlatformTileShape = 0;

		bool IsOneWay(b2ShapeId shape)
		{
			const void* tag = b2Shape_GetUserData(shape);
			return tag == &s_OneWayShape || tag == &s_PlatformTileShape;
		}

		// Box2D reuses a contact's last manifold while two bodies barely move (contact recycling), and
		// then skips the pre-solve callback. Bodies with one-way shapes make every contact afresh, so
		// whether it holds is decided each step (a body resting on one can drop through it).
		void UpdateContactRecycling(b2BodyId body)
		{
			std::vector<b2ShapeId> shapes(static_cast<size_t>(b2Body_GetShapeCount(body)));
			const int count = shapes.empty() ? 0 : b2Body_GetShapes(body, shapes.data(), static_cast<int>(shapes.size()));
			bool oneWay = false;
			for (int i = 0; i < count && !oneWay; i++)
				oneWay = IsOneWay(shapes[i]);
			b2Body_EnableContactRecycling(body, !oneWay);
		}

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

		// The entity's X and Y scale, kept away from 0 so shapes never collapse; false for a degenerate transform.
		bool ReadScale2D(Scene& scene, Entity entity, glm::vec2& outScale)
		{
			glm::vec3 translation(0.0f), scale(1.0f);
			glm::quat rotation(1.0f, 0.0f, 0.0f, 0.0f);
			if (!Math::DecomposeTransform(scene.GetWorldTransform(entity), translation, rotation, scale))
				return false;
			outScale = glm::max(glm::abs(glm::vec2(scale)), glm::vec2(1e-4f));
			return true;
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

		// The settings of the body an entity gets: its RigidBody2D's, or, for a TileMap without one, a
		// static body's with the defaults.
		const RigidBody2DComponent& BodySettings(Entity entity)
		{
			static const RigidBody2DComponent s_TileMapBody = []
			{
				RigidBody2DComponent body;
				body.Type = RigidBodyType::Static;
				return body;
			}();
			if (const auto* rigidBody = entity.TryGetComponent<RigidBody2DComponent>())
				return *rigidBody;
			return s_TileMapBody;
		}

		// A RigidBody2D, or a TileMap whose tiles collide, gives an entity a body.
		bool WantsBody(Entity entity)
		{
			if (entity.HasComponent<RigidBody2DComponent>())
				return true;
			const auto* map = entity.TryGetComponent<TileMapComponent>();
			return map && map->Collision;
		}

		b2ShapeDef MakeShapeDef(const RigidBody2DComponent& settings)
		{
			b2ShapeDef shapeDef = b2DefaultShapeDef();
			shapeDef.density = 1.0f;	// Scaled to the body's Mass by ScaleMass
			shapeDef.material.friction = std::max(settings.Friction, 0.0f);
			shapeDef.material.restitution = std::max(settings.Restitution, 0.0f);
			shapeDef.isSensor = settings.IsTrigger;
			shapeDef.userData = settings.OneWay ? &s_OneWayShape : nullptr;
			// Both shapes of a pair need these for their events. Every shape has pre-solve events, so a
			// body can be made one-way (or not) during play.
			shapeDef.enableSensorEvents = true;
			shapeDef.enableContactEvents = true;
			shapeDef.enablePreSolveEvents = true;
			return shapeDef;
		}

		// The shapes' density gives the mass's spread; the body's Mass sets how much there is.
		void ScaleMass(b2BodyId body, const RigidBody2DComponent& settings)
		{
			if (b2Body_GetType(body) != b2_dynamicBody)
				return;
			b2Body_UpdateMassFromShapes(body);
			b2MassData mass = b2Body_GetMassData(body);
			if (mass.mass > 0.0f)
			{
				const float factor = std::max(settings.Mass, 0.001f) / mass.mass;
				mass.mass *= factor;
				mass.rotationalInertia *= factor;
				b2Body_SetMassData(body, mass);
			}
		}

		bool WakeCallback(b2ShapeId shape, void*)
		{
			const b2BodyId body = b2Shape_GetBody(shape);
			if (b2Body_GetType(body) != b2_staticBody)
				b2Body_SetAwake(body, true);
			return true;
		}

		// Wakes the dynamic bodies touching 'body'.
		void WakeTouching(b2BodyId body)
		{
			const int capacity = b2Body_GetContactCapacity(body);
			if (capacity <= 0)
				return;
			std::vector<b2ContactData> contacts(static_cast<size_t>(capacity));
			const int count = b2Body_GetContactData(body, contacts.data(), capacity);
			for (int i = 0; i < count; i++)
			{
				for (const b2ShapeId shape : { contacts[static_cast<size_t>(i)].shapeIdA, contacts[static_cast<size_t>(i)].shapeIdB })
				{
					const b2BodyId other = b2Shape_GetBody(shape);
					if (!B2_ID_EQUALS(other, body) && b2Body_GetType(other) == b2_dynamicBody && !b2Body_IsAwake(other))
						b2Body_SetAwake(other, true);
				}
			}
		}

		float RayCallback(b2ShapeId shape, b2Pos point, b2Vec2 normal, float fraction, void* context)
		{
			RayContext& ray = *static_cast<RayContext*>(context);
			const b2BodyId body = b2Shape_GetBody(shape);
			// Triggers only notice what enters them: rays pass through, as they do in 3D.
			if (b2Shape_IsSensor(shape) || (!B2_IS_NULL(ray.Ignore) && B2_ID_EQUALS(body, ray.Ignore)))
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
			// Tile shapes of the pair were rebuilt: its count is taken again after the next step.
			bool Recount = false;
		};
		std::map<std::pair<uint64_t, uint64_t>, PairState> Pairs;
		// The shapes a TileMap's solid tiles made, and what they were made from.
		struct TileShapes
		{
			uint64_t CellsVersion = 0;
			uint64_t TileSetVersion = 0;
			glm::vec2 CellSize { 0.0f };
			bool Collision = false;
			std::vector<b2ShapeId> Shapes;
		};
		std::unordered_map<UUID, TileShapes> Tiles;
		// Bodies dropping through one-way platforms (b2StoreBodyId to seconds left), and the step's
		// length, both read by the pre-solve callbacks during a step.
		std::unordered_map<uint64_t, float> DropThrough;
		float StepSeconds = 1.0f / 60.0f;

		UUID OwnerOf(b2ShapeId shape) const
		{
			if (!b2Shape_IsValid(shape))
				return UUID(0);
			auto it = Owners.find(b2StoreBodyId(b2Shape_GetBody(shape)));
			return it != Owners.end() ? it->second : UUID(0);
		}

		// Whether the one-way shape 'platform' holds up 'other' (normal points from the platform to the
		// other shape; depth is how far they overlap). Box2D can call this from worker threads mid-step,
		// so it only reads.
		bool OneWayHolds(b2ShapeId platform, b2ShapeId other, b2Vec2 normal, float depth) const
		{
			const b2BodyId platformBody = b2Shape_GetBody(platform), otherBody = b2Shape_GetBody(other);
			if (DropThrough.contains(b2StoreBodyId(otherBody)))
				return false;
			const b2Vec2 up = b2RotateVector(b2Body_GetRotation(platformBody), b2Vec2 { 0.0f, 1.0f });
			if (b2Dot(normal, up) < c_OneWayFacing)
				return false;
			// How fast the other body comes down onto the platform's top: it can be that much deeper. One
			// moving away (on its way up through) isn't held, so it doesn't touch the top as it comes out.
			const float approach = b2Dot(b2Sub(b2Body_GetLinearVelocity(platformBody), b2Body_GetLinearVelocity(otherBody)), up);
			if (approach < -c_OneWayLeaving)
				return false;
			return depth <= c_OneWayMargin + std::max(approach, 0.0f) * StepSeconds;
		}

		// Both shapes of a contact may be one-way; it holds only if each that is holds.
		bool ContactHolds(b2ShapeId a, b2ShapeId b, b2Vec2 normal, float depth) const
		{
			if (IsOneWay(a) && !OneWayHolds(a, b, normal, depth))
				return false;
			return !IsOneWay(b) || OneWayHolds(b, a, b2Neg(normal), depth);
		}

		// Box2D's normal points from shape A to shape B.
		static void PreSolve(b2ShapeId a, b2ShapeId b, b2Manifold* manifold, void* context)
		{
			float depth = 0.0f;
			for (int i = 0; i < manifold->pointCount; i++)
				depth = std::max(depth, -manifold->points[i].separation);
			if (!static_cast<const Box2DState*>(context)->ContactHolds(a, b, manifold->normal, depth))
				manifold->pointCount = 0;
		}

		// Continuous collision stops fast bodies where they'd first touch, so there they're no deeper than touching.
		static bool PreContinuous(b2ShapeId a, b2ShapeId b, b2Pos, b2Vec2 normal, void* context)
		{
			return static_cast<const Box2DState*>(context)->ContactHolds(a, b, normal, 0.0f);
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
		b2World_SetPreSolveCallback(m_Box2D->World, &Box2DState::PreSolve, &Box2DState::PreContinuous, m_Box2D.get());
	}

	Physics2DWorld::~Physics2DWorld()
	{
		// Destroying the world destroys its bodies.
		b2DestroyWorld(m_Box2D->World);
	}

	void Physics2DWorld::SyncBodies()
	{
		std::vector<Entity> leaving;
		std::vector<Entity> retiled;
		std::vector<Entity> pending;
		// A body whose entity no longer wants one (its RigidBody2D removed, or its TileMap's collision
		// turned off, by a script or the Inspector during play) leaves; a TileMap whose tiles, tileset or
		// cell size changed gets new tile shapes.
		for (const auto& [uuid, body] : m_Box2D->Bodies)
		{
			Entity entity = m_Scene.TryGetEntityByUUID(uuid);
			if (!entity)
				continue;
			if (!WantsBody(entity))
				leaving.push_back(entity);
			else if (TileShapesOutdated(entity))
				retiled.push_back(entity);
		}
		auto consider = [&](entt::entity handle)
		{
			Entity entity(handle, &m_Scene);
			if (m_Scene.IsPendingDestroy(entity) || !WantsBody(entity))
				return;
			const bool hasBody = m_Box2D->Bodies.contains(entity.GetUUID());
			if (!m_Scene.IsActiveInHierarchy(entity))
			{
				if (hasBody)
					leaving.push_back(entity);
			}
			else if (!hasBody)
				pending.push_back(entity);
		};
		for (entt::entity handle : m_Scene.GetAllEntitiesWith<RigidBody2DComponent>())
			consider(handle);
		for (entt::entity handle : m_Scene.GetAllEntitiesWith<TileMapComponent>())
		{
			if (!m_Scene.GetRegistry().all_of<RigidBody2DComponent>(handle))
				consider(handle);
		}

		for (Entity entity : leaving)
			DestroyBody(entity);
		for (Entity entity : retiled)
		{
			if (m_Box2D->Bodies.contains(entity.GetUUID()))
				RebuildTileShapes(entity);
		}
		for (Entity entity : pending)
			CreateBody(entity);
	}

	void Physics2DWorld::CreateBody(Entity entity)
	{
		const RigidBody2DComponent& rigidBody = BodySettings(entity);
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
		// A TileMap gets its body even before it has solid tiles: painting some gives it shapes.
		const bool tileMap = entity.HasComponent<TileMapComponent>();
		if (!box && !circle && !capsule && !tileMap)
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

		const b2ShapeDef shapeDef = MakeShapeDef(rigidBody);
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

		m_Box2D->Bodies[entity.GetUUID()] = body;
		m_Box2D->Owners[b2StoreBodyId(body)] = entity.GetUUID();
		if (tileMap)
			BuildTileShapes(entity);
		UpdateContactRecycling(body);
		ScaleMass(body, rigidBody);
		if (bodyDef.type == b2_staticBody)
			m_Box2D->LastStaticTransforms[entity.GetUUID()] = m_Scene.GetWorldTransform(entity);
	}

	bool Physics2DWorld::TileShapesOutdated(Entity entity)
	{
		auto record = m_Box2D->Tiles.find(entity.GetUUID());
		auto* map = entity.TryGetComponent<TileMapComponent>();
		if (!map)
			return record != m_Box2D->Tiles.end();	// The TileMap was removed: its shapes go
		if (record == m_Box2D->Tiles.end())
			return true;
		TileMapSystem::RefreshTileSet(*map);
		const uint64_t tileSetVersion = map->RuntimeTileSet ? map->RuntimeTileSet->GetVersion() : 0;
		return record->second.CellsVersion != map->Cells.GetVersion() || record->second.TileSetVersion != tileSetVersion
			|| record->second.CellSize != TileMapSystem::GetCellSize(*map) || record->second.Collision != map->Collision;
	}

	void Physics2DWorld::BuildTileShapes(Entity entity)
	{
		auto body = m_Box2D->Bodies.find(entity.GetUUID());
		auto* map = entity.TryGetComponent<TileMapComponent>();
		if (body == m_Box2D->Bodies.end() || !map)
		{
			m_Box2D->Tiles.erase(entity.GetUUID());
			return;
		}
		TileMapSystem::RefreshTileSet(*map);
		Box2DState::TileShapes& record = m_Box2D->Tiles[entity.GetUUID()];
		record = {};
		record.CellsVersion = map->Cells.GetVersion();
		record.TileSetVersion = map->RuntimeTileSet ? map->RuntimeTileSet->GetVersion() : 0;
		record.CellSize = TileMapSystem::GetCellSize(*map);
		record.Collision = map->Collision;
		glm::vec2 scale2D(1.0f);
		if (!map->Collision || !map->RuntimeTileSet || !ReadScale2D(m_Scene, entity, scale2D))
			return;

		b2ShapeDef shapeDef = MakeShapeDef(BodySettings(entity));
		for (TileCollision collision : { TileCollision::Solid, TileCollision::Platform })
		{
			if (collision == TileCollision::Platform)
				shapeDef.userData = &s_PlatformTileShape;
			for (const glm::ivec4& rectangle : TileMapSystem::CollisionRectangles(map->Cells, *map->RuntimeTileSet, collision))
			{
				const glm::vec2 size = glm::vec2(static_cast<float>(rectangle.z), static_cast<float>(rectangle.w)) * record.CellSize * scale2D;
				const glm::vec2 corner = glm::vec2(static_cast<float>(rectangle.x), static_cast<float>(rectangle.y)) * record.CellSize * scale2D;
				const b2Polygon polygon = b2MakeOffsetBox(size.x * 0.5f, size.y * 0.5f, ToBox2D(corner + size * 0.5f), b2MakeRot(0.0f));
				record.Shapes.push_back(b2CreatePolygonShape(body->second, &shapeDef, &polygon));
			}
		}
	}

	void Physics2DWorld::RebuildTileShapes(Entity entity)
	{
		auto it = m_Box2D->Bodies.find(entity.GetUUID());
		if (it == m_Box2D->Bodies.end())
			return;
		const b2BodyId body = it->second;

		// Box2D wakes the bodies touching a shape it destroys, so nothing resting on the map hangs in
		// the air where a tile was taken away.
		if (auto record = m_Box2D->Tiles.find(entity.GetUUID()); record != m_Box2D->Tiles.end())
		{
			for (b2ShapeId shape : record->second.Shapes)
			{
				if (b2Shape_IsValid(shape))
					b2DestroyShape(shape, false);
			}
		}
		// Its pairs are counted again after the next step: those still touching (through tiles that
		// stayed) hear no exit and enter, and those that stopped hear their exit.
		const uint64_t id = static_cast<uint64_t>(entity.GetUUID());
		for (auto& [key, pair] : m_Box2D->Pairs)
		{
			if (key.first == id || key.second == id)
				pair.Recount = true;
		}

		BuildTileShapes(entity);
		UpdateContactRecycling(body);
		ScaleMass(body, BodySettings(entity));
		if (b2Body_GetType(body) != b2_staticBody)
			b2Body_SetAwake(body, true);
		// Bodies asleep where new tiles appeared (on something else) wake too, or they'd sleep inside them.
		if (auto record = m_Box2D->Tiles.find(entity.GetUUID()); record != m_Box2D->Tiles.end())
		{
			for (b2ShapeId shape : record->second.Shapes)
				b2World_OverlapAABB(m_Box2D->World, b2Pos_zero, b2Shape_GetBounds(shape), b2DefaultQueryFilter(), WakeCallback, nullptr);
		}
	}

	int Physics2DWorld::CountTouches(UUID first, UUID second, bool trigger) const
	{
		auto a = m_Box2D->Bodies.find(first), b = m_Box2D->Bodies.find(second);
		if (a == m_Box2D->Bodies.end() || b == m_Box2D->Bodies.end())
			return 0;
		int count = 0;
		if (!trigger)
		{
			std::vector<b2ContactData> contacts(static_cast<size_t>(b2Body_GetContactCapacity(a->second)));
			const int contactCount = contacts.empty() ? 0 : b2Body_GetContactData(a->second, contacts.data(), static_cast<int>(contacts.size()));
			for (int i = 0; i < contactCount; i++)
			{
				if (contacts[i].manifold.pointCount > 0 && (B2_ID_EQUALS(b2Shape_GetBody(contacts[i].shapeIdA), b->second)
					|| B2_ID_EQUALS(b2Shape_GetBody(contacts[i].shapeIdB), b->second)))
					count++;
			}
			return count;
		}
		// A trigger pair: the visitors on either body's sensor shapes that belong to the other body.
		auto countVisitors = [&](b2BodyId sensorBody, b2BodyId visitorBody)
		{
			std::vector<b2ShapeId> shapes(static_cast<size_t>(b2Body_GetShapeCount(sensorBody)));
			const int shapeCount = shapes.empty() ? 0 : b2Body_GetShapes(sensorBody, shapes.data(), static_cast<int>(shapes.size()));
			for (int i = 0; i < shapeCount; i++)
			{
				std::vector<b2ShapeId> visitors(static_cast<size_t>(b2Shape_GetSensorCapacity(shapes[i])));
				const int visitorCount = visitors.empty() ? 0 : b2Shape_GetSensorData(shapes[i], visitors.data(), static_cast<int>(visitors.size()));
				for (int j = 0; j < visitorCount; j++)
				{
					if (b2Shape_IsValid(visitors[j]) && B2_ID_EQUALS(b2Shape_GetBody(visitors[j]), visitorBody))
						count++;
				}
			}
		};
		countVisitors(a->second, b->second);
		countVisitors(b->second, a->second);
		return count;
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
		m_Box2D->DropThrough.erase(b2StoreBodyId(it->second));
		b2DestroyBody(it->second);
		m_Box2D->LastStaticTransforms.erase(it->first);
		m_Box2D->Interpolations.erase(it->first);
		m_Box2D->Tiles.erase(it->first);
		m_Box2D->Bodies.erase(it);
	}

	void Physics2DWorld::Step(float timestep)
	{
		// Kinematic and static bodies go where scripts and animations put their entities.
		for (const auto& [uuid, body] : m_Box2D->Bodies)
		{
			Entity entity = m_Scene.TryGetEntityByUUID(uuid);
			if (!entity)
				continue;
			const RigidBodyType type = BodySettings(entity).Type;
			if (type == RigidBodyType::Dynamic)
				continue;
			Pose pose;
			if (!ReadPose(m_Scene, entity, pose))
				continue;
			const b2WorldTransform target { b2Pos { pose.Position.x, pose.Position.y }, b2MakeRot(pose.Angle) };
			if (type == RigidBodyType::Kinematic)
			{
				const b2WorldTransform current = b2Body_GetTransform(body);
				const bool moving = current.p.x != target.p.x || current.p.y != target.p.y || current.q.c != target.q.c || current.q.s != target.q.s;
				b2Body_SetTargetTransform(body, target, timestep, true);
				// Bodies asleep on it don't feel it start to move (friction from a moving kinematic body
				// never wakes them), so a lift would slide out from under a crate resting on it: wake them.
				if (moving)
					WakeTouching(body);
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

		m_Box2D->StepSeconds = timestep;
		b2World_Step(m_Box2D->World, timestep, c_SubSteps);
		std::erase_if(m_Box2D->DropThrough, [timestep](auto& entry) { return (entry.second -= timestep) <= 0.0f; });

		// Moving dynamic bodies move their entities.
		for (const auto& [uuid, body] : m_Box2D->Bodies)
		{
			Entity entity = m_Scene.TryGetEntityByUUID(uuid);
			if (!entity || BodySettings(entity).Type != RigidBodyType::Dynamic || !b2Body_IsAwake(body))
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
			if (it != m_Box2D->Pairs.end() && it->second.Recount)
				return;	// Counted again below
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
		for (auto it = m_Box2D->Pairs.begin(); it != m_Box2D->Pairs.end();)
		{
			Box2DState::PairState& pair = it->second;
			if (!pair.Recount)
			{
				++it;
				continue;
			}
			pair.Recount = false;
			pair.Count = CountTouches(UUID(it->first.first), UUID(it->first.second), pair.IsTrigger);
			if (pair.Count > 0)
			{
				++it;
				continue;
			}
			m_ContactEvents.push_back({ pair.IsTrigger ? ContactEventType::TriggerExit : ContactEventType::CollisionExit,
				UUID(it->first.first), UUID(it->first.second) });
			it = m_Box2D->Pairs.erase(it);
		}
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
		std::vector<b2ShapeId> shapes(static_cast<size_t>(b2Body_GetShapeCount(it->second)));
		const int count = shapes.empty() ? 0 : b2Body_GetShapes(it->second, shapes.data(), static_cast<int>(shapes.size()));
		for (int i = 0; i < count; i++)
		{
			b2Shape_SetFriction(shapes[i], std::max(rigidBody.Friction, 0.0f));
			b2Shape_SetRestitution(shapes[i], std::max(rigidBody.Restitution, 0.0f));
			if (b2Shape_GetUserData(shapes[i]) != &s_PlatformTileShape)
				b2Shape_SetUserData(shapes[i], rigidBody.OneWay ? &s_OneWayShape : nullptr);
		}
		UpdateContactRecycling(it->second);
		b2Body_SetAwake(it->second, true);
	}

	void Physics2DWorld::DropThrough(Entity entity, float seconds)
	{
		auto it = m_Box2D->Bodies.find(entity.GetUUID());
		if (it == m_Box2D->Bodies.end() || !std::isfinite(seconds))
			return;
		const uint64_t body = b2StoreBodyId(it->second);
		if (seconds <= 0.0f)
			m_Box2D->DropThrough.erase(body);
		else
			m_Box2D->DropThrough[body] = seconds;
		b2Body_SetAwake(it->second, true);
	}

	bool Physics2DWorld::IsDroppingThrough(Entity entity) const
	{
		auto it = m_Box2D->Bodies.find(entity.GetUUID());
		return it != m_Box2D->Bodies.end() && m_Box2D->DropThrough.contains(b2StoreBodyId(it->second));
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
