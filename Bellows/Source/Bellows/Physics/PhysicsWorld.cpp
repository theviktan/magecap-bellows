#include "bwpch.h"
#include "Bellows/Physics/PhysicsWorld.h"

#include "Bellows/Asset/RuntimeMeshes.h"
#include "Bellows/Math/Math.h"
#include "Bellows/Scene/Entity.h"
#include "Bellows/Scene/Scene.h"
#include "Bellows/Scene/VoxelRenderData.h"

#include <Jolt/Jolt.h>
#include <Jolt/Core/Factory.h>
#include <Jolt/Core/JobSystemThreadPool.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyActivationListener.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyFilter.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/GroupFilter.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/HeightFieldShape.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>
#include <Jolt/Physics/Collision/ShapeCast.h>
#include <Jolt/Physics/Constraints/DistanceConstraint.h>
#include <Jolt/Physics/Constraints/FixedConstraint.h>
#include <Jolt/Physics/Constraints/HingeConstraint.h>
#include <Jolt/Physics/Constraints/PointConstraint.h>
#include <Jolt/Physics/Constraints/SliderConstraint.h>
#include <Jolt/Physics/Constraints/SwingTwistConstraint.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/RegisterTypes.h>

#include <cstdarg>
#include <thread>
#include <unordered_set>

namespace Bellows {

	namespace {

		namespace Layers
		{
			constexpr JPH::ObjectLayer NonMoving = 0;
			constexpr JPH::ObjectLayer Moving = 1;
			constexpr JPH::ObjectLayer Count = 2;
		}

		namespace BroadPhaseLayers
		{
			constexpr JPH::BroadPhaseLayer NonMoving(0);
			constexpr JPH::BroadPhaseLayer Moving(1);
			constexpr uint32_t Count = 2;
		}

		class BroadPhaseLayerInterface final : public JPH::BroadPhaseLayerInterface
		{
		public:
			JPH::uint GetNumBroadPhaseLayers() const override { return BroadPhaseLayers::Count; }

			JPH::BroadPhaseLayer GetBroadPhaseLayer(JPH::ObjectLayer layer) const override
			{
				return layer == Layers::NonMoving ? BroadPhaseLayers::NonMoving : BroadPhaseLayers::Moving;
			}

#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
			const char* GetBroadPhaseLayerName(JPH::BroadPhaseLayer layer) const override
			{
				return layer == BroadPhaseLayers::NonMoving ? "NonMoving" : "Moving";
			}
#endif
		};

		class ObjectVsBroadPhaseLayerFilter final : public JPH::ObjectVsBroadPhaseLayerFilter
		{
		public:
			bool ShouldCollide(JPH::ObjectLayer layer, JPH::BroadPhaseLayer broadPhaseLayer) const override
			{
				if (layer == Layers::NonMoving)
					return broadPhaseLayer == BroadPhaseLayers::Moving;
				return true;
			}
		};

		class ObjectLayerPairFilter final : public JPH::ObjectLayerPairFilter
		{
		public:
			bool ShouldCollide(JPH::ObjectLayer a, JPH::ObjectLayer b) const override
			{
				// Static bodies never need to test against each other.
				return !(a == Layers::NonMoving && b == Layers::NonMoving);
			}
		};

		// Collects contact begin/end notifications from Jolt's worker threads and
		// reduces them to one enter/exit per body pair.
		//
		// Jolt also removes every contact of a body that goes to sleep, and adds them again when it wakes
		// (ContactListener.h). Bodies resting on each other haven't stopped touching, so a pair that loses
		// its last contact only ends once the step is over and ResolveEnds sees no dynamic body of it asleep.
		// A resting pair stays without an event, and ends when its bodies wake and don't touch again.
		class ContactListener final : public JPH::ContactListener
		{
		public:
			struct PairEvent
			{
				bool Begin = true;
				JPH::BodyID BodyA;
				JPH::BodyID BodyB;
				bool IsTrigger = false;
			};

			void OnContactAdded(const JPH::Body& body1, const JPH::Body& body2, const JPH::ContactManifold& manifold, JPH::ContactSettings& settings) override
			{
				std::scoped_lock lock(m_Mutex);
				if (!m_Debris.empty() && !body1.IsSensor() && !body2.IsSensor())
				{
					// How fast a debris chunk came in: the bodies' speed toward each other along the normal,
					// which points from body 1 into body 2.
					const JPH::Vec3 normal = manifold.mWorldSpaceNormal;
					const float closing = (body1.GetLinearVelocity() - body2.GetLinearVelocity()).Dot(normal);
					const JPH::RVec3 point = manifold.GetWorldSpaceContactPointOn1(0);
					const glm::vec3 where(static_cast<float>(point.GetX()), static_cast<float>(point.GetY()), static_cast<float>(point.GetZ()));
					if (m_Debris.contains(body1.GetID().GetIndexAndSequenceNumber()))
						NoteImpact(body1.GetID(), where, -normal, closing);
					if (m_Debris.contains(body2.GetID().GetIndexAndSequenceNumber()))
						NoteImpact(body2.GetID(), where, normal, closing);
				}
				const uint64_t key = MakeKey(body1.GetID(), body2.GetID());
				PairState& state = m_Pairs[key];
				state.BodyA = body1.GetID();
				state.BodyB = body2.GetID();
				state.IsTrigger = body1.IsSensor() || body2.IsSensor();
				state.Ending = false;
				if (++state.Count == 1 && !state.Resting)
					m_Events.push_back({ true, body1.GetID(), body2.GetID(), state.IsTrigger });
				state.Resting = false;
				state.AwakeSteps = 0;
			}

			void OnContactRemoved(const JPH::SubShapeIDPair& pair) override
			{
				std::scoped_lock lock(m_Mutex);
				const uint64_t key = MakeKey(pair.GetBody1ID(), pair.GetBody2ID());
				auto it = m_Pairs.find(key);
				if (it == m_Pairs.end())
					return;
				if (--it->second.Count <= 0)
				{
					it->second.Count = 0;
					it->second.Ending = true;
				}
			}

			// Decides, after a step, which pairs that lost their last contact really stopped touching. Jolt
			// says a body is asleep only once the step is over, so this can't happen in OnContactRemoved.
			void ResolveEnds(JPH::BodyInterface& bodies)
			{
				std::scoped_lock lock(m_Mutex);
				const auto asleep = [&bodies](JPH::BodyID body)
				{
					return bodies.IsAdded(body) && bodies.GetMotionType(body) == JPH::EMotionType::Dynamic && !bodies.IsActive(body);
				};
				for (auto it = m_Pairs.begin(); it != m_Pairs.end();)
				{
					PairState& state = it->second;
					if (state.Count > 0)
					{
						++it;
						continue;
					}
					const bool resting = asleep(state.BodyA) || asleep(state.BodyB);
					bool ended = false;
					if (state.Ending)
					{
						state.Ending = false;
						state.Resting = resting;
						ended = !resting;
					}
					else if (state.Resting && !resting)
					{
						// Woken, and not touching again. A body woken during a step may only find its
						// contacts in the next one, so give it that step first.
						ended = ++state.AwakeSteps > 1;
					}
					if (ended)
					{
						m_Events.push_back({ false, state.BodyA, state.BodyB, state.IsTrigger });
						it = m_Pairs.erase(it);
					}
					else
						++it;
				}
			}

			void SetDebris(JPH::BodyID body, bool debris)
			{
				std::scoped_lock lock(m_Mutex);
				if (debris)
					m_Debris.insert(body.GetIndexAndSequenceNumber());
				else
					m_Debris.erase(body.GetIndexAndSequenceNumber());
			}

			bool IsDebris(JPH::BodyID body)
			{
				std::scoped_lock lock(m_Mutex);
				return m_Debris.contains(body.GetIndexAndSequenceNumber());
			}

			std::unordered_map<uint32_t, DebrisImpact> TakeImpacts()
			{
				std::scoped_lock lock(m_Mutex);
				std::unordered_map<uint32_t, DebrisImpact> impacts;
				impacts.swap(m_Impacts);
				return impacts;
			}

			std::vector<PairEvent> TakeEvents()
			{
				std::scoped_lock lock(m_Mutex);
				std::vector<PairEvent> events;
				events.swap(m_Events);
				return events;
			}

			// Forgets every contact involving a removed body (no exit event is generated).
			void ForgetBody(JPH::BodyID body)
			{
				std::scoped_lock lock(m_Mutex);
				for (auto it = m_Pairs.begin(); it != m_Pairs.end();)
				{
					const uint32_t a = static_cast<uint32_t>(it->first >> 32);
					const uint32_t b = static_cast<uint32_t>(it->first & 0xFFFFFFFF);
					if (a == body.GetIndexAndSequenceNumber() || b == body.GetIndexAndSequenceNumber())
						it = m_Pairs.erase(it);
					else
						++it;
				}
				std::erase_if(m_Events, [body](const PairEvent& e) { return e.BodyA == body || e.BodyB == body; });
			}
		private:
			struct PairState
			{
				JPH::BodyID BodyA;
				JPH::BodyID BodyB;
				int Count = 0;
				bool IsTrigger = false;
				bool Ending = false;		// Lost its last contact this step; ResolveEnds decides why
				bool Resting = false;		// Touching, with Jolt's contacts gone while a body sleeps
				int AwakeSteps = 0;			// Steps a resting pair has been awake without touching again
			};

			static uint64_t MakeKey(JPH::BodyID a, JPH::BodyID b)
			{
				uint32_t first = a.GetIndexAndSequenceNumber();
				uint32_t second = b.GetIndexAndSequenceNumber();
				if (first > second)
					std::swap(first, second);
				return (static_cast<uint64_t>(first) << 32) | second;
			}

			// Keeps a debris body's hardest new touch of this step (callers hold the lock).
			void NoteImpact(JPH::BodyID body, const glm::vec3& point, const JPH::Vec3& normal, float speed)
			{
				if (!(speed > 0.0f))
					return;
				DebrisImpact& impact = m_Impacts[body.GetIndexAndSequenceNumber()];
				if (speed <= impact.Speed)
					return;
				impact.Point = point;
				impact.Normal = glm::vec3(normal.GetX(), normal.GetY(), normal.GetZ());
				impact.Speed = speed;
			}

			std::mutex m_Mutex;
			std::unordered_map<uint64_t, PairState> m_Pairs;
			std::vector<PairEvent> m_Events;
			std::unordered_set<uint32_t> m_Debris;					// Debris chunks' bodies
			std::unordered_map<uint32_t, DebrisImpact> m_Impacts;	// Their new touches, by body
		};

		// Keeps bodies joined by a joint (without Collide Connected) from colliding with each other. Every
		// body gets a sub-group number of its own; a pair of them listed here doesn't collide. Jolt reads
		// it from its worker threads during a step, and it only changes between steps.
		class JoinedPairFilter final : public JPH::GroupFilter
		{
		public:
			static uint64_t Key(uint32_t a, uint32_t b)
			{
				if (a > b)
					std::swap(a, b);
				return (static_cast<uint64_t>(a) << 32) | b;
			}

			bool CanCollide(const JPH::CollisionGroup& first, const JPH::CollisionGroup& second) const override
			{
				return !m_Pairs.contains(Key(first.GetSubGroupID(), second.GetSubGroupID()));
			}

			void Add(uint64_t key) { m_Pairs[key]++; }
			void Remove(uint64_t key)
			{
				auto it = m_Pairs.find(key);
				if (it != m_Pairs.end() && --it->second <= 0)
					m_Pairs.erase(it);
			}
		private:
			std::unordered_map<uint64_t, int> m_Pairs;
		};

		// A unit direction square to 'axis'.
		glm::vec3 SquareDirection(const glm::vec3& axis)
		{
			const glm::vec3 other = std::abs(axis.x) < 0.9f ? glm::vec3(1.0f, 0.0f, 0.0f) : glm::vec3(0.0f, 0.0f, 1.0f);
			return glm::normalize(glm::cross(axis, other));
		}

		JPH::Vec3 ToJolt(const glm::vec3& v) { return JPH::Vec3(v.x, v.y, v.z); }

		// Joints get more solver passes than contacts: a hinge holding a body far from its middle (a
		// pendulum, a door) couples its point, limit and motor parts, and with too few passes the limits
		// give and the motors overshoot.
		constexpr JPH::uint c_JointVelocitySteps = 30;
		constexpr JPH::uint c_JointPositionSteps = 10;
		// A position motor settles like a spring of this frequency, critically damped: in about half a second.
		constexpr float c_PositionMotorFrequency = 2.0f;

		// How hard a dynamic body is to turn about 'axis' through 'point': its spin about its middle plus
		// its mass times the middle's distance from the axis squared. 0 for a body physics doesn't move.
		float InertiaAboutAxis(const JPH::BodyLockInterface& locks, JPH::BodyID id, const glm::vec3& point, const glm::vec3& axis)
		{
			if (id.IsInvalid())
				return 0.0f;
			JPH::BodyLockRead lock(locks, id);
			if (!lock.Succeeded() || !lock.GetBody().IsDynamic())
				return 0.0f;
			const JPH::Body& body = lock.GetBody();
			const JPH::Vec3 n(axis.x, axis.y, axis.z);
			const float inverseSpin = n.Dot(body.GetInverseInertia().Multiply3x3(n));
			const float spin = inverseSpin > 1e-12f ? 1.0f / inverseSpin : 0.0f;
			const JPH::RVec3 middle = body.GetCenterOfMassPosition();
			glm::vec3 offset = glm::vec3(middle.GetX(), middle.GetY(), middle.GetZ()) - point;
			offset -= glm::dot(offset, axis) * axis;
			const float inverseMass = body.GetMotionProperties()->GetInverseMass();
			return spin + (inverseMass > 0.0f ? glm::dot(offset, offset) / inverseMass : 0.0f);
		}

		// A hinge's position motor as a spring sized to what it turns: Jolt sizes its springs from the bodies'
		// spin about their middles alone, too soft for a door turning about its edge.
		JPH::SpringSettings HingeMotorSpring(float inertia)
		{
			const float omega = glm::two_pi<float>() * c_PositionMotorFrequency;
			if (inertia <= 0.0f)
				return JPH::SpringSettings(JPH::ESpringMode::FrequencyAndDamping, c_PositionMotorFrequency, 1.0f);
			return JPH::SpringSettings(JPH::ESpringMode::StiffnessAndDamping, inertia * omega * omega, 2.0f * inertia * omega);
		}
		JPH::Quat ToJolt(const glm::quat& q) { return JPH::Quat(q.x, q.y, q.z, q.w); }
		glm::vec3 FromJolt(const JPH::Vec3& v) { return glm::vec3(v.GetX(), v.GetY(), v.GetZ()); }
		glm::quat FromJolt(const JPH::Quat& q) { return glm::quat(q.GetW(), q.GetX(), q.GetY(), q.GetZ()); }

		void JoltTrace(const char* format, ...)
		{
			char buffer[1024];
			va_list arguments;
			va_start(arguments, format);
			vsnprintf(buffer, sizeof(buffer), format, arguments);
			va_end(arguments);
			BW_CORE_TRACE("[Jolt] {}", buffer);
		}

#ifdef JPH_ENABLE_ASSERTS
		bool JoltAssertFailed(const char* expression, const char* message, const char* file, JPH::uint line)
		{
			BW_CORE_ERROR("[Jolt] Assertion failed: {} ({}) at {}:{}", expression, message ? message : "", file, line);
			Log::OnAssertionFailed();
			return false;
		}
#endif

		int s_GlobalReferenceCount = 0;

		// What a body with a mesh collider holds while its script-made mesh has no triangles: a tiny sphere far
		// below everything, as Jolt has no empty shape.
		JPH::ShapeRefC MakeStandInShape()
		{
			return JPH::RotatedTranslatedShapeSettings(JPH::Vec3(0.0f, -1.0e5f, 0.0f), JPH::Quat::sIdentity(),
				new JPH::SphereShape(0.001f)).Create().Get();
		}

		// The shape of an entity's colliders, at its world scale: one, or several in a compound. A mesh collider
		// takes its Mesh Renderer's mesh as it is now ('outMesh' says which, null when it has none). Null when
		// there are no colliders (said with warnIfNone) or Jolt refuses the shape.
		JPH::ShapeRefC BuildBodyShape(Entity entity, const RigidBodyComponent& rigidBody, const glm::vec3& scale, bool warnIfNone, const Mesh*& outMesh)
		{
			outMesh = nullptr;
			struct ShapePart
			{
				JPH::ShapeRefC Shape;
				glm::vec3 Offset;
			};
			std::vector<ShapePart> parts;

			auto addShape = [&](const JPH::ShapeSettings& settings, const glm::vec3& offset)
			{
				JPH::ShapeSettings::ShapeResult result = settings.Create();
				if (result.HasError())
				{
					BW_CORE_ERROR("Physics: failed to create a shape for '{}': {}", entity.GetName(), result.GetError().c_str());
					return;
				}
				parts.push_back({ result.Get(), offset * scale });
			};

			if (auto* box = entity.TryGetComponent<BoxColliderComponent>())
			{
				const glm::vec3 halfExtents = glm::max(box->HalfExtents * scale, glm::vec3(0.001f));
				const float convexRadius = std::min(0.05f, std::min({ halfExtents.x, halfExtents.y, halfExtents.z }) * 0.5f);
				addShape(JPH::BoxShapeSettings(ToJolt(halfExtents), convexRadius), box->Offset);
			}
			if (auto* sphere = entity.TryGetComponent<SphereColliderComponent>())
			{
				const float radius = std::max(sphere->Radius * std::max({ scale.x, scale.y, scale.z }), 0.001f);
				addShape(JPH::SphereShapeSettings(radius), sphere->Offset);
			}
			if (auto* capsule = entity.TryGetComponent<CapsuleColliderComponent>())
			{
				const float radius = std::max(capsule->Radius * std::max(scale.x, scale.z), 0.001f);
				const float halfHeight = std::max(capsule->HalfHeight * scale.y, 0.001f);
				addShape(JPH::CapsuleShapeSettings(halfHeight, radius), capsule->Offset);
			}
			if (entity.HasComponent<MeshColliderComponent>())
			{
				if (rigidBody.Type != RigidBodyType::Static)
				{
					BW_CORE_WARN("Physics: mesh colliders only work on static bodies ('{}')", entity.GetName());
				}
				else if (auto* meshRenderer = entity.TryGetComponent<MeshRendererComponent>(); meshRenderer && meshRenderer->RuntimeMesh)
				{
					const Ref<Mesh>& mesh = meshRenderer->RuntimeMesh;
					outMesh = mesh.get();
					JPH::VertexList vertices;
					JPH::IndexedTriangleList triangles;
					for (const Submesh& submesh : mesh->GetSubmeshes())
					{
						const glm::mat4 vertexTransform = glm::scale(glm::mat4(1.0f), scale) * submesh.Transform;
						const JPH::uint32 baseVertex = static_cast<JPH::uint32>(vertices.size());
						for (uint32_t i = 0; i < submesh.VertexCount; i++)
						{
							const glm::vec3 position = glm::vec3(vertexTransform * glm::vec4(mesh->GetVertices()[submesh.BaseVertex + i].Position, 1.0f));
							vertices.push_back(JPH::Float3(position.x, position.y, position.z));
						}
						for (uint32_t i = 0; i + 2 < submesh.IndexCount; i += 3)
						{
							const auto& indices = mesh->GetIndices();
							triangles.push_back(JPH::IndexedTriangle(baseVertex + indices[submesh.BaseIndex + i],
								baseVertex + indices[submesh.BaseIndex + i + 1], baseVertex + indices[submesh.BaseIndex + i + 2]));
						}
					}
					if (!triangles.empty())
						addShape(JPH::MeshShapeSettings(std::move(vertices), std::move(triangles)), glm::vec3(0.0f));
				}
			}

			if (parts.empty())
			{
				if (warnIfNone)
					BW_CORE_WARN("Physics: '{}' has a RigidBody but no collider; it will not simulate", entity.GetName());
				return nullptr;
			}

			JPH::ShapeRefC shape;
			if (parts.size() == 1)
			{
				if (glm::length(parts[0].Offset) > 1e-6f)
					shape = JPH::RotatedTranslatedShapeSettings(ToJolt(parts[0].Offset), JPH::Quat::sIdentity(), parts[0].Shape).Create().Get();
				else
					shape = parts[0].Shape;
			}
			else
			{
				JPH::StaticCompoundShapeSettings compound;
				for (const ShapePart& part : parts)
					compound.AddShape(ToJolt(part.Offset), JPH::Quat::sIdentity(), part.Shape);
				JPH::ShapeSettings::ShapeResult result = compound.Create();
				if (result.HasError())
				{
					BW_CORE_ERROR("Physics: failed to build compound shape for '{}': {}", entity.GetName(), result.GetError().c_str());
					return nullptr;
				}
				shape = result.Get();
			}
			return shape;
		}
	}

	struct PhysicsWorld::JoltState
	{
		Scope<JPH::TempAllocatorImpl> TempAllocator;
		Scope<JPH::JobSystemThreadPool> JobSystem;
		BroadPhaseLayerInterface BroadPhaseLayers;
		ObjectVsBroadPhaseLayerFilter ObjectVsBroadPhaseFilter;
		ObjectLayerPairFilter ObjectPairFilter;
		ContactListener Contacts;
		JPH::PhysicsSystem System;
		std::unordered_map<UUID, JPH::BodyID> Bodies;
		// Terrains' bodies, with what each was built from, to know when it's out of date.
		struct TerrainBody
		{
			JPH::BodyID Body;
			const TerrainData* Data = nullptr;
			uint64_t Version = 0;
			glm::mat4 Transform { 1.0f };
			float Size = 0.0f;
		};
		std::unordered_map<UUID, TerrainBody> TerrainBodies;
		// Path meshes' bodies, with the build and transform each was made from.
		struct PathMeshBody
		{
			JPH::BodyID Body;
			uint64_t Version = 0;
			glm::mat4 Transform { 1.0f };
		};
		std::unordered_map<UUID, PathMeshBody> PathMeshBodies;
		// A Voxel Terrain's static bodies, one per chunk with a surface (empty IDs for chunks without), each
		// built from that chunk's mesh, so digging rebuilds only the chunks it touched.
		struct VoxelChunkBody
		{
			JPH::BodyID Body;
			uint64_t Build = 0;		// VoxelRenderData::GetChunkBuild of the mesh it was made from
		};
		struct VoxelBodies
		{
			std::vector<VoxelChunkBody> Chunks;
			glm::mat4 Transform { 1.0f };
		};
		std::unordered_map<UUID, VoxelBodies> VoxelTerrainBodies;
		// Bodies with a mesh collider: the mesh and its version their shape was built from, so a mesh a script
		// changes (RuntimeMeshes.h), or a Mesh Renderer given another mesh, gets its shape built again.
		struct MeshColliderSource
		{
			uint64_t SourceID = 0;	// Mesh::GetID, 0 for none
			uint64_t Version = 0;
		};
		std::unordered_map<UUID, MeshColliderSource> MeshColliderSources;
		std::unordered_map<UUID, glm::mat4> LastStaticTransforms;
		// A dynamic body's world pose before its last step and after it. While they differ it moved in the
		// last step, and InterpolatePoses shows it between them.
		struct Pose
		{
			glm::vec3 Position { 0.0f };
			glm::quat Rotation { 1.0f, 0.0f, 0.0f, 0.0f };
			bool operator==(const Pose&) const = default;
		};
		struct Interpolation
		{
			Pose Previous;
			Pose Current;
			bool Moving() const { return !(Previous == Current); }
		};
		std::unordered_map<UUID, Interpolation> Interpolations;

		// Joints, by the entity whose JointComponent made them.
		struct JointRecord
		{
			JPH::Ref<JPH::TwoBodyConstraint> Constraint;
			JointType Type = JointType::Hinge;
			UUID Connected = 0;			// 0: the world
			uint64_t NoCollidePair = 0;	// The pair JoinedPairFilter keeps apart, 0 for none
			float HingeInertia = 0.0f;	// Hinge: how hard the joined bodies are to turn about it, for its motor
		};
		std::unordered_map<UUID, JointRecord> Joints;
		// Joints that can't be made as set up (said once in the log), until ApplyJointSettings.
		std::unordered_set<UUID> FailedJoints;
		JPH::Ref<JoinedPairFilter> PairFilter = new JoinedPairFilter();
		std::unordered_map<UUID, uint32_t> SubGroups;
		uint32_t NextSubGroup = 0;

		// Ragdolls, by the entity they belong to.
		struct RagdollRecord
		{
			std::vector<JPH::BodyID> Bodies;
			std::vector<JPH::Ref<JPH::TwoBodyConstraint>> Constraints;
			std::vector<uint64_t> NoCollidePairs;
			std::vector<Pose> Previous;		// Each part before the last step and after it
			std::vector<Pose> Current;
		};
		std::unordered_map<UUID, RagdollRecord> Ragdolls;
		std::unordered_set<uint32_t> RagdollBodies;	// Their bodies, which send no collision events

		// Debris chunks' bodies, by the number the scene knows each by, and each owner's numbers.
		struct DebrisRecord
		{
			JPH::BodyID Body;
			UUID Owner = 0;
			Pose Previous;		// Before the last step and after it
			Pose Current;
		};
		std::unordered_map<uint64_t, DebrisRecord> Debris;
		std::unordered_map<UUID, std::vector<uint64_t>> DebrisByOwner;
		uint64_t NextDebris = 1;

		// Character controllers, by their entity.
		struct CharacterRecord
		{
			JPH::Ref<JPH::CharacterVirtual> Character;
			CharacterControllerComponent Settings;	// What it was made from; a change makes it again
			glm::vec3 Scale { 1.0f };
			glm::vec3 ShapeOffset { 0.0f };		// From the entity's origin to the capsule's middle
			glm::vec3 Previous { 0.0f };		// The entity's position before the last step and after it
			glm::vec3 Current { 0.0f };
			std::unordered_set<UUID> Touching;	// What it touched after the last step
		};
		std::unordered_map<UUID, CharacterRecord> Characters;
		// Their inner bodies: contacts other than triggers come from the characters' own moves instead.
		std::unordered_set<uint32_t> CharacterBodies;
		// Entities whose RigidBody is ignored for their character controller (said once in the log).
		std::unordered_set<UUID> IgnoredBodies;
	};

	void PhysicsWorld::InitializeGlobals()
	{
		if (s_GlobalReferenceCount++ > 0)
			return;
		JPH::RegisterDefaultAllocator();
		JPH::Trace = JoltTrace;
		JPH_IF_ENABLE_ASSERTS(JPH::AssertFailed = JoltAssertFailed;)
		JPH::Factory::sInstance = new JPH::Factory();
		JPH::RegisterTypes();
	}

	void PhysicsWorld::ShutdownGlobals()
	{
		if (--s_GlobalReferenceCount > 0)
			return;
		JPH::UnregisterTypes();
		delete JPH::Factory::sInstance;
		JPH::Factory::sInstance = nullptr;
	}

	PhysicsWorld::PhysicsWorld(Scene& scene)
		: m_Scene(scene)
	{
		InitializeGlobals();

		m_Jolt = CreateScope<JoltState>();
		m_Jolt->TempAllocator = CreateScope<JPH::TempAllocatorImpl>(16 * 1024 * 1024);
		const int threadCount = std::clamp(static_cast<int>(std::thread::hardware_concurrency()) - 1, 1, 4);
		m_Jolt->JobSystem = CreateScope<JPH::JobSystemThreadPool>(JPH::cMaxPhysicsJobs, JPH::cMaxPhysicsBarriers, threadCount);

		constexpr JPH::uint maxBodies = 16384;
		constexpr JPH::uint maxBodyPairs = 16384;
		constexpr JPH::uint maxContactConstraints = 8192;
		m_Jolt->System.Init(maxBodies, 0, maxBodyPairs, maxContactConstraints,
			m_Jolt->BroadPhaseLayers, m_Jolt->ObjectVsBroadPhaseFilter, m_Jolt->ObjectPairFilter);
		m_Jolt->System.SetContactListener(&m_Jolt->Contacts);
		SetGravity(scene.GetSettings().Gravity);
	}

	PhysicsWorld::~PhysicsWorld()
	{
		// A character's inner body goes with it.
		m_Jolt->Characters.clear();
		std::vector<UUID> ragdolls = GetRagdollOwners();
		for (UUID owner : ragdolls)
		{
			if (Entity entity = m_Scene.TryGetEntityByUUID(owner))
				DestroyRagdoll(entity);
		}
		// Constraints go before the bodies they hold.
		for (auto& [owner, record] : m_Jolt->Joints)
			m_Jolt->System.RemoveConstraint(record.Constraint);
		m_Jolt->Joints.clear();
		JPH::BodyInterface& bodies = m_Jolt->System.GetBodyInterface();
		for (const auto& [uuid, bodyID] : m_Jolt->Bodies)
		{
			bodies.RemoveBody(bodyID);
			bodies.DestroyBody(bodyID);
		}
		m_Jolt->Bodies.clear();
		for (const auto& [owner, terrain] : m_Jolt->TerrainBodies)
		{
			bodies.RemoveBody(terrain.Body);
			bodies.DestroyBody(terrain.Body);
		}
		m_Jolt->TerrainBodies.clear();
		for (const auto& [owner, pathMesh] : m_Jolt->PathMeshBodies)
		{
			bodies.RemoveBody(pathMesh.Body);
			bodies.DestroyBody(pathMesh.Body);
		}
		m_Jolt->PathMeshBodies.clear();
		for (const auto& [owner, voxels] : m_Jolt->VoxelTerrainBodies)
		{
			for (const JoltState::VoxelChunkBody& chunk : voxels.Chunks)
			{
				if (chunk.Body.IsInvalid())
					continue;
				bodies.RemoveBody(chunk.Body);
				bodies.DestroyBody(chunk.Body);
			}
		}
		m_Jolt->VoxelTerrainBodies.clear();
		for (const auto& [number, debris] : m_Jolt->Debris)
		{
			bodies.RemoveBody(debris.Body);
			bodies.DestroyBody(debris.Body);
		}
		m_Jolt->Debris.clear();
		m_Jolt.reset();
		ShutdownGlobals();
	}

	void PhysicsWorld::SyncBodies()
	{
		// An inactive entity has no body: it leaves the simulation when it's turned off, and comes back
		// (afresh, at rest) when it's turned on again.
		std::vector<Entity> pending;
		std::vector<Entity> deactivated;
		auto view = m_Scene.GetAllEntitiesWith<RigidBodyComponent>();
		for (entt::entity handle : view)
		{
			Entity entity(handle, &m_Scene);
			if (m_Scene.IsPendingDestroy(entity))
				continue;
			const bool hasBody = m_Jolt->Bodies.contains(entity.GetUUID());
			// A character controller moves the entity itself; a body would fight it.
			if (entity.HasComponent<CharacterControllerComponent>())
			{
				if (hasBody)
					deactivated.push_back(entity);
				if (m_Jolt->IgnoredBodies.insert(entity.GetUUID()).second)
					BW_CORE_WARN("Physics: '{}' has a Character Controller, so its RigidBody is ignored", entity.GetName());
				continue;
			}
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
		if (!pending.empty())
			m_Jolt->System.OptimizeBroadPhase();
		SyncMeshColliders();
		SyncJoints();

		// Character controllers, like bodies: none while turned off, made afresh when turned on.
		std::vector<UUID> staleCharacters;
		for (const auto& [owner, record] : m_Jolt->Characters)
		{
			Entity entity = m_Scene.TryGetEntityByUUID(owner);
			if (!entity || !entity.HasComponent<CharacterControllerComponent>() || !m_Scene.IsActiveInHierarchy(entity) || m_Scene.IsPendingDestroy(entity))
				staleCharacters.push_back(owner);
		}
		for (UUID owner : staleCharacters)
			DestroyCharacter(owner);
		std::vector<Entity> newCharacters;
		for (entt::entity handle : m_Scene.GetAllEntitiesWith<CharacterControllerComponent>())
		{
			Entity entity(handle, &m_Scene);
			if (!m_Jolt->Characters.contains(entity.GetUUID()) && m_Scene.IsActiveInHierarchy(entity) && !m_Scene.IsPendingDestroy(entity))
				newCharacters.push_back(entity);
		}
		for (Entity entity : newCharacters)
			CreateCharacter(entity);

		SyncTerrains();
		SyncVoxelTerrains();
		SyncPathMeshes();
	}

	void PhysicsWorld::SyncMeshColliders()
	{
		JPH::BodyInterface& bodies = m_Jolt->System.GetBodyInterface();
		for (auto& [owner, source] : m_Jolt->MeshColliderSources)
		{
			Entity entity = m_Scene.TryGetEntityByUUID(owner);
			const auto* meshRenderer = entity ? entity.TryGetComponent<MeshRendererComponent>() : nullptr;
			const Mesh* mesh = meshRenderer ? meshRenderer->RuntimeMesh.get() : nullptr;
			if ((mesh ? mesh->GetID() : 0) == source.SourceID && (!mesh || mesh->GetVersion() == source.Version))
				continue;
			const auto body = m_Jolt->Bodies.find(owner);
			if (body == m_Jolt->Bodies.end())
				continue;

			glm::vec3 translation(0.0f), scale(1.0f);
			glm::quat rotation(1.0f, 0.0f, 0.0f, 0.0f);
			if (!Math::DecomposeTransform(m_Scene.GetWorldTransform(entity), translation, rotation, scale))
				continue;
			const RigidBodyComponent& rigidBody = entity.GetComponent<RigidBodyComponent>();
			// Mesh colliders are for static bodies only, which CreateBody already said.
			if (rigidBody.Type != RigidBodyType::Static)
			{
				source = { mesh ? mesh->GetID() : 0, mesh ? mesh->GetVersion() : 0 };
				continue;
			}
			const Mesh* built = nullptr;
			JPH::ShapeRefC shape = BuildBodyShape(entity, rigidBody, glm::abs(scale), false, built);
			// The body stays, so what touches it keeps touching (no exit and enter again). With no triangles
			// left it gets the stand-in until the mesh has some again.
			if (!shape)
				shape = MakeStandInShape();
			const JPH::AABox before = bodies.GetTransformedShape(body->second).GetWorldSpaceBounds();
			bodies.SetShape(body->second, shape, false, JPH::EActivation::DontActivate);
			// A sleeping body resting on the old shape, or in the way of the new one, wakes to find out.
			JPH::AABox around = bodies.GetTransformedShape(body->second).GetWorldSpaceBounds();
			around.Encapsulate(before);
			around.ExpandBy(JPH::Vec3::sReplicate(0.1f));
			bodies.ActivateBodiesInAABox(around, {}, {});
			source = { built ? built->GetID() : 0, built ? built->GetVersion() : 0 };
		}
	}

	void PhysicsWorld::SyncPathMeshes()
	{
		std::vector<UUID> stale;
		for (const auto& [owner, record] : m_Jolt->PathMeshBodies)
		{
			Entity entity = m_Scene.TryGetEntityByUUID(owner);
			const PathMeshComponent* pathMesh = entity ? entity.TryGetComponent<PathMeshComponent>() : nullptr;
			if (!pathMesh || !pathMesh->Collider || !pathMesh->RuntimeMesh || !m_Scene.IsActiveInHierarchy(entity) || m_Scene.IsPendingDestroy(entity))
				stale.push_back(owner);
		}
		for (UUID owner : stale)
			DestroyPathMeshBody(owner);

		std::vector<Entity> owners;
		for (entt::entity handle : m_Scene.GetAllEntitiesWith<PathMeshComponent>())
			owners.emplace_back(handle, &m_Scene);
		bool added = false;
		for (Entity entity : owners)
		{
			const PathMeshComponent& pathMesh = entity.GetComponent<PathMeshComponent>();
			if (!pathMesh.Collider || !pathMesh.RuntimeMesh || !m_Scene.IsActiveInHierarchy(entity) || m_Scene.IsPendingDestroy(entity))
				continue;
			const glm::mat4 world = m_Scene.GetWorldTransform(entity);
			if (auto existing = m_Jolt->PathMeshBodies.find(entity.GetUUID()); existing != m_Jolt->PathMeshBodies.end())
			{
				if (existing->second.Version == pathMesh.RuntimeVersion && existing->second.Transform == world)
					continue;
				DestroyPathMeshBody(entity.GetUUID());
			}

			glm::vec3 translation(0.0f), scale(1.0f);
			glm::quat rotation(1.0f, 0.0f, 0.0f, 0.0f);
			if (!Math::DecomposeTransform(world, translation, rotation, scale))
			{
				BW_CORE_ERROR("Physics: path mesh '{}' has a degenerate transform; it has no collision", entity.GetName());
				continue;
			}
			const Mesh& mesh = *pathMesh.RuntimeMesh;
			JPH::VertexList vertices;
			JPH::IndexedTriangleList triangles;
			for (const Submesh& submesh : mesh.GetSubmeshes())
			{
				const JPH::uint32 baseVertex = static_cast<JPH::uint32>(vertices.size());
				for (uint32_t i = 0; i < submesh.VertexCount; i++)
				{
					const glm::vec3 position = mesh.GetVertices()[submesh.BaseVertex + i].Position * glm::abs(scale);
					vertices.push_back(JPH::Float3(position.x, position.y, position.z));
				}
				for (uint32_t i = 0; i + 2 < submesh.IndexCount; i += 3)
				{
					const auto& indices = mesh.GetIndices();
					triangles.push_back(JPH::IndexedTriangle(baseVertex + indices[submesh.BaseIndex + i],
						baseVertex + indices[submesh.BaseIndex + i + 1], baseVertex + indices[submesh.BaseIndex + i + 2]));
				}
			}
			if (triangles.empty())
				continue;
			JPH::ShapeSettings::ShapeResult result = JPH::MeshShapeSettings(std::move(vertices), std::move(triangles)).Create();
			if (result.HasError())
			{
				BW_CORE_ERROR("Physics: path mesh '{}': {}", entity.GetName(), result.GetError().c_str());
				continue;
			}
			JPH::BodyCreationSettings settings(result.Get(), JPH::RVec3(translation.x, translation.y, translation.z), ToJolt(rotation),
				JPH::EMotionType::Static, Layers::NonMoving);
			settings.mUserData = static_cast<uint64_t>(entity.GetUUID());
			settings.mFriction = 0.8f;
			const JPH::BodyID body = m_Jolt->System.GetBodyInterface().CreateAndAddBody(settings, JPH::EActivation::DontActivate);
			if (body.IsInvalid())
			{
				BW_CORE_ERROR("Physics: body limit reached; path mesh '{}' has no collision", entity.GetName());
				continue;
			}
			m_Jolt->PathMeshBodies[entity.GetUUID()] = { body, pathMesh.RuntimeVersion, world };
			added = true;
		}
		if (added)
			m_Jolt->System.OptimizeBroadPhase();
	}

	void PhysicsWorld::SyncVoxelTerrains()
	{
		JPH::BodyInterface& bodies = m_Jolt->System.GetBodyInterface();
		auto destroyChunk = [&](JoltState::VoxelChunkBody& chunk)
		{
			if (chunk.Body.IsInvalid())
				return;
			m_Jolt->Contacts.ForgetBody(chunk.Body);
			bodies.RemoveBody(chunk.Body);
			bodies.DestroyBody(chunk.Body);
			chunk = {};
		};

		std::vector<UUID> stale;
		for (auto& [owner, record] : m_Jolt->VoxelTerrainBodies)
		{
			Entity entity = m_Scene.TryGetEntityByUUID(owner);
			const VoxelTerrainComponent* terrain = entity ? entity.TryGetComponent<VoxelTerrainComponent>() : nullptr;
			if (!terrain || !terrain->Collision || !terrain->RuntimeRender || !m_Scene.IsActiveInHierarchy(entity) || m_Scene.IsPendingDestroy(entity))
				stale.push_back(owner);
		}
		for (UUID owner : stale)
		{
			for (JoltState::VoxelChunkBody& chunk : m_Jolt->VoxelTerrainBodies[owner].Chunks)
				destroyChunk(chunk);
			m_Jolt->VoxelTerrainBodies.erase(owner);
		}

		std::vector<Entity> terrains;
		for (entt::entity handle : m_Scene.GetAllEntitiesWith<VoxelTerrainComponent>())
			terrains.emplace_back(handle, &m_Scene);
		size_t added = 0;
		for (Entity entity : terrains)
		{
			const VoxelTerrainComponent& terrain = entity.GetComponent<VoxelTerrainComponent>();
			if (!terrain.Collision || !terrain.RuntimeRender || !m_Scene.IsActiveInHierarchy(entity) || m_Scene.IsPendingDestroy(entity))
				continue;
			const glm::mat4 world = m_Scene.GetWorldTransform(entity);
			JoltState::VoxelBodies& record = m_Jolt->VoxelTerrainBodies[entity.GetUUID()];
			const VoxelRenderData& render = *terrain.RuntimeRender;
			// Moved: every chunk again (a chunk's triangles are in the terrain's own space, scaled).
			if (record.Transform != world)
			{
				for (JoltState::VoxelChunkBody& chunk : record.Chunks)
					destroyChunk(chunk);
				record.Transform = world;
			}
			for (size_t i = render.GetChunkCount(); i < record.Chunks.size(); i++)
				destroyChunk(record.Chunks[i]);
			record.Chunks.resize(render.GetChunkCount());

			glm::vec3 translation(0.0f), scale(1.0f);
			glm::quat rotation(1.0f, 0.0f, 0.0f, 0.0f);
			if (!Math::DecomposeTransform(world, translation, rotation, scale))
				continue;
			scale = glm::abs(scale);
			for (size_t index = 0; index < record.Chunks.size(); index++)
			{
				JoltState::VoxelChunkBody& chunk = record.Chunks[index];
				const Ref<Mesh>& mesh = render.GetChunkMesh(static_cast<int>(index));
				const uint64_t build = render.GetChunkBuild(static_cast<int>(index));
				const bool upToDate = mesh ? chunk.Build == build && !chunk.Body.IsInvalid() : chunk.Body.IsInvalid();
				if (upToDate)
					continue;
				destroyChunk(chunk);
				if (!mesh)
					continue;

				JPH::VertexList vertices;
				JPH::IndexedTriangleList triangles;
				for (const Submesh& submesh : mesh->GetSubmeshes())
				{
					const JPH::uint32 baseVertex = static_cast<JPH::uint32>(vertices.size());
					for (uint32_t i = 0; i < submesh.VertexCount; i++)
					{
						const glm::vec3 position = mesh->GetVertices()[submesh.BaseVertex + i].Position * scale;
						vertices.push_back(JPH::Float3(position.x, position.y, position.z));
					}
					const auto& indices = mesh->GetIndices();
					for (uint32_t i = 0; i + 2 < submesh.IndexCount; i += 3)
						triangles.push_back(JPH::IndexedTriangle(baseVertex + indices[submesh.BaseIndex + i],
							baseVertex + indices[submesh.BaseIndex + i + 1], baseVertex + indices[submesh.BaseIndex + i + 2]));
				}
				if (triangles.empty())
					continue;
				JPH::ShapeSettings::ShapeResult result = JPH::MeshShapeSettings(std::move(vertices), std::move(triangles)).Create();
				if (result.HasError())
				{
					BW_CORE_ERROR("Physics: voxel terrain '{}': {}", entity.GetName(), result.GetError().c_str());
					continue;
				}
				JPH::BodyCreationSettings settings(result.Get(), JPH::RVec3(translation.x, translation.y, translation.z), ToJolt(rotation),
					JPH::EMotionType::Static, Layers::NonMoving);
				settings.mUserData = static_cast<uint64_t>(entity.GetUUID());
				settings.mFriction = 0.8f;
				const JPH::BodyID body = bodies.CreateAndAddBody(settings, JPH::EActivation::DontActivate);
				if (body.IsInvalid())
				{
					BW_CORE_ERROR("Physics: body limit reached; part of voxel terrain '{}' has no collision", entity.GetName());
					continue;
				}
				chunk = { body, build };
				added++;
				// Something asleep where the chunk changed wakes to find out (fell into a hole, pushed up).
				JPH::AABox around = bodies.GetTransformedShape(body).GetWorldSpaceBounds();
				around.ExpandBy(JPH::Vec3::sReplicate(0.1f));
				bodies.ActivateBodiesInAABox(around, {}, {});
			}
		}
		// Many new bodies at once (a terrain's first build) are worth sorting the broad phase for; a few
		// rebuilt chunks from digging aren't.
		if (added > 16)
			m_Jolt->System.OptimizeBroadPhase();
	}

	void PhysicsWorld::DestroyPathMeshBody(UUID owner)
	{
		auto it = m_Jolt->PathMeshBodies.find(owner);
		if (it == m_Jolt->PathMeshBodies.end())
			return;
		JPH::BodyInterface& bodies = m_Jolt->System.GetBodyInterface();
		m_Jolt->Contacts.ForgetBody(it->second.Body);
		bodies.RemoveBody(it->second.Body);
		bodies.DestroyBody(it->second.Body);
		m_Jolt->PathMeshBodies.erase(it);
	}

	void PhysicsWorld::SyncTerrains()
	{
		std::vector<UUID> stale;
		for (const auto& [owner, record] : m_Jolt->TerrainBodies)
		{
			Entity entity = m_Scene.TryGetEntityByUUID(owner);
			const TerrainComponent* terrain = entity ? entity.TryGetComponent<TerrainComponent>() : nullptr;
			if (!terrain || !terrain->Collision || !m_Scene.IsActiveInHierarchy(entity) || m_Scene.IsPendingDestroy(entity))
				stale.push_back(owner);
		}
		for (UUID owner : stale)
			DestroyTerrainBody(owner);

		std::vector<Entity> terrains;
		for (entt::entity handle : m_Scene.GetAllEntitiesWith<TerrainComponent>())
			terrains.emplace_back(handle, &m_Scene);
		bool added = false;
		for (Entity entity : terrains)
		{
			const TerrainComponent& terrain = entity.GetComponent<TerrainComponent>();
			if (!terrain.Collision || !m_Scene.IsActiveInHierarchy(entity) || m_Scene.IsPendingDestroy(entity))
				continue;
			const TerrainData* data = m_Scene.GetTerrainData(entity);
			const glm::mat4 world = m_Scene.GetWorldTransform(entity);
			auto existing = m_Jolt->TerrainBodies.find(entity.GetUUID());
			if (existing != m_Jolt->TerrainBodies.end())
			{
				const JoltState::TerrainBody& record = existing->second;
				if (record.Data == data && record.Version == data->GetVersion() && record.Transform == world && record.Size == terrain.Size)
					continue;
				DestroyTerrainBody(entity.GetUUID());
			}

			glm::vec3 translation(0.0f), scale(1.0f);
			glm::quat rotation(1.0f, 0.0f, 0.0f, 0.0f);
			if (!Math::DecomposeTransform(world, translation, rotation, scale))
			{
				BW_CORE_ERROR("Physics: terrain '{}' has a degenerate transform; it has no collision", entity.GetName());
				continue;
			}
			scale = glm::abs(scale);

			// In chunks of 64 cells: a height field where the chunk is whole, a mesh of its triangles where
			// it has holes, so collision matches the drawn ground cell for cell.
			const uint32_t resolution = data->GetResolution();
			const float cellSize = terrain.GetCellSize(resolution);
			const float half = terrain.Size * 0.5f;
			constexpr uint32_t chunkCells = 64;
			JPH::StaticCompoundShapeSettings compound;
			std::vector<JPH::ShapeRefC> shapes;
			for (uint32_t firstZ = 0; firstZ < resolution; firstZ += chunkCells)
			{
				for (uint32_t firstX = 0; firstX < resolution; firstX += chunkCells)
				{
					const uint32_t cellsX = std::min(chunkCells, resolution - firstX), cellsZ = std::min(chunkCells, resolution - firstZ);
					bool holes = false;
					for (uint32_t z = 0; z < cellsZ && !holes; z++)
						for (uint32_t x = 0; x < cellsX && !holes; x++)
							holes = data->IsHole(firstX + x, firstZ + z);
					const glm::vec3 origin = glm::vec3(static_cast<float>(firstX) * cellSize - half, 0.0f, static_cast<float>(firstZ) * cellSize - half) * scale;

					JPH::ShapeSettings::ShapeResult result;
					if (!holes && cellsX == cellsZ)
					{
						const uint32_t samples = cellsX + 1;
						std::vector<float> heights(static_cast<size_t>(samples) * samples);
						for (uint32_t z = 0; z < samples; z++)
							for (uint32_t x = 0; x < samples; x++)
								heights[static_cast<size_t>(z) * samples + x] = data->GetHeight(firstX + x, firstZ + z);
						result = JPH::HeightFieldShapeSettings(heights.data(), ToJolt(origin),
							JPH::Vec3(cellSize * scale.x, scale.y, cellSize * scale.z), samples).Create();
					}
					else
					{
						JPH::VertexList vertices;
						JPH::IndexedTriangleList triangles;
						for (uint32_t z = 0; z <= cellsZ; z++)
						{
							for (uint32_t x = 0; x <= cellsX; x++)
							{
								const glm::vec3 position = origin + glm::vec3(static_cast<float>(x) * cellSize, data->GetHeight(firstX + x, firstZ + z), static_cast<float>(z) * cellSize) * scale;
								vertices.push_back(JPH::Float3(position.x, position.y, position.z));
							}
						}
						const uint32_t stride = cellsX + 1;
						for (uint32_t z = 0; z < cellsZ; z++)
						{
							for (uint32_t x = 0; x < cellsX; x++)
							{
								if (data->IsHole(firstX + x, firstZ + z))
									continue;
								const uint32_t a = z * stride + x, b = a + stride;
								triangles.push_back(JPH::IndexedTriangle(a, b, b + 1));
								triangles.push_back(JPH::IndexedTriangle(a, b + 1, a + 1));
							}
						}
						if (triangles.empty())
							continue;
						result = JPH::MeshShapeSettings(std::move(vertices), std::move(triangles)).Create();
					}
					if (result.HasError())
					{
						BW_CORE_ERROR("Physics: terrain '{}': {}", entity.GetName(), result.GetError().c_str());
						continue;
					}
					shapes.push_back(result.Get());
				}
			}
			if (shapes.empty())
				continue;
			JPH::ShapeRefC shape = shapes.front();
			if (shapes.size() > 1)
			{
				for (const JPH::ShapeRefC& part : shapes)
					compound.AddShape(JPH::Vec3::sZero(), JPH::Quat::sIdentity(), part);
				JPH::ShapeSettings::ShapeResult result = compound.Create();
				if (result.HasError())
				{
					BW_CORE_ERROR("Physics: terrain '{}': {}", entity.GetName(), result.GetError().c_str());
					continue;
				}
				shape = result.Get();
			}

			JPH::BodyCreationSettings settings(shape, JPH::RVec3(translation.x, translation.y, translation.z), ToJolt(rotation),
				JPH::EMotionType::Static, Layers::NonMoving);
			settings.mUserData = static_cast<uint64_t>(entity.GetUUID());
			settings.mFriction = 0.8f;
			const JPH::BodyID body = m_Jolt->System.GetBodyInterface().CreateAndAddBody(settings, JPH::EActivation::DontActivate);
			if (body.IsInvalid())
			{
				BW_CORE_ERROR("Physics: body limit reached; terrain '{}' has no collision", entity.GetName());
				continue;
			}
			m_Jolt->TerrainBodies[entity.GetUUID()] = { body, data, data->GetVersion(), world, terrain.Size };
			added = true;
		}
		if (added)
			m_Jolt->System.OptimizeBroadPhase();
	}

	void PhysicsWorld::DestroyTerrainBody(UUID owner)
	{
		auto it = m_Jolt->TerrainBodies.find(owner);
		if (it == m_Jolt->TerrainBodies.end())
			return;
		JPH::BodyInterface& bodies = m_Jolt->System.GetBodyInterface();
		m_Jolt->Contacts.ForgetBody(it->second.Body);
		bodies.RemoveBody(it->second.Body);
		bodies.DestroyBody(it->second.Body);
		m_Jolt->TerrainBodies.erase(it);
	}

	void PhysicsWorld::CreateBody(Entity entity)
	{
		RigidBodyComponent& rigidBody = entity.GetComponent<RigidBodyComponent>();

		glm::vec3 translation(0.0f), scale(1.0f);
		glm::quat rotation(1.0f, 0.0f, 0.0f, 0.0f);
		if (!Math::DecomposeTransform(m_Scene.GetWorldTransform(entity), translation, rotation, scale))
		{
			BW_CORE_ERROR("Physics: entity '{}' has a degenerate transform; no body created", entity.GetName());
			return;
		}
		scale = glm::abs(scale);

		// A script's mesh may have no triangles yet: its body waits with a stand-in shape, and gets the mesh's
		// shape when the script builds it (SyncMeshColliders).
		const auto* meshRenderer = entity.TryGetComponent<MeshRendererComponent>();
		const bool scriptMesh = rigidBody.Type == RigidBodyType::Static && entity.HasComponent<MeshColliderComponent>()
			&& meshRenderer && RuntimeMeshes::IsPath(meshRenderer->MeshPath);
		const Mesh* collisionMesh = nullptr;
		JPH::ShapeRefC shape = BuildBodyShape(entity, rigidBody, scale, !scriptMesh, collisionMesh);
		if (!shape && scriptMesh)
			shape = MakeStandInShape();
		if (!shape)
			return;

		JPH::EMotionType motionType = JPH::EMotionType::Dynamic;
		if (rigidBody.Type == RigidBodyType::Static)
			motionType = JPH::EMotionType::Static;
		else if (rigidBody.Type == RigidBodyType::Kinematic)
			motionType = JPH::EMotionType::Kinematic;

		const JPH::ObjectLayer layer = rigidBody.Type == RigidBodyType::Static ? Layers::NonMoving : Layers::Moving;
		JPH::BodyCreationSettings settings(shape, JPH::RVec3(translation.x, translation.y, translation.z), ToJolt(rotation), motionType, layer);
		settings.mFriction = rigidBody.Friction;
		settings.mRestitution = rigidBody.Restitution;
		settings.mLinearDamping = rigidBody.LinearDamping;
		settings.mAngularDamping = rigidBody.AngularDamping;
		settings.mGravityFactor = rigidBody.GravityScale;
		settings.mIsSensor = rigidBody.IsTrigger;
		settings.mUserData = static_cast<uint64_t>(entity.GetUUID());
		auto [subGroup, newSubGroup] = m_Jolt->SubGroups.try_emplace(entity.GetUUID(), m_Jolt->NextSubGroup);
		if (newSubGroup)
			m_Jolt->NextSubGroup++;
		settings.mCollisionGroup = JPH::CollisionGroup(m_Jolt->PairFilter, 0, subGroup->second);
		if (rigidBody.IsTrigger && motionType != JPH::EMotionType::Dynamic)
			settings.mCollideKinematicVsNonDynamic = true;
		if (rigidBody.ContinuousCollision)
			settings.mMotionQuality = JPH::EMotionQuality::LinearCast;

		if (motionType == JPH::EMotionType::Dynamic)
		{
			settings.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
			settings.mMassPropertiesOverride.mMass = std::max(rigidBody.Mass, 0.001f);

			JPH::EAllowedDOFs dofs = JPH::EAllowedDOFs::All;
			if (rigidBody.LockRotationX) dofs &= ~JPH::EAllowedDOFs::RotationX;
			if (rigidBody.LockRotationY) dofs &= ~JPH::EAllowedDOFs::RotationY;
			if (rigidBody.LockRotationZ) dofs &= ~JPH::EAllowedDOFs::RotationZ;
			settings.mAllowedDOFs = dofs;
		}

		JPH::BodyInterface& bodies = m_Jolt->System.GetBodyInterface();
		const JPH::BodyID bodyID = bodies.CreateAndAddBody(settings,
			motionType == JPH::EMotionType::Static ? JPH::EActivation::DontActivate : JPH::EActivation::Activate);
		if (bodyID.IsInvalid())
		{
			BW_CORE_ERROR("Physics: body limit reached; '{}' was not added", entity.GetName());
			return;
		}

		rigidBody.RuntimeBodyID = bodyID.GetIndexAndSequenceNumber();
		m_Jolt->Bodies[entity.GetUUID()] = bodyID;
		if (entity.HasComponent<MeshColliderComponent>())
			m_Jolt->MeshColliderSources[entity.GetUUID()] = { collisionMesh ? collisionMesh->GetID() : 0, collisionMesh ? collisionMesh->GetVersion() : 0 };
		// A joint that waited for this body (a script added the RigidBody during play) is tried again.
		std::erase_if(m_Jolt->FailedJoints, [&](UUID owner)
		{
			if (owner == entity.GetUUID())
				return true;
			Entity failed = m_Scene.TryGetEntityByUUID(owner);
			return failed && failed.HasComponent<JointComponent>() && failed.GetComponent<JointComponent>().ConnectedEntity == entity.GetUUID();
		});
		if (motionType == JPH::EMotionType::Static)
			m_Jolt->LastStaticTransforms[entity.GetUUID()] = m_Scene.GetWorldTransform(entity);
	}

	void PhysicsWorld::DestroyBody(Entity entity)
	{
		DestroyRagdoll(entity);
		DestroyCharacter(entity.GetUUID());
		auto it = m_Jolt->Bodies.find(entity.GetUUID());
		if (it == m_Jolt->Bodies.end())
			return;

		// Its joints, and the joints that hold it, go first; they come back with the body.
		std::vector<UUID> joints;
		for (const auto& [owner, record] : m_Jolt->Joints)
		{
			if (owner == it->first || record.Connected == it->first)
				joints.push_back(owner);
		}
		for (UUID owner : joints)
			DestroyJoint(owner);

		JPH::BodyInterface& bodies = m_Jolt->System.GetBodyInterface();
		m_Jolt->Contacts.ForgetBody(it->second);
		bodies.RemoveBody(it->second);
		bodies.DestroyBody(it->second);
		m_Jolt->LastStaticTransforms.erase(it->first);
		m_Jolt->Interpolations.erase(it->first);
		m_Jolt->MeshColliderSources.erase(it->first);
		m_Jolt->Bodies.erase(it);

		if (auto* rigidBody = entity.TryGetComponent<RigidBodyComponent>())
			rigidBody->RuntimeBodyID = 0xFFFFFFFF;
	}

	void PhysicsWorld::Step(float timestep)
	{
		JPH::BodyInterface& bodies = m_Jolt->System.GetBodyInterface();

		// Script-driven motion of kinematic and static bodies.
		for (const auto& [uuid, bodyID] : m_Jolt->Bodies)
		{
			Entity entity = m_Scene.TryGetEntityByUUID(uuid);
			if (!entity)
				continue;
			const RigidBodyComponent& rigidBody = entity.GetComponent<RigidBodyComponent>();
			if (rigidBody.Type == RigidBodyType::Dynamic)
				continue;

			const glm::mat4 worldTransform = m_Scene.GetWorldTransform(entity);
			glm::vec3 translation(0.0f), scale(1.0f);
			glm::quat rotation(1.0f, 0.0f, 0.0f, 0.0f);
			if (!Math::DecomposeTransform(worldTransform, translation, rotation, scale))
				continue;

			if (rigidBody.Type == RigidBodyType::Kinematic)
			{
				bodies.MoveKinematic(bodyID, JPH::RVec3(translation.x, translation.y, translation.z), ToJolt(rotation), timestep);
			}
			else
			{
				glm::mat4& last = m_Jolt->LastStaticTransforms[uuid];
				if (last != worldTransform)
				{
					bodies.SetPositionAndRotation(bodyID, JPH::RVec3(translation.x, translation.y, translation.z), ToJolt(rotation), JPH::EActivation::DontActivate);
					last = worldTransform;
				}
			}
		}

		// Characters move before the bodies step: a platform's velocity is set by now, and what a character
		// pushes moves in this step.
		std::vector<ContactEvent> characterEvents;
		StepCharacters(timestep, characterEvents);

		const JPH::EPhysicsUpdateError error = m_Jolt->System.Update(timestep, 1, m_Jolt->TempAllocator.get(), m_Jolt->JobSystem.get());
		if (error != JPH::EPhysicsUpdateError::None)
			BW_CORE_WARN("Physics: update reported error flags {}", static_cast<uint32_t>(error));
		BreakOverloadedJoints(timestep);
		m_Jolt->Contacts.ResolveEnds(bodies);

		// Write simulated transforms back to the entities.
		for (const auto& [uuid, bodyID] : m_Jolt->Bodies)
		{
			Entity entity = m_Scene.TryGetEntityByUUID(uuid);
			if (!entity || entity.GetComponent<RigidBodyComponent>().Type != RigidBodyType::Dynamic)
				continue;
			if (!bodies.IsActive(bodyID))
				continue;

			JPH::RVec3 position;
			JPH::Quat rotation;
			bodies.GetPositionAndRotation(bodyID, position, rotation);

			glm::vec3 currentTranslation(0.0f), scale(1.0f);
			glm::quat currentRotation(1.0f, 0.0f, 0.0f, 0.0f);
			Math::DecomposeTransform(m_Scene.GetWorldTransform(entity), currentTranslation, currentRotation, scale);
			const JoltState::Pose pose { glm::vec3(position.GetX(), position.GetY(), position.GetZ()), FromJolt(rotation) };
			const glm::mat4 world = Math::ComposeTransform(pose.Position, pose.Rotation, scale);
			m_Scene.SetWorldTransform(entity, world);

			// Before this step it was where the entity stood (physics' own pose: RestoreSimulatedPoses ran).
			auto [interpolation, added] = m_Jolt->Interpolations.try_emplace(uuid);
			interpolation->second.Previous = added ? JoltState::Pose { currentTranslation, currentRotation } : interpolation->second.Current;
			interpolation->second.Current = pose;
		}
		// A body that went to sleep this step stays where it stopped.
		for (auto& [uuid, interpolation] : m_Jolt->Interpolations)
		{
			auto body = m_Jolt->Bodies.find(uuid);
			if (body == m_Jolt->Bodies.end() || !bodies.IsActive(body->second))
				interpolation.Previous = interpolation.Current;
		}

		// Where each ragdoll's parts were before this step and are now.
		for (auto& [owner, ragdoll] : m_Jolt->Ragdolls)
		{
			ragdoll.Previous = ragdoll.Current;
			for (size_t part = 0; part < ragdoll.Bodies.size(); part++)
			{
				JPH::RVec3 position;
				JPH::Quat rotation;
				bodies.GetPositionAndRotation(ragdoll.Bodies[part], position, rotation);
				ragdoll.Current[part] = { glm::vec3(position.GetX(), position.GetY(), position.GetZ()), FromJolt(rotation) };
			}
		}

		for (auto& [number, debris] : m_Jolt->Debris)
		{
			debris.Previous = debris.Current;
			if (!bodies.IsActive(debris.Body))
				continue;
			JPH::RVec3 position;
			JPH::Quat rotation;
			bodies.GetPositionAndRotation(debris.Body, position, rotation);
			debris.Current = { glm::vec3(position.GetX(), position.GetY(), position.GetZ()), FromJolt(rotation) };
		}

		// Translate body pairs into entity events. A ragdoll's parts send none: its entity would hear one
		// for every part that touched something. Nor do debris chunks.
		// A character's touches come from its own move (characterEvents); its inner body only adds triggers.
		m_ContactEvents = std::move(characterEvents);
		for (const ContactListener::PairEvent& pairEvent : m_Jolt->Contacts.TakeEvents())
		{
			if (m_Jolt->RagdollBodies.contains(pairEvent.BodyA.GetIndexAndSequenceNumber()) || m_Jolt->RagdollBodies.contains(pairEvent.BodyB.GetIndexAndSequenceNumber()))
				continue;
			if (m_Jolt->Contacts.IsDebris(pairEvent.BodyA) || m_Jolt->Contacts.IsDebris(pairEvent.BodyB))
				continue;
			if (!pairEvent.IsTrigger && (m_Jolt->CharacterBodies.contains(pairEvent.BodyA.GetIndexAndSequenceNumber())
				|| m_Jolt->CharacterBodies.contains(pairEvent.BodyB.GetIndexAndSequenceNumber())))
				continue;
			ContactEvent event;
			if (pairEvent.IsTrigger)
				event.Type = pairEvent.Begin ? ContactEventType::TriggerEnter : ContactEventType::TriggerExit;
			else
				event.Type = pairEvent.Begin ? ContactEventType::CollisionEnter : ContactEventType::CollisionExit;
			event.EntityA = UUID(bodies.GetUserData(pairEvent.BodyA));
			event.EntityB = UUID(bodies.GetUserData(pairEvent.BodyB));
			if (event.EntityA.IsValid() && event.EntityB.IsValid())
				m_ContactEvents.push_back(event);
		}
	}

	namespace {

		class StaticBroadPhaseFilter final : public JPH::BroadPhaseLayerFilter
		{
		public:
			bool ShouldCollide(JPH::BroadPhaseLayer layer) const override { return layer == BroadPhaseLayers::NonMoving; }
		};

		class StaticObjectFilter final : public JPH::ObjectLayerFilter
		{
		public:
			bool ShouldCollide(JPH::ObjectLayer layer) const override { return layer == Layers::NonMoving; }
		};

		class SolidBodyFilter final : public JPH::BodyFilter
		{
		public:
			explicit SolidBodyFilter(JPH::BodyID ignore) : m_Ignore(ignore) {}
			bool ShouldCollide(const JPH::BodyID& body) const override { return body != m_Ignore; }
			bool ShouldCollideLocked(const JPH::Body& body) const override { return !body.IsSensor(); }
		private:
			JPH::BodyID m_Ignore;
		};

	}

	bool PhysicsWorld::Raycast(const glm::vec3& origin, const glm::vec3& direction, float maxDistance, RaycastHit& outHit, UUID ignore) const
	{
		return CastRay(origin, direction, maxDistance, false, ignore, outHit);
	}

	bool PhysicsWorld::RaycastStatic(const glm::vec3& origin, const glm::vec3& direction, float maxDistance, RaycastHit& outHit, UUID ignore) const
	{
		return CastRay(origin, direction, maxDistance, true, ignore, outHit);
	}

	bool PhysicsWorld::CastRay(const glm::vec3& origin, const glm::vec3& direction, float maxDistance, bool staticOnly, UUID ignore, RaycastHit& outHit) const
	{
		const float length = glm::length(direction);
		if (length < 1e-6f || maxDistance <= 0.0f)
			return false;
		const glm::vec3 normalizedDirection = direction / length;

		JPH::RRayCast ray(JPH::RVec3(origin.x, origin.y, origin.z), ToJolt(normalizedDirection * maxDistance));
		JPH::RayCastResult result;
		JPH::BodyID ignoreBody;
		if (auto it = m_Jolt->Bodies.find(ignore); ignore != 0 && it != m_Jolt->Bodies.end())
			ignoreBody = it->second;
		else if (auto character = m_Jolt->Characters.find(ignore); ignore != 0 && character != m_Jolt->Characters.end())
			ignoreBody = character->second.Character->GetInnerBodyID();
		const JPH::IgnoreSingleBodyFilter skipIgnored(ignoreBody);
		const bool hit = staticOnly
			? m_Jolt->System.GetNarrowPhaseQuery().CastRay(ray, result, StaticBroadPhaseFilter(), StaticObjectFilter(), SolidBodyFilter(ignoreBody))
			: m_Jolt->System.GetNarrowPhaseQuery().CastRay(ray, result, JPH::BroadPhaseLayerFilter(), JPH::ObjectLayerFilter(), skipIgnored);
		if (!hit)
			return false;

		const JPH::RVec3 point = ray.GetPointOnRay(result.mFraction);
		outHit.Point = glm::vec3(point.GetX(), point.GetY(), point.GetZ());
		outHit.Distance = result.mFraction * maxDistance;
		outHit.Entity = UUID(m_Jolt->System.GetBodyInterface().GetUserData(result.mBodyID));

		JPH::BodyLockRead lock(m_Jolt->System.GetBodyLockInterface(), result.mBodyID);
		if (lock.Succeeded())
			outHit.Normal = FromJolt(lock.GetBody().GetWorldSpaceSurfaceNormal(result.mSubShapeID2, point));
		return true;
	}

	namespace {

		// What a shape query passes through: the ignored entity's bodies (they carry its UUID: a character's
		// inner body and a ragdoll's parts too) and, unless asked for, triggers.
		class QueryBodyFilter final : public JPH::BodyFilter
		{
		public:
			QueryBodyFilter(UUID ignore, bool triggers) : m_Ignore(ignore), m_Triggers(triggers) {}
			bool ShouldCollideLocked(const JPH::Body& body) const override
			{
				return (m_Ignore == 0 || UUID(body.GetUserData()) != m_Ignore) && (m_Triggers || !body.IsSensor());
			}
		private:
			UUID m_Ignore;
			bool m_Triggers;
		};

		// The Jolt shape for a query, or null when its sizes aren't usable.
		JPH::RefConst<JPH::Shape> MakeQueryShape(const QueryShape& shape)
		{
			const auto usable = [](float value) { return std::isfinite(value) && value > 0.0f && value < 1.0e5f; };
			switch (shape.Type)
			{
				case QueryShape::Kind::Sphere:
					return usable(shape.Radius) ? new JPH::SphereShape(shape.Radius) : nullptr;
				case QueryShape::Kind::Box:
				{
					const glm::vec3& half = shape.HalfExtents;
					if (!usable(half.x) || !usable(half.y) || !usable(half.z))
						return nullptr;
					// The rounded edges Jolt adds can't be wider than the box.
					const float rounding = std::min(JPH::cDefaultConvexRadius, 0.5f * std::min({ half.x, half.y, half.z }));
					return new JPH::BoxShape(ToJolt(half), rounding);
				}
				case QueryShape::Kind::Capsule:
					if (!usable(shape.Radius) || !std::isfinite(shape.HalfHeight) || shape.HalfHeight < 0.0f)
						return nullptr;
					if (shape.HalfHeight == 0.0f)
						return new JPH::SphereShape(shape.Radius);
					return new JPH::CapsuleShape(shape.HalfHeight, shape.Radius);
			}
			return nullptr;
		}

		bool FiniteVector(const glm::vec3& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }

	}

	bool PhysicsWorld::ShapeCast(const QueryShape& shape, const glm::vec3& origin, const glm::vec3& direction, float maxDistance, RaycastHit& outHit,
		UUID ignore, bool triggers) const
	{
		const float length = glm::length(direction);
		if (!FiniteVector(origin) || !std::isfinite(length) || length < 1e-6f || !std::isfinite(maxDistance) || maxDistance <= 0.0f)
			return false;
		const JPH::RefConst<JPH::Shape> joltShape = MakeQueryShape(shape);
		if (!joltShape)
			return false;
		const glm::vec3 sweep = direction / length * maxDistance;

		const JPH::RVec3 start(origin.x, origin.y, origin.z);
		const JPH::RShapeCast cast = JPH::RShapeCast::sFromWorldTransform(joltShape, JPH::Vec3::sReplicate(1.0f),
			JPH::RMat44::sRotationTranslation(ToJolt(glm::normalize(shape.Rotation)), start), ToJolt(sweep));
		JPH::ShapeCastSettings settings;
		// A shape that starts inside something reports where it's deepest, at distance 0.
		settings.mReturnDeepestPoint = true;
		JPH::ClosestHitCollisionCollector<JPH::CastShapeCollector> collector;
		m_Jolt->System.GetNarrowPhaseQuery().CastShape(cast, settings, start, collector, JPH::BroadPhaseLayerFilter(), JPH::ObjectLayerFilter(),
			QueryBodyFilter(ignore, triggers));
		if (!collector.HadHit())
			return false;

		const JPH::ShapeCastResult& result = collector.mHit;
		const JPH::Vec3 point = result.mContactPointOn2;	// Relative to the start
		outHit.Point = origin + glm::vec3(point.GetX(), point.GetY(), point.GetZ());
		outHit.Distance = result.mFraction * maxDistance;
		outHit.Entity = UUID(m_Jolt->System.GetBodyInterface().GetUserData(result.mBodyID2));
		// The axis points from the cast shape into what it hit; the hit surface faces the other way.
		const JPH::Vec3 axis = result.mPenetrationAxis;
		outHit.Normal = axis.LengthSq() > 1e-12f ? -FromJolt(axis.Normalized()) : -glm::normalize(sweep);
		return true;
	}

	std::vector<UUID> PhysicsWorld::Overlap(const QueryShape& shape, const glm::vec3& center, UUID ignore, bool triggers) const
	{
		std::vector<UUID> entities;
		const JPH::RefConst<JPH::Shape> joltShape = MakeQueryShape(shape);
		if (!joltShape || !FiniteVector(center))
			return entities;

		const JPH::RVec3 at(center.x, center.y, center.z);
		JPH::CollideShapeSettings settings;
		JPH::AllHitCollisionCollector<JPH::CollideShapeCollector> collector;
		m_Jolt->System.GetNarrowPhaseQuery().CollideShape(joltShape, JPH::Vec3::sReplicate(1.0f),
			JPH::RMat44::sRotationTranslation(ToJolt(glm::normalize(shape.Rotation)), at), settings, at, collector,
			JPH::BroadPhaseLayerFilter(), JPH::ObjectLayerFilter(), QueryBodyFilter(ignore, triggers));

		// One entry an entity (a compound or a ragdoll touches with several parts), nearest first.
		std::unordered_map<UUID, float> nearest;
		for (const JPH::CollideShapeResult& hit : collector.mHits)
		{
			const UUID entity(m_Jolt->System.GetBodyInterface().GetUserData(hit.mBodyID2));
			const float distance = hit.mContactPointOn2.Length();	// From the center: points are relative to it
			auto [it, added] = nearest.try_emplace(entity, distance);
			if (!added)
				it->second = std::min(it->second, distance);
		}
		entities.reserve(nearest.size());
		for (const auto& [entity, distance] : nearest)
			entities.push_back(entity);
		std::sort(entities.begin(), entities.end(), [&](UUID a, UUID b)
			{
				const float da = nearest.at(a), db = nearest.at(b);
				return da != db ? da < db : static_cast<uint64_t>(a) < static_cast<uint64_t>(b);
			});
		return entities;
	}

	void PhysicsWorld::SetGravity(const glm::vec3& gravity)
	{
		m_Jolt->System.SetGravity(ToJolt(gravity));
	}

	glm::vec3 PhysicsWorld::GetGravity() const
	{
		return FromJolt(m_Jolt->System.GetGravity());
	}

	bool PhysicsWorld::HasBody(Entity entity) const
	{
		return entity && m_Jolt->Bodies.contains(entity.GetUUID());
	}

	void PhysicsWorld::SyncJoints()
	{
		// Joints whose entity is gone, turned off or no longer has a JointComponent.
		std::vector<UUID> stale;
		for (const auto& [owner, record] : m_Jolt->Joints)
		{
			Entity entity = m_Scene.TryGetEntityByUUID(owner);
			if (!entity || !entity.HasComponent<JointComponent>() || !m_Scene.IsActiveInHierarchy(entity) || m_Scene.IsPendingDestroy(entity))
				stale.push_back(owner);
		}
		for (UUID owner : stale)
			DestroyJoint(owner);
		std::erase_if(m_Jolt->FailedJoints, [&](UUID owner)
		{
			Entity entity = m_Scene.TryGetEntityByUUID(owner);
			return !entity || !entity.HasComponent<JointComponent>();
		});

		std::vector<Entity> pending;
		for (entt::entity handle : m_Scene.GetAllEntitiesWith<JointComponent>())
		{
			Entity entity(handle, &m_Scene);
			const UUID uuid = entity.GetUUID();
			if (m_Jolt->Joints.contains(uuid) || m_Jolt->FailedJoints.contains(uuid) || entity.GetComponent<JointComponent>().RuntimeBroken)
				continue;
			if (!m_Scene.IsActiveInHierarchy(entity) || m_Scene.IsPendingDestroy(entity))
				continue;
			pending.push_back(entity);
		}
		for (Entity entity : pending)
			CreateJoint(entity);
	}

	void PhysicsWorld::CreateJoint(Entity entity)
	{
		const UUID uuid = entity.GetUUID();
		const JointComponent& joint = entity.GetComponent<JointComponent>();
		const auto fail = [&](const std::string& why)
		{
			BW_CORE_WARN("Physics: the joint on '{}' {}", entity.GetName(), why);
			m_Jolt->FailedJoints.insert(uuid);
		};

		auto ownBody = m_Jolt->Bodies.find(uuid);
		if (ownBody == m_Jolt->Bodies.end())
		{
			// A RigidBody that isn't made yet (no collider warns on its own) is waited for.
			if (!entity.HasComponent<RigidBodyComponent>())
				fail("needs a RigidBody on the same entity");
			return;
		}
		Entity connected = joint.ConnectedEntity ? m_Scene.TryGetEntityByUUID(joint.ConnectedEntity) : Entity();
		if (connected == entity)
		{
			fail("is connected to its own entity; pick another or none (the world)");
			return;
		}
		JPH::BodyID otherBody;
		if (connected)
		{
			if (!connected.HasComponent<RigidBodyComponent>())
			{
				fail(fmt::format("is connected to '{}', which has no RigidBody", connected.GetName()));
				return;
			}
			auto it = m_Jolt->Bodies.find(connected.GetUUID());
			if (it == m_Jolt->Bodies.end())
				return;		// Turned off, or not made yet: the joint waits for it.
			otherBody = it->second;
		}
		JPH::BodyInterface& bodies = m_Jolt->System.GetBodyInterface();
		const bool ownMoves = bodies.GetMotionType(ownBody->second) == JPH::EMotionType::Dynamic;
		const bool otherMoves = !otherBody.IsInvalid() && bodies.GetMotionType(otherBody) == JPH::EMotionType::Dynamic;
		if (!ownMoves && !otherMoves)
		{
			fail("joins two bodies that physics doesn't move (Static or Kinematic); one of them must be Dynamic");
			return;
		}

		// Everything in the world, from where the bodies stand now. The connected body (or the world) is
		// Jolt's body 1 and this entity body 2, since Jolt measures a hinge's angle and a slider's position
		// as body 2's from body 1: so they, a motor's target and the limits are this entity's own turn about
		// its axis (counterclockwise looking down it) and slide along it.
		glm::vec3 translation(0.0f), scale(1.0f);
		glm::quat rotation(1.0f, 0.0f, 0.0f, 0.0f);
		const glm::mat4 world = m_Scene.GetWorldTransform(entity);
		Math::DecomposeTransform(world, translation, rotation, scale);
		const glm::vec3 anchor = glm::vec3(world * glm::vec4(joint.Anchor, 1.0f));
		glm::vec3 axis = rotation * joint.Axis;
		axis = glm::length(axis) > 1e-6f ? glm::normalize(axis) : rotation * glm::vec3(0.0f, 1.0f, 0.0f);
		const glm::vec3 square = SquareDirection(axis);
		const auto point = [](const glm::vec3& p) { return JPH::RVec3(p.x, p.y, p.z); };
		const float maxForce = std::clamp(joint.MotorMaxForce, 0.0f, JointComponent::MaxForce);

		JPH::TwoBodyConstraint* constraint = nullptr;
		float hingeInertia = 0.0f;
		switch (joint.Type)
		{
			case JointType::Fixed:
			{
				JPH::FixedConstraintSettings settings;
				settings.mPoint1 = settings.mPoint2 = point(anchor);
				constraint = bodies.CreateConstraint(&settings, otherBody, ownBody->second);
				break;
			}
			case JointType::Hinge:
			{
				JPH::HingeConstraintSettings settings;
				settings.mPoint1 = settings.mPoint2 = point(anchor);
				settings.mHingeAxis1 = settings.mHingeAxis2 = ToJolt(axis);
				settings.mNormalAxis1 = settings.mNormalAxis2 = ToJolt(square);
				if (joint.UseLimits)
				{
					settings.mLimitsMin = glm::radians(std::clamp(joint.MinAngle, -180.0f, 0.0f));
					settings.mLimitsMax = glm::radians(std::clamp(joint.MaxAngle, 0.0f, 180.0f));
				}
				settings.mMotorSettings.SetTorqueLimit(maxForce);
				// Two dynamic bodies turn against each other: the motor sees their reduced inertia.
				const JPH::BodyLockInterface& locks = m_Jolt->System.GetBodyLockInterface();
				const float ownInertia = InertiaAboutAxis(locks, ownBody->second, anchor, axis);
				const float otherInertia = InertiaAboutAxis(locks, otherBody, anchor, axis);
				hingeInertia = ownInertia > 0.0f && otherInertia > 0.0f ? ownInertia * otherInertia / (ownInertia + otherInertia) : ownInertia + otherInertia;
				settings.mMotorSettings.mSpringSettings = HingeMotorSpring(hingeInertia);
				auto* hinge = static_cast<JPH::HingeConstraint*>(bodies.CreateConstraint(&settings, otherBody, ownBody->second));
				if (joint.Motor == JointMotor::Velocity)
				{
					hinge->SetMotorState(JPH::EMotorState::Velocity);
					hinge->SetTargetAngularVelocity(glm::radians(joint.MotorTarget));
				}
				else if (joint.Motor == JointMotor::Position)
				{
					hinge->SetMotorState(JPH::EMotorState::Position);
					hinge->SetTargetAngle(glm::radians(joint.MotorTarget));
				}
				constraint = hinge;
				break;
			}
			case JointType::Ball:
			{
				if (joint.UseLimits)
				{
					JPH::SwingTwistConstraintSettings settings;
					settings.mPosition1 = settings.mPosition2 = point(anchor);
					settings.mTwistAxis1 = settings.mTwistAxis2 = ToJolt(axis);
					settings.mPlaneAxis1 = settings.mPlaneAxis2 = ToJolt(square);
					const float swing = glm::radians(std::clamp(joint.SwingLimit, 0.0f, 180.0f));
					const float twist = glm::radians(std::clamp(joint.TwistLimit, 0.0f, 180.0f));
					settings.mNormalHalfConeAngle = settings.mPlaneHalfConeAngle = swing;
					settings.mTwistMinAngle = -twist;
					settings.mTwistMaxAngle = twist;
					constraint = bodies.CreateConstraint(&settings, otherBody, ownBody->second);
				}
				else
				{
					JPH::PointConstraintSettings settings;
					settings.mPoint1 = settings.mPoint2 = point(anchor);
					constraint = bodies.CreateConstraint(&settings, otherBody, ownBody->second);
				}
				break;
			}
			case JointType::Slider:
			{
				JPH::SliderConstraintSettings settings;
				settings.mPoint1 = settings.mPoint2 = point(anchor);
				settings.mSliderAxis1 = settings.mSliderAxis2 = ToJolt(axis);
				settings.mNormalAxis1 = settings.mNormalAxis2 = ToJolt(square);
				if (joint.UseLimits)
				{
					settings.mLimitsMin = std::min(joint.MinPosition, 0.0f);
					settings.mLimitsMax = std::max(joint.MaxPosition, 0.0f);
				}
				settings.mMotorSettings.SetForceLimit(maxForce);
				auto* slider = static_cast<JPH::SliderConstraint*>(bodies.CreateConstraint(&settings, otherBody, ownBody->second));
				if (joint.Motor == JointMotor::Velocity)
				{
					slider->SetMotorState(JPH::EMotorState::Velocity);
					slider->SetTargetVelocity(joint.MotorTarget);
				}
				else if (joint.Motor == JointMotor::Position)
				{
					slider->SetMotorState(JPH::EMotorState::Position);
					slider->SetTargetPosition(joint.MotorTarget);
				}
				constraint = slider;
				break;
			}
			case JointType::Distance:
			case JointType::Spring:
			case JointType::Rope:
			{
				const glm::vec3 other = connected ? glm::vec3(m_Scene.GetWorldTransform(connected) * glm::vec4(joint.ConnectedAnchor, 1.0f)) : joint.ConnectedAnchor;
				float length = joint.AutoLength ? glm::distance(anchor, other) : joint.Length;
				length = std::clamp(length, 0.001f, 1.0e4f);
				JPH::DistanceConstraintSettings settings;
				settings.mPoint1 = point(other);
				settings.mPoint2 = point(anchor);
				settings.mMinDistance = joint.Type == JointType::Rope ? 0.0f : length;
				settings.mMaxDistance = length;
				if (joint.Type == JointType::Spring)
				{
					settings.mLimitsSpringSettings.mMode = JPH::ESpringMode::FrequencyAndDamping;
					settings.mLimitsSpringSettings.mFrequency = std::clamp(joint.SpringFrequency, 0.1f, 100.0f);
					settings.mLimitsSpringSettings.mDamping = std::clamp(joint.SpringDamping, 0.0f, 10.0f);
				}
				constraint = bodies.CreateConstraint(&settings, otherBody, ownBody->second);
				break;
			}
		}
		if (!constraint)
		{
			fail("could not be made");
			return;
		}

		JoltState::JointRecord record;
		record.Constraint = constraint;
		record.Type = joint.Type;
		record.HingeInertia = hingeInertia;
		record.Connected = connected ? connected.GetUUID() : UUID(0);
		if (connected && !joint.CollideConnected)
		{
			record.NoCollidePair = JoinedPairFilter::Key(m_Jolt->SubGroups[uuid], m_Jolt->SubGroups[connected.GetUUID()]);
			m_Jolt->PairFilter->Add(record.NoCollidePair);
		}
		constraint->SetNumVelocityStepsOverride(c_JointVelocitySteps);
		constraint->SetNumPositionStepsOverride(c_JointPositionSteps);
		m_Jolt->System.AddConstraint(constraint);
		bodies.ActivateConstraint(constraint);
		m_Jolt->Joints[uuid] = std::move(record);
	}

	void PhysicsWorld::DestroyJoint(UUID owner)
	{
		auto it = m_Jolt->Joints.find(owner);
		if (it == m_Jolt->Joints.end())
			return;
		// The bodies it held move freely now, so they shouldn't sleep where the joint left them.
		m_Jolt->System.GetBodyInterface().ActivateConstraint(it->second.Constraint);
		m_Jolt->System.RemoveConstraint(it->second.Constraint);
		if (it->second.NoCollidePair)
			m_Jolt->PairFilter->Remove(it->second.NoCollidePair);
		m_Jolt->Joints.erase(it);
	}

	void PhysicsWorld::BreakOverloadedJoints(float timestep)
	{
		if (timestep <= 0.0f)
			return;
		std::vector<UUID> broken;
		for (const auto& [owner, record] : m_Jolt->Joints)
		{
			Entity entity = m_Scene.TryGetEntityByUUID(owner);
			if (!entity || !entity.HasComponent<JointComponent>())
				continue;
			const JointComponent& joint = entity.GetComponent<JointComponent>();
			if (joint.BreakForce <= 0.0f && joint.BreakTorque <= 0.0f)
				continue;

			// The solver's impulses over the step, as a force and a torque.
			float force = 0.0f, torque = 0.0f;
			JPH::Constraint* constraint = record.Constraint.GetPtr();
			switch (record.Type)
			{
				case JointType::Fixed:
				{
					const auto* fixed = static_cast<const JPH::FixedConstraint*>(constraint);
					force = fixed->GetTotalLambdaPosition().Length();
					torque = fixed->GetTotalLambdaRotation().Length();
					break;
				}
				case JointType::Hinge:
				{
					const auto* hinge = static_cast<const JPH::HingeConstraint*>(constraint);
					const JPH::Vector<2> turn = hinge->GetTotalLambdaRotation();
					force = hinge->GetTotalLambdaPosition().Length();
					torque = std::sqrt(turn[0] * turn[0] + turn[1] * turn[1]) + std::abs(hinge->GetTotalLambdaRotationLimits());
					break;
				}
				case JointType::Ball:
				{
					if (constraint->GetSubType() == JPH::EConstraintSubType::SwingTwist)
					{
						const auto* ball = static_cast<const JPH::SwingTwistConstraint*>(constraint);
						force = ball->GetTotalLambdaPosition().Length();
						torque = std::abs(ball->GetTotalLambdaTwist()) + std::abs(ball->GetTotalLambdaSwingY()) + std::abs(ball->GetTotalLambdaSwingZ());
					}
					else
						force = static_cast<const JPH::PointConstraint*>(constraint)->GetTotalLambdaPosition().Length();
					break;
				}
				case JointType::Slider:
				{
					const auto* slider = static_cast<const JPH::SliderConstraint*>(constraint);
					const JPH::Vector<2> side = slider->GetTotalLambdaPosition();
					force = std::sqrt(side[0] * side[0] + side[1] * side[1]) + std::abs(slider->GetTotalLambdaPositionLimits());
					torque = slider->GetTotalLambdaRotation().Length();
					break;
				}
				case JointType::Distance:
				case JointType::Spring:
				case JointType::Rope:
					force = std::abs(static_cast<const JPH::DistanceConstraint*>(constraint)->GetTotalLambdaPosition());
					break;
			}
			force /= timestep;
			torque /= timestep;
			if ((joint.BreakForce > 0.0f && force > joint.BreakForce) || (joint.BreakTorque > 0.0f && torque > joint.BreakTorque))
				broken.push_back(owner);
		}
		for (UUID owner : broken)
		{
			DestroyJoint(owner);
			if (Entity entity = m_Scene.TryGetEntityByUUID(owner))
				entity.GetComponent<JointComponent>().RuntimeBroken = true;
		}
	}

	void PhysicsWorld::ApplyJointSettings(Entity entity)
	{
		if (!entity)
			return;
		const UUID uuid = entity.GetUUID();
		m_Jolt->FailedJoints.erase(uuid);
		auto it = m_Jolt->Joints.find(uuid);
		const JointComponent* joint = entity.TryGetComponent<JointComponent>();
		// A motor's target, or the limits, change in place: a door's motor turned to a new angle keeps going.
		if (it != m_Jolt->Joints.end() && joint && joint->Type == it->second.Type
			&& joint->ConnectedEntity == it->second.Connected)
		{
			JPH::Constraint* constraint = it->second.Constraint.GetPtr();
			const float maxForce = std::clamp(joint->MotorMaxForce, 0.0f, JointComponent::MaxForce);
			if (joint->Type == JointType::Hinge)
			{
				auto* hinge = static_cast<JPH::HingeConstraint*>(constraint);
				if (joint->UseLimits)
					hinge->SetLimits(glm::radians(std::clamp(joint->MinAngle, -180.0f, 0.0f)), glm::radians(std::clamp(joint->MaxAngle, 0.0f, 180.0f)));
				else
					hinge->SetLimits(-JPH::JPH_PI, JPH::JPH_PI);
				hinge->GetMotorSettings().SetTorqueLimit(maxForce);
				hinge->GetMotorSettings().mSpringSettings = HingeMotorSpring(it->second.HingeInertia);
				hinge->SetMotorState(joint->Motor == JointMotor::Velocity ? JPH::EMotorState::Velocity
					: joint->Motor == JointMotor::Position ? JPH::EMotorState::Position : JPH::EMotorState::Off);
				hinge->SetTargetAngularVelocity(joint->Motor == JointMotor::Velocity ? glm::radians(joint->MotorTarget) : 0.0f);
				hinge->SetTargetAngle(joint->Motor == JointMotor::Position ? glm::radians(joint->MotorTarget) : 0.0f);
				m_Jolt->System.GetBodyInterface().ActivateConstraint(hinge);
				return;
			}
			if (joint->Type == JointType::Slider)
			{
				auto* slider = static_cast<JPH::SliderConstraint*>(constraint);
				if (joint->UseLimits)
					slider->SetLimits(std::min(joint->MinPosition, 0.0f), std::max(joint->MaxPosition, 0.0f));
				else
					slider->SetLimits(-FLT_MAX, FLT_MAX);
				slider->GetMotorSettings().SetForceLimit(maxForce);
				slider->SetMotorState(joint->Motor == JointMotor::Velocity ? JPH::EMotorState::Velocity
					: joint->Motor == JointMotor::Position ? JPH::EMotorState::Position : JPH::EMotorState::Off);
				slider->SetTargetVelocity(joint->Motor == JointMotor::Velocity ? joint->MotorTarget : 0.0f);
				slider->SetTargetPosition(joint->Motor == JointMotor::Position ? joint->MotorTarget : 0.0f);
				m_Jolt->System.GetBodyInterface().ActivateConstraint(slider);
				return;
			}
		}
		DestroyJoint(uuid);
		if (joint && !joint->RuntimeBroken && m_Scene.IsActiveInHierarchy(entity))
			CreateJoint(entity);
	}

	bool PhysicsWorld::HasJoint(Entity entity) const
	{
		return entity && m_Jolt->Joints.contains(entity.GetUUID());
	}

	float PhysicsWorld::GetJointAngle(Entity entity) const
	{
		auto it = entity ? m_Jolt->Joints.find(entity.GetUUID()) : m_Jolt->Joints.end();
		if (it == m_Jolt->Joints.end() || it->second.Type != JointType::Hinge)
			return 0.0f;
		return glm::degrees(static_cast<const JPH::HingeConstraint*>(it->second.Constraint.GetPtr())->GetCurrentAngle());
	}

	float PhysicsWorld::GetJointPosition(Entity entity) const
	{
		auto it = entity ? m_Jolt->Joints.find(entity.GetUUID()) : m_Jolt->Joints.end();
		if (it == m_Jolt->Joints.end() || it->second.Type != JointType::Slider)
			return 0.0f;
		return static_cast<const JPH::SliderConstraint*>(it->second.Constraint.GetPtr())->GetCurrentPosition();
	}

	uint32_t PhysicsWorld::GetJointCount() const
	{
		return static_cast<uint32_t>(m_Jolt->Joints.size());
	}

	bool PhysicsWorld::CreateRagdoll(Entity entity, const std::vector<RagdollPart>& parts, const RagdollMaterial& material)
	{
		if (!entity || parts.empty() || parts.size() > RagdollBone::MaxBones)
			return false;
		DestroyRagdoll(entity);
		const UUID uuid = entity.GetUUID();
		JPH::BodyInterface& bodies = m_Jolt->System.GetBodyInterface();
		JoltState::RagdollRecord record;
		std::vector<uint32_t> subGroups;

		for (const RagdollPart& part : parts)
		{
			const float radius = std::max(part.Radius, 0.001f);
			JPH::ShapeSettings::ShapeResult result = part.HalfHeight > 0.0f
				? JPH::CapsuleShapeSettings(std::max(part.HalfHeight, 0.001f), radius).Create()
				: JPH::SphereShapeSettings(radius).Create();
			if (result.HasError())
			{
				BW_CORE_ERROR("Physics: a ragdoll part of '{}' has no shape: {}", entity.GetName(), result.GetError().c_str());
				break;
			}
			JPH::BodyCreationSettings settings(result.Get(), JPH::RVec3(part.Center.x, part.Center.y, part.Center.z), ToJolt(glm::normalize(part.Rotation)),
				JPH::EMotionType::Dynamic, Layers::Moving);
			settings.mFriction = material.Friction;
			settings.mLinearDamping = material.LinearDamping;
			settings.mAngularDamping = material.AngularDamping;
			settings.mUserData = static_cast<uint64_t>(uuid);
			settings.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
			settings.mMassPropertiesOverride.mMass = std::max(part.Mass, 0.01f);
			settings.mLinearVelocity = ToJolt(part.Velocity);
			settings.mAngularVelocity = ToJolt(part.AngularVelocity);
			// Limbs are thin and can move fast: a sweep keeps them out of thin floors.
			settings.mMotionQuality = JPH::EMotionQuality::LinearCast;
			subGroups.push_back(m_Jolt->NextSubGroup++);
			settings.mCollisionGroup = JPH::CollisionGroup(m_Jolt->PairFilter, 0, subGroups.back());
			const JPH::BodyID id = bodies.CreateAndAddBody(settings, JPH::EActivation::Activate);
			if (id.IsInvalid())
			{
				BW_CORE_ERROR("Physics: body limit reached; the ragdoll of '{}' was not made", entity.GetName());
				break;
			}
			record.Bodies.push_back(id);
			m_Jolt->RagdollBodies.insert(id.GetIndexAndSequenceNumber());
		}
		m_Jolt->Ragdolls[uuid] = std::move(record);
		JoltState::RagdollRecord& made = m_Jolt->Ragdolls[uuid];
		if (made.Bodies.size() != parts.size())
		{
			DestroyRagdoll(entity);
			return false;
		}

		const auto keepApart = [&](uint32_t a, uint32_t b)
		{
			made.NoCollidePairs.push_back(JoinedPairFilter::Key(a, b));
			m_Jolt->PairFilter->Add(made.NoCollidePairs.back());
		};
		auto ownBody = m_Jolt->SubGroups.find(uuid);
		const bool hasOwnBody = m_Jolt->Bodies.contains(uuid) && ownBody != m_Jolt->SubGroups.end();
		for (size_t i = 0; i < parts.size(); i++)
		{
			const RagdollPart& part = parts[i];
			if (hasOwnBody && !material.CollideWithOwnBody)
				keepApart(subGroups[i], ownBody->second);
			if (part.Parent < 0 || static_cast<size_t>(part.Parent) >= parts.size() || static_cast<size_t>(part.Parent) == i)
				continue;
			const size_t parent = static_cast<size_t>(part.Parent);
			keepApart(subGroups[i], subGroups[parent]);

			// The parent is Jolt's body 1, so a hinge's angle is this part's bend.
			JPH::TwoBodyConstraint* constraint = nullptr;
			const JPH::RVec3 anchor(part.Anchor.x, part.Anchor.y, part.Anchor.z);
			if (part.Joint == RagdollJoint::Ball)
			{
				JPH::SwingTwistConstraintSettings settings;
				settings.mPosition1 = settings.mPosition2 = anchor;
				settings.mTwistAxis1 = ToJolt(part.RestTwistAxis);
				settings.mPlaneAxis1 = ToJolt(part.RestPlaneAxis);
				settings.mTwistAxis2 = ToJolt(part.TwistAxis);
				settings.mPlaneAxis2 = ToJolt(part.PlaneAxis);
				const float swing = glm::radians(std::clamp(part.SwingLimit, 0.0f, 180.0f));
				const float twist = glm::radians(std::clamp(part.TwistLimit, 0.0f, 180.0f));
				settings.mNormalHalfConeAngle = settings.mPlaneHalfConeAngle = swing;
				settings.mTwistMinAngle = -twist;
				settings.mTwistMaxAngle = twist;
				constraint = bodies.CreateConstraint(&settings, made.Bodies[parent], made.Bodies[i]);
			}
			else
			{
				JPH::HingeConstraintSettings settings;
				settings.mPoint1 = settings.mPoint2 = anchor;
				settings.mHingeAxis1 = settings.mHingeAxis2 = ToJolt(part.HingeAxis);
				settings.mNormalAxis1 = ToJolt(part.ParentNormal);
				settings.mNormalAxis2 = ToJolt(part.Normal);
				settings.mLimitsMin = glm::radians(std::clamp(part.MinAngle, -180.0f, 0.0f));
				settings.mLimitsMax = glm::radians(std::clamp(part.MaxAngle, 0.0f, 180.0f));
				constraint = bodies.CreateConstraint(&settings, made.Bodies[parent], made.Bodies[i]);
			}
			if (!constraint)
				continue;
			constraint->SetNumVelocityStepsOverride(c_JointVelocitySteps);
			constraint->SetNumPositionStepsOverride(c_JointPositionSteps);
			m_Jolt->System.AddConstraint(constraint);
			made.Constraints.push_back(constraint);
		}

		made.Current.resize(made.Bodies.size());
		for (size_t part = 0; part < made.Bodies.size(); part++)
			made.Current[part] = { parts[part].Center, glm::normalize(parts[part].Rotation) };
		made.Previous = made.Current;
		return true;
	}

	void PhysicsWorld::DestroyRagdoll(Entity entity)
	{
		auto it = entity ? m_Jolt->Ragdolls.find(entity.GetUUID()) : m_Jolt->Ragdolls.end();
		if (it == m_Jolt->Ragdolls.end())
			return;
		for (const JPH::Ref<JPH::TwoBodyConstraint>& constraint : it->second.Constraints)
			m_Jolt->System.RemoveConstraint(constraint);
		for (uint64_t pair : it->second.NoCollidePairs)
			m_Jolt->PairFilter->Remove(pair);
		JPH::BodyInterface& bodies = m_Jolt->System.GetBodyInterface();
		for (JPH::BodyID body : it->second.Bodies)
		{
			m_Jolt->Contacts.ForgetBody(body);
			m_Jolt->RagdollBodies.erase(body.GetIndexAndSequenceNumber());
			bodies.RemoveBody(body);
			bodies.DestroyBody(body);
		}
		m_Jolt->Ragdolls.erase(it);
	}

	bool PhysicsWorld::HasRagdoll(Entity entity) const
	{
		return entity && m_Jolt->Ragdolls.contains(entity.GetUUID());
	}

	std::vector<UUID> PhysicsWorld::GetRagdollOwners() const
	{
		std::vector<UUID> owners;
		for (const auto& [owner, ragdoll] : m_Jolt->Ragdolls)
			owners.push_back(owner);
		return owners;
	}

	bool PhysicsWorld::GetRagdollPoses(Entity entity, std::vector<RagdollPose>& outPoses) const
	{
		auto it = entity ? m_Jolt->Ragdolls.find(entity.GetUUID()) : m_Jolt->Ragdolls.end();
		if (it == m_Jolt->Ragdolls.end())
			return false;
		const JoltState::RagdollRecord& ragdoll = it->second;
		outPoses.resize(ragdoll.Current.size());
		for (size_t part = 0; part < ragdoll.Current.size(); part++)
		{
			const JoltState::Pose& from = ragdoll.Previous[part];
			const JoltState::Pose& to = ragdoll.Current[part];
			outPoses[part].Position = glm::mix(from.Position, to.Position, m_InterpolationAlpha);
			outPoses[part].Rotation = glm::slerp(from.Rotation, to.Rotation, m_InterpolationAlpha);
		}
		return true;
	}

	void PhysicsWorld::AddRagdollImpulse(Entity entity, int part, const glm::vec3& impulse)
	{
		auto it = entity ? m_Jolt->Ragdolls.find(entity.GetUUID()) : m_Jolt->Ragdolls.end();
		if (it == m_Jolt->Ragdolls.end() || !std::isfinite(impulse.x) || !std::isfinite(impulse.y) || !std::isfinite(impulse.z))
			return;
		const std::vector<JPH::BodyID>& parts = it->second.Bodies;
		JPH::BodyInterface& bodies = m_Jolt->System.GetBodyInterface();
		if (part >= 0)
		{
			if (static_cast<size_t>(part) < parts.size())
				bodies.AddImpulse(parts[static_cast<size_t>(part)], ToJolt(impulse));
			return;
		}
		// The whole body: each part its share, so it moves together.
		float total = 0.0f;
		std::vector<float> masses;
		for (JPH::BodyID body : parts)
		{
			JPH::BodyLockRead lock(m_Jolt->System.GetBodyLockInterface(), body);
			const float inverse = lock.Succeeded() ? lock.GetBody().GetMotionProperties()->GetInverseMass() : 0.0f;
			masses.push_back(inverse > 0.0f ? 1.0f / inverse : 0.0f);
			total += masses.back();
		}
		for (size_t i = 0; i < parts.size() && total > 0.0f; i++)
			bodies.AddImpulse(parts[i], ToJolt(impulse * (masses[i] / total)));
	}

	uint64_t PhysicsWorld::AddDebrisBody(UUID owner, const DebrisChunk& chunk)
	{
		const auto finite = [](const glm::vec3& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); };
		if (!finite(chunk.HalfExtents) || !finite(chunk.Position) || !finite(chunk.Velocity) || !finite(chunk.AngularVelocity))
			return 0;
		// Jolt's boxes round their corners by the convex radius, which must fit inside the box.
		const glm::vec3 half = glm::max(chunk.HalfExtents, glm::vec3(0.005f));
		const float rounding = std::min(0.05f, 0.5f * std::min({ half.x, half.y, half.z }));
		JPH::ShapeSettings::ShapeResult shape = JPH::BoxShapeSettings(ToJolt(half), rounding).Create();
		if (shape.HasError())
			return 0;
		const glm::quat rotation = glm::length(chunk.Rotation) > 1e-6f ? glm::normalize(chunk.Rotation) : glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
		JPH::BodyCreationSettings settings(shape.Get(), JPH::RVec3(chunk.Position.x, chunk.Position.y, chunk.Position.z), ToJolt(rotation),
			JPH::EMotionType::Dynamic, Layers::Moving);
		settings.mFriction = std::clamp(chunk.Friction, 0.0f, 1.0f);
		settings.mRestitution = std::clamp(chunk.Bounce, 0.0f, 1.0f);
		settings.mUserData = static_cast<uint64_t>(owner);
		settings.mLinearVelocity = ToJolt(chunk.Velocity);
		settings.mAngularVelocity = ToJolt(chunk.AngularVelocity);
		// Chunks are small and fast: a sweep keeps them out of thin floors and walls.
		settings.mMotionQuality = JPH::EMotionQuality::LinearCast;
		JPH::BodyInterface& bodies = m_Jolt->System.GetBodyInterface();
		const JPH::BodyID id = bodies.CreateAndAddBody(settings, JPH::EActivation::Activate);
		if (id.IsInvalid())
			return 0;
		m_Jolt->Contacts.SetDebris(id, true);
		const uint64_t number = m_Jolt->NextDebris++;
		const JoltState::Pose pose { chunk.Position, rotation };
		m_Jolt->Debris[number] = { id, owner, pose, pose };
		m_Jolt->DebrisByOwner[owner].push_back(number);
		return number;
	}

	bool PhysicsWorld::GetDebrisBody(uint64_t body, DebrisState& outState) const
	{
		auto it = m_Jolt->Debris.find(body);
		if (it == m_Jolt->Debris.end())
			return false;
		const JoltState::DebrisRecord& debris = it->second;
		const JPH::BodyInterface& bodies = m_Jolt->System.GetBodyInterface();
		outState.Position = glm::mix(debris.Previous.Position, debris.Current.Position, m_InterpolationAlpha);
		outState.Rotation = glm::slerp(debris.Previous.Rotation, debris.Current.Rotation, m_InterpolationAlpha);
		const JPH::Vec3 velocity = bodies.GetLinearVelocity(debris.Body);
		const JPH::Vec3 spin = bodies.GetAngularVelocity(debris.Body);
		outState.Velocity = glm::vec3(velocity.GetX(), velocity.GetY(), velocity.GetZ());
		outState.AngularVelocity = glm::vec3(spin.GetX(), spin.GetY(), spin.GetZ());
		outState.Asleep = !bodies.IsActive(debris.Body);
		return true;
	}

	void PhysicsWorld::KeepDebrisBodies(UUID owner, const std::vector<uint64_t>& keep)
	{
		auto owned = m_Jolt->DebrisByOwner.find(owner);
		if (owned == m_Jolt->DebrisByOwner.end())
			return;
		JPH::BodyInterface& bodies = m_Jolt->System.GetBodyInterface();
		std::erase_if(owned->second, [&](uint64_t number)
		{
			if (std::find(keep.begin(), keep.end(), number) != keep.end())
				return false;
			auto it = m_Jolt->Debris.find(number);
			if (it != m_Jolt->Debris.end())
			{
				m_Jolt->Contacts.ForgetBody(it->second.Body);
				m_Jolt->Contacts.SetDebris(it->second.Body, false);
				bodies.RemoveBody(it->second.Body);
				bodies.DestroyBody(it->second.Body);
				m_Jolt->Debris.erase(it);
			}
			return true;
		});
		if (owned->second.empty())
			m_Jolt->DebrisByOwner.erase(owned);
	}

	std::vector<UUID> PhysicsWorld::GetDebrisOwners() const
	{
		std::vector<UUID> owners;
		for (const auto& [owner, numbers] : m_Jolt->DebrisByOwner)
			owners.push_back(owner);
		return owners;
	}

	uint32_t PhysicsWorld::GetDebrisBodyCount() const
	{
		return static_cast<uint32_t>(m_Jolt->Debris.size());
	}

	std::vector<DebrisImpact> PhysicsWorld::TakeDebrisImpacts()
	{
		std::unordered_map<uint32_t, DebrisImpact> byBody = m_Jolt->Contacts.TakeImpacts();
		std::vector<DebrisImpact> impacts;
		if (byBody.empty())
			return impacts;
		for (const auto& [number, debris] : m_Jolt->Debris)
		{
			auto it = byBody.find(debris.Body.GetIndexAndSequenceNumber());
			if (it == byBody.end())
				continue;
			DebrisImpact impact = it->second;
			impact.Body = number;
			impacts.push_back(impact);
		}
		return impacts;
	}

	uint32_t PhysicsWorld::GetBodyCount() const
	{
		return static_cast<uint32_t>(m_Jolt->Bodies.size());
	}

	void PhysicsWorld::ApplyBodySettings(Entity entity)
	{
		auto it = m_Jolt->Bodies.find(entity.GetUUID());
		if (it == m_Jolt->Bodies.end() || !entity.HasComponent<RigidBodyComponent>())
			return;
		const RigidBodyComponent& rigidBody = entity.GetComponent<RigidBodyComponent>();
		JPH::BodyInterface& bodies = m_Jolt->System.GetBodyInterface();
		bodies.SetFriction(it->second, rigidBody.Friction);
		bodies.SetRestitution(it->second, rigidBody.Restitution);
		bodies.SetGravityFactor(it->second, rigidBody.GravityScale);

		JPH::BodyLockWrite lock(m_Jolt->System.GetBodyLockInterface(), it->second);
		if (lock.Succeeded() && lock.GetBody().GetMotionProperties())
		{
			lock.GetBody().GetMotionProperties()->SetLinearDamping(rigidBody.LinearDamping);
			lock.GetBody().GetMotionProperties()->SetAngularDamping(rigidBody.AngularDamping);
		}
	}

	void PhysicsWorld::AddForce(Entity entity, const glm::vec3& force)
	{
		if (auto it = m_Jolt->Bodies.find(entity.GetUUID()); it != m_Jolt->Bodies.end())
			m_Jolt->System.GetBodyInterface().AddForce(it->second, ToJolt(force));
	}

	void PhysicsWorld::AddImpulse(Entity entity, const glm::vec3& impulse)
	{
		if (auto it = m_Jolt->Bodies.find(entity.GetUUID()); it != m_Jolt->Bodies.end())
			m_Jolt->System.GetBodyInterface().AddImpulse(it->second, ToJolt(impulse));
	}

	void PhysicsWorld::AddTorque(Entity entity, const glm::vec3& torque)
	{
		if (auto it = m_Jolt->Bodies.find(entity.GetUUID()); it != m_Jolt->Bodies.end())
			m_Jolt->System.GetBodyInterface().AddTorque(it->second, ToJolt(torque));
	}

	void PhysicsWorld::SetLinearVelocity(Entity entity, const glm::vec3& velocity)
	{
		if (auto it = m_Jolt->Bodies.find(entity.GetUUID()); it != m_Jolt->Bodies.end())
		{
			JPH::BodyInterface& bodies = m_Jolt->System.GetBodyInterface();
			bodies.SetLinearVelocity(it->second, ToJolt(velocity));
			bodies.ActivateBody(it->second);
		}
	}

	glm::vec3 PhysicsWorld::GetLinearVelocity(Entity entity) const
	{
		if (auto it = m_Jolt->Bodies.find(entity.GetUUID()); it != m_Jolt->Bodies.end())
			return FromJolt(m_Jolt->System.GetBodyInterface().GetLinearVelocity(it->second));
		return glm::vec3(0.0f);
	}

	void PhysicsWorld::SetAngularVelocity(Entity entity, const glm::vec3& velocity)
	{
		if (auto it = m_Jolt->Bodies.find(entity.GetUUID()); it != m_Jolt->Bodies.end())
		{
			JPH::BodyInterface& bodies = m_Jolt->System.GetBodyInterface();
			bodies.SetAngularVelocity(it->second, ToJolt(velocity));
			bodies.ActivateBody(it->second);
		}
	}

	glm::vec3 PhysicsWorld::GetAngularVelocity(Entity entity) const
	{
		if (auto it = m_Jolt->Bodies.find(entity.GetUUID()); it != m_Jolt->Bodies.end())
			return FromJolt(m_Jolt->System.GetBodyInterface().GetAngularVelocity(it->second));
		return glm::vec3(0.0f);
	}

	void PhysicsWorld::TeleportToEntity(Entity entity)
	{
		if (auto character = m_Jolt->Characters.find(entity.GetUUID()); character != m_Jolt->Characters.end())
		{
			const glm::vec3 position = glm::vec3(m_Scene.GetWorldTransform(entity)[3]);
			JoltState::CharacterRecord& record = character->second;
			const glm::vec3 middle = position + record.ShapeOffset;
			record.Character->SetPosition(JPH::RVec3(middle.x, middle.y, middle.z));
			record.Previous = record.Current = position;
			return;
		}
		auto it = m_Jolt->Bodies.find(entity.GetUUID());
		if (it == m_Jolt->Bodies.end())
			return;

		glm::vec3 translation(0.0f), scale(1.0f);
		glm::quat rotation(1.0f, 0.0f, 0.0f, 0.0f);
		if (!Math::DecomposeTransform(m_Scene.GetWorldTransform(entity), translation, rotation, scale))
			return;
		m_Jolt->System.GetBodyInterface().SetPositionAndRotation(it->second, JPH::RVec3(translation.x, translation.y, translation.z),
			ToJolt(rotation), JPH::EActivation::Activate);
		// It's where it was put: nothing to blend from.
		if (auto interpolation = m_Jolt->Interpolations.find(it->first); interpolation != m_Jolt->Interpolations.end())
			interpolation->second.Previous = interpolation->second.Current = JoltState::Pose { translation, rotation };
	}

	void PhysicsWorld::RestoreSimulatedPoses()
	{
		m_InterpolationAlpha = 1.0f;
		for (const auto& [owner, record] : m_Jolt->Characters)
		{
			Entity entity = m_Scene.TryGetEntityByUUID(owner);
			if (!entity || record.Previous == record.Current)
				continue;
			glm::mat4 world = m_Scene.GetWorldTransform(entity);
			world[3] = glm::vec4(record.Current, 1.0f);
			m_Scene.SetWorldTransform(entity, world);
		}
		for (auto it = m_Jolt->Interpolations.begin(); it != m_Jolt->Interpolations.end();)
		{
			// A body turned off stays where it was shown; SyncBodies takes it out of the simulation.
			Entity entity = m_Scene.TryGetEntityByUUID(it->first);
			if (!entity || !m_Scene.IsActiveInHierarchy(entity))
			{
				it = m_Jolt->Interpolations.erase(it);
				continue;
			}
			const JoltState::Interpolation& interpolation = it->second;
			++it;
			if (!interpolation.Moving())
				continue;
			glm::vec3 translation(0.0f), scale(1.0f);
			glm::quat rotation(1.0f, 0.0f, 0.0f, 0.0f);
			if (!Math::DecomposeTransform(m_Scene.GetWorldTransform(entity), translation, rotation, scale))
				continue;
			m_Scene.SetWorldTransform(entity, Math::ComposeTransform(interpolation.Current.Position, interpolation.Current.Rotation, scale));
		}
	}

	void PhysicsWorld::InterpolatePoses(float alpha)
	{
		alpha = std::isfinite(alpha) ? std::clamp(alpha, 0.0f, 1.0f) : 1.0f;
		m_InterpolationAlpha = alpha;
		// Characters only move; their turn is the scripts'.
		for (const auto& [owner, record] : m_Jolt->Characters)
		{
			Entity entity = m_Scene.TryGetEntityByUUID(owner);
			if (!entity || record.Previous == record.Current)
				continue;
			glm::mat4 world = m_Scene.GetWorldTransform(entity);
			world[3] = glm::vec4(glm::mix(record.Previous, record.Current, alpha), 1.0f);
			m_Scene.SetWorldTransform(entity, world);
		}
		for (const auto& [uuid, interpolation] : m_Jolt->Interpolations)
		{
			if (!interpolation.Moving())
				continue;
			Entity entity = m_Scene.TryGetEntityByUUID(uuid);
			if (!entity)
				continue;
			glm::vec3 translation(0.0f), scale(1.0f);
			glm::quat rotation(1.0f, 0.0f, 0.0f, 0.0f);
			if (!Math::DecomposeTransform(m_Scene.GetWorldTransform(entity), translation, rotation, scale))
				continue;
			const glm::vec3 position = glm::mix(interpolation.Previous.Position, interpolation.Current.Position, alpha);
			const glm::quat turned = glm::slerp(interpolation.Previous.Rotation, interpolation.Current.Rotation, alpha);
			m_Scene.SetWorldTransform(entity, Math::ComposeTransform(position, turned, scale));
		}
	}

	namespace {

		// How far from a surface still counts as touching it: a character keeps its padding (2 cm) away.
		constexpr float c_CharacterTouchDistance = 0.05f;

		// What a character's capsule is made from: its settings and the entity's scale.
		bool SameCharacterSettings(const CharacterControllerComponent& a, const CharacterControllerComponent& b)
		{
			return a.Radius == b.Radius && a.Height == b.Height && a.Offset == b.Offset && a.MaxSlope == b.MaxSlope
				&& a.StepHeight == b.StepHeight && a.Mass == b.Mass && a.PushStrength == b.PushStrength;
		}

		// A character passes through the bodies of its own entity (a ragdoll's parts).
		class CharacterBodyFilter final : public JPH::BodyFilter
		{
		public:
			explicit CharacterBodyFilter(UUID owner) : m_Owner(owner) {}
			bool ShouldCollideLocked(const JPH::Body& body) const override { return UUID(body.GetUserData()) != m_Owner; }
		private:
			UUID m_Owner;
		};

	}

	void PhysicsWorld::CreateCharacter(Entity entity)
	{
		const CharacterControllerComponent& controller = entity.GetComponent<CharacterControllerComponent>();
		glm::vec3 translation(0.0f), scale(1.0f);
		glm::quat rotation(1.0f, 0.0f, 0.0f, 0.0f);
		if (!Math::DecomposeTransform(m_Scene.GetWorldTransform(entity), translation, rotation, scale))
		{
			BW_CORE_ERROR("Physics: entity '{}' has a degenerate transform; no character controller made", entity.GetName());
			return;
		}
		scale = glm::abs(scale);

		// Only finite numbers in range reach Jolt, whatever a file or the Inspector holds.
		const auto finite = [](float value, float fallback) { return std::isfinite(value) ? value : fallback; };
		const CharacterControllerComponent defaults;
		const float radius = std::clamp(finite(controller.Radius, defaults.Radius) * std::max(scale.x, scale.z), 0.01f, 100.0f);
		const float height = std::max(finite(controller.Height, defaults.Height) * scale.y, 2.0f * radius);
		const float halfHeight = std::max(0.5f * height - radius, 0.001f);
		glm::vec3 offset = controller.Offset;
		if (!std::isfinite(offset.x) || !std::isfinite(offset.y) || !std::isfinite(offset.z))
			offset = defaults.Offset;

		const JPH::ShapeSettings::ShapeResult shape = JPH::CapsuleShapeSettings(halfHeight, radius).Create();
		if (shape.HasError())
		{
			BW_CORE_ERROR("Physics: failed to make the character controller's capsule for '{}': {}", entity.GetName(), shape.GetError().c_str());
			return;
		}

		JPH::Ref<JPH::CharacterVirtualSettings> settings = new JPH::CharacterVirtualSettings();
		settings->mShape = shape.Get();
		settings->mInnerBodyShape = shape.Get();
		settings->mInnerBodyLayer = Layers::Moving;
		settings->mMaxSlopeAngle = glm::radians(std::clamp(finite(controller.MaxSlope, defaults.MaxSlope), 0.0f, 89.0f));
		settings->mMass = std::clamp(finite(controller.Mass, defaults.Mass), 0.1f, 1.0e5f);
		settings->mMaxStrength = std::clamp(finite(controller.PushStrength, defaults.PushStrength), 0.0f, 1.0e6f);
		// Only touches on the bottom half-sphere hold it up; a wall's edge at the waist doesn't.
		settings->mSupportingVolume = JPH::Plane(JPH::Vec3::sAxisY(), halfHeight);
		settings->mEnhancedInternalEdgeRemoval = true;

		JoltState::CharacterRecord record;
		record.Settings = controller;
		record.Scale = scale;
		record.ShapeOffset = offset * scale;
		record.Previous = record.Current = translation;
		const glm::vec3 middle = translation + record.ShapeOffset;
		record.Character = new JPH::CharacterVirtual(settings, JPH::RVec3(middle.x, middle.y, middle.z), JPH::Quat::sIdentity(),
			static_cast<uint64_t>(entity.GetUUID()), &m_Jolt->System);
		const JPH::BodyID innerBody = record.Character->GetInnerBodyID();
		if (innerBody.IsInvalid())
		{
			BW_CORE_ERROR("Physics: body limit reached; '{}''s character controller was not added", entity.GetName());
			return;
		}
		m_Jolt->CharacterBodies.insert(innerBody.GetIndexAndSequenceNumber());
		m_Jolt->Characters[entity.GetUUID()] = std::move(record);
	}

	void PhysicsWorld::DestroyCharacter(UUID owner)
	{
		auto it = m_Jolt->Characters.find(owner);
		if (it == m_Jolt->Characters.end())
			return;
		const JPH::BodyID innerBody = it->second.Character->GetInnerBodyID();
		if (!innerBody.IsInvalid())
		{
			m_Jolt->Contacts.ForgetBody(innerBody);
			m_Jolt->CharacterBodies.erase(innerBody.GetIndexAndSequenceNumber());
		}
		// The character takes its inner body with it.
		m_Jolt->Characters.erase(it);
	}

	bool PhysicsWorld::HasCharacter(Entity entity) const
	{
		return entity && m_Jolt->Characters.contains(entity.GetUUID());
	}

	uint32_t PhysicsWorld::GetCharacterCount() const
	{
		return static_cast<uint32_t>(m_Jolt->Characters.size());
	}

	void PhysicsWorld::StepCharacters(float timestep, std::vector<ContactEvent>& outEvents)
	{
		// A changed setting or scale makes the character again where it is, moving as it was.
		std::vector<UUID> changed;
		for (const auto& [owner, record] : m_Jolt->Characters)
		{
			Entity entity = m_Scene.TryGetEntityByUUID(owner);
			if (!entity)
				continue;
			glm::vec3 translation(0.0f), scale(1.0f);
			glm::quat rotation(1.0f, 0.0f, 0.0f, 0.0f);
			Math::DecomposeTransform(m_Scene.GetWorldTransform(entity), translation, rotation, scale);
			// Taking the scale out of a turned entity's matrix gives slightly different numbers each time.
			const glm::vec3 scaleChange = glm::abs(glm::abs(scale) - record.Scale);
			if (!SameCharacterSettings(record.Settings, entity.GetComponent<CharacterControllerComponent>())
				|| std::max({ scaleChange.x, scaleChange.y, scaleChange.z }) > 1.0e-4f * std::max({ record.Scale.x, record.Scale.y, record.Scale.z, 1.0f }))
				changed.push_back(owner);
		}
		for (UUID owner : changed)
		{
			Entity entity = m_Scene.TryGetEntityByUUID(owner);
			std::unordered_set<UUID> touching = std::move(m_Jolt->Characters[owner].Touching);
			DestroyCharacter(owner);
			CreateCharacter(entity);
			if (auto it = m_Jolt->Characters.find(owner); it != m_Jolt->Characters.end())
				it->second.Touching = std::move(touching);
		}

		JPH::CharacterVirtual::ExtendedUpdateSettings update;
		const JPH::DefaultBroadPhaseLayerFilter broadPhaseFilter = m_Jolt->System.GetDefaultBroadPhaseLayerFilter(Layers::Moving);
		const JPH::DefaultObjectLayerFilter layerFilter = m_Jolt->System.GetDefaultLayerFilter(Layers::Moving);
		const JPH::ShapeFilter shapeFilter;
		for (auto& [owner, record] : m_Jolt->Characters)
		{
			Entity entity = m_Scene.TryGetEntityByUUID(owner);
			if (!entity)
				continue;
			CharacterControllerComponent& controller = entity.GetComponent<CharacterControllerComponent>();
			JPH::CharacterVirtual& character = *record.Character;
			const glm::mat4 world = m_Scene.GetWorldTransform(entity);
			const glm::vec3 start = glm::vec3(world[3]);

			// Velocity is the scripts', relative to what it stands on. On the ground it doesn't fall; in
			// the air (or jumping off the ground) gravity pulls it.
			const float gravityScale = std::isfinite(controller.GravityScale) ? controller.GravityScale : 1.0f;
			const glm::vec3 gravity = GetGravity() * gravityScale;
			character.UpdateGroundVelocity();
			const bool supported = character.GetGroundState() == JPH::CharacterBase::EGroundState::OnGround;
			glm::vec3 velocity = controller.RuntimeVelocity;
			if (!std::isfinite(velocity.x) || !std::isfinite(velocity.y) || !std::isfinite(velocity.z))
				velocity = glm::vec3(0.0f);
			if (supported && velocity.y <= 0.0f)
				velocity.y = 0.0f;
			else
				velocity += gravity * timestep;
			const glm::vec3 groundVelocity = supported ? FromJolt(character.GetGroundVelocity()) : glm::vec3(0.0f);
			character.SetLinearVelocity(ToJolt(velocity + groundVelocity));

			const float stepHeight = std::isfinite(controller.StepHeight) ? std::clamp(controller.StepHeight * record.Scale.y, 0.0f, 10.0f) : 0.0f;
			update.mStickToFloorStepDown = JPH::Vec3(0.0f, -stepHeight, 0.0f);
			update.mWalkStairsStepUp = JPH::Vec3(0.0f, stepHeight, 0.0f);
			const JPH::RVec3 before = character.GetPosition();
			character.ExtendedUpdate(timestep, ToJolt(gravity), update, broadPhaseFilter, layerFilter, CharacterBodyFilter(owner), shapeFilter,
				*m_Jolt->TempAllocator);
			const JPH::RVec3 after = character.GetPosition();
			const glm::vec3 moved(static_cast<float>(after.GetX() - before.GetX()), static_cast<float>(after.GetY() - before.GetY()), static_cast<float>(after.GetZ() - before.GetZ()));

			// What it stands on and what it touches now.
			const JPH::CharacterBase::EGroundState ground = character.GetGroundState();
			controller.RuntimeGrounded = ground == JPH::CharacterBase::EGroundState::OnGround;
			controller.RuntimeOnSteepSlope = ground == JPH::CharacterBase::EGroundState::OnSteepGround;
			controller.RuntimeGroundNormal = ground == JPH::CharacterBase::EGroundState::InAir ? glm::vec3(0.0f, 1.0f, 0.0f) : FromJolt(character.GetGroundNormal());
			controller.RuntimeGroundEntity = ground == JPH::CharacterBase::EGroundState::InAir || character.GetGroundBodyID().IsInvalid()
				? UUID(0) : UUID(character.GetGroundUserData());
			std::unordered_set<UUID> touching;
			bool hitCeiling = false;
			for (const JPH::CharacterContact& contact : character.GetActiveContacts())
			{
				if (contact.mIsSensorB || contact.mBodyB.IsInvalid() || contact.mDistance > c_CharacterTouchDistance)
					continue;
				const UUID other(contact.mUserData);
				if (other.IsValid() && other != owner)
					touching.insert(other);
				hitCeiling = hitCeiling || contact.mContactNormal.GetY() < -0.5f;
			}

			// Standing, it stops falling; a head against a ceiling stops rising.
			if (controller.RuntimeGrounded || (hitCeiling && velocity.y > 0.0f))
				velocity.y = 0.0f;
			controller.RuntimeVelocity = velocity;
			controller.RuntimeActualVelocity = timestep > 0.0f ? moved / timestep : glm::vec3(0.0f);

			const glm::vec3 position = glm::vec3(after.GetX(), after.GetY(), after.GetZ()) - record.ShapeOffset;
			glm::mat4 placed = world;
			placed[3] = glm::vec4(position, 1.0f);
			m_Scene.SetWorldTransform(entity, placed);
			// Before this step it was where the entity stood (its own pose: RestoreSimulatedPoses ran).
			record.Previous = start;
			record.Current = position;

			for (UUID other : touching)
			{
				if (!record.Touching.contains(other))
					outEvents.push_back({ ContactEventType::CollisionEnter, owner, other });
			}
			for (UUID other : record.Touching)
			{
				if (!touching.contains(other))
					outEvents.push_back({ ContactEventType::CollisionExit, owner, other });
			}
			record.Touching = std::move(touching);
		}
	}

}
