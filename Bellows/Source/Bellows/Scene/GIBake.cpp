#include "bwpch.h"
#include "Bellows/Scene/GIBake.h"

#include "Bellows/Core/JobSystem.h"
#include "Bellows/Math/Math.h"
#include "Bellows/Physics/PhysicsWorld.h"
#include "Bellows/Renderer/Renderer.h"
#include "Bellows/Renderer/SceneRenderer.h"
#include "Bellows/Scene/Components.h"
#include "Bellows/Scene/Scene.h"

#include <Jolt/Jolt.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/Physics/Collision/Shape/SubShapeID.h>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/packing.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <unordered_map>

namespace Bellows {

	namespace {

		// Rays spread evenly over the sphere (a Fibonacci spiral), for telling a probe's surroundings.
		constexpr int c_ValidityRays = 64;

		const std::array<glm::vec3, c_ValidityRays>& ValidityDirections()
		{
			static const std::array<glm::vec3, c_ValidityRays> directions = []
			{
				std::array<glm::vec3, c_ValidityRays> result;
				const float golden = 3.14159265f * (3.0f - std::sqrt(5.0f));
				for (int i = 0; i < c_ValidityRays; i++)
				{
					const float y = 1.0f - (static_cast<float>(i) + 0.5f) * 2.0f / static_cast<float>(c_ValidityRays);
					const float radius = std::sqrt(std::max(1.0f - y * y, 0.0f));
					const float angle = golden * static_cast<float>(i);
					result[i] = glm::vec3(std::cos(angle) * radius, y, std::sin(angle) * radius);
				}
				return result;
			}();
			return directions;
		}

		// The six views of a probe: looking along +X, -X, +Y, -Y, +Z and -Z.
		constexpr glm::vec3 c_FaceForward[6] = { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 } };
		constexpr glm::vec3 c_FaceUp[6] = { { 0, 1, 0 }, { 0, 1, 0 }, { 0, 0, 1 }, { 0, 0, -1 }, { 0, 1, 0 }, { 0, 1, 0 } };

		glm::vec3 BoxExtent(const glm::mat4& box)
		{
			return glm::vec3(glm::length(glm::vec3(box[0])), glm::length(glm::vec3(box[1])), glm::length(glm::vec3(box[2])));
		}

	}

	glm::mat4 GetGIVolumeBox(Scene& scene, Entity entity)
	{
		const GIVolumeComponent& volume = entity.GetComponent<GIVolumeComponent>();
		return scene.GetWorldTransform(entity) * glm::scale(glm::mat4(1.0f), volume.Size);
	}

	glm::mat4 GetReflectionProbeBox(Scene& scene, Entity entity)
	{
		const ReflectionProbeComponent& probe = entity.GetComponent<ReflectionProbeComponent>();
		return scene.GetWorldTransform(entity) * glm::scale(glm::mat4(1.0f), probe.Size);
	}

	// ------------------------------------------------------------------------------------------------

	struct BakeGeometry::Data
	{
		struct Placed
		{
			const JPH::MeshShape* Shape = nullptr;
			glm::mat4 LocalFromWorld { 1.0f };
			glm::mat3 NormalToWorld { 1.0f };
			AABB Bounds;
		};

		bool OwnsJolt = false;
		std::unordered_map<const Mesh*, JPH::RefConst<JPH::Shape>> Shapes;
		std::vector<Placed> Placements;

		const JPH::MeshShape* GetShape(const Mesh& mesh)
		{
			auto it = Shapes.find(&mesh);
			if (it != Shapes.end())
				return static_cast<const JPH::MeshShape*>(it->second.GetPtr());
			JPH::RefConst<JPH::Shape> shape;
			const std::vector<Vertex>& vertices = mesh.GetVertices();
			const std::vector<uint32_t>& indices = mesh.GetIndices();
			if (!vertices.empty() && indices.size() >= 3)
			{
				JPH::VertexList points;
				points.reserve(vertices.size());
				for (const Vertex& vertex : vertices)
					points.push_back(JPH::Float3(vertex.Position.x, vertex.Position.y, vertex.Position.z));
				JPH::IndexedTriangleList triangles;
				triangles.reserve(indices.size() / 3);
				for (size_t i = 0; i + 2 < indices.size(); i += 3)
				{
					if (indices[i] < vertices.size() && indices[i + 1] < vertices.size() && indices[i + 2] < vertices.size())
						triangles.push_back(JPH::IndexedTriangle(indices[i], indices[i + 1], indices[i + 2]));
				}
				if (!triangles.empty())
				{
					JPH::Shape::ShapeResult result = JPH::MeshShapeSettings(std::move(points), std::move(triangles)).Create();
					if (result.IsValid())
						shape = result.Get();
				}
			}
			Shapes.emplace(&mesh, shape);
			return static_cast<const JPH::MeshShape*>(shape.GetPtr());
		}

		void Place(const Mesh& mesh, const glm::mat4& world)
		{
			const JPH::MeshShape* shape = GetShape(mesh);
			if (!shape || std::abs(glm::determinant(glm::mat3(world))) < 1e-12f)
				return;
			Placed placed;
			placed.Shape = shape;
			placed.LocalFromWorld = glm::inverse(world);
			placed.NormalToWorld = glm::transpose(glm::mat3(placed.LocalFromWorld));
			placed.Bounds = mesh.GetBoundingBox().Transformed(world);
			Placements.push_back(placed);
		}
	};

	BakeGeometry::BakeGeometry(Scene& scene)
		: m_Data(CreateScope<Data>())
	{
		PhysicsWorld::InitializeGlobals();
		m_Data->OwnsJolt = true;

		auto renderers = scene.GetActiveEntitiesWith<MeshRendererComponent>();
		for (entt::entity handle : renderers)
		{
			Entity entity(handle, &scene);
			const MeshRendererComponent& renderer = entity.GetComponent<MeshRendererComponent>();
			if (renderer.RuntimeMesh)
				m_Data->Place(*renderer.RuntimeMesh, scene.GetWorldTransform(entity));
		}
		auto instanced = scene.GetActiveEntitiesWith<MeshInstancesComponent>();
		for (entt::entity handle : instanced)
		{
			Entity entity(handle, &scene);
			const MeshInstancesComponent& instances = entity.GetComponent<MeshInstancesComponent>();
			if (!instances.RuntimeMesh || !instances.Visible)
				continue;
			const glm::mat4 world = scene.GetWorldTransform(entity);
			for (const MeshInstance& instance : instances.Instances)
				m_Data->Place(*instances.RuntimeMesh, world * instance.GetTransform());
		}
	}

	BakeGeometry::~BakeGeometry()
	{
		const bool ownsJolt = m_Data->OwnsJolt;
		m_Data.reset();
		if (ownsJolt)
			PhysicsWorld::ShutdownGlobals();
	}

	size_t BakeGeometry::GetMeshCount() const
	{
		return m_Data->Placements.size();
	}

	float BakeGeometry::BackfaceShare(const glm::vec3& point, float distance) const
	{
		if (!(distance > 0.0f) || m_Data->Placements.empty())
			return 0.0f;
		const AABB reach(point - glm::vec3(distance), point + glm::vec3(distance));
		std::vector<const Data::Placed*> near;
		for (const Data::Placed& placed : m_Data->Placements)
		{
			const bool overlaps = placed.Bounds.Min.x <= reach.Max.x && placed.Bounds.Max.x >= reach.Min.x
				&& placed.Bounds.Min.y <= reach.Max.y && placed.Bounds.Max.y >= reach.Min.y
				&& placed.Bounds.Min.z <= reach.Max.z && placed.Bounds.Max.z >= reach.Min.z;
			if (overlaps)
				near.push_back(&placed);
		}
		if (near.empty())
			return 0.0f;

		int backs = 0;
		JPH::RayCastSettings settings;
		settings.SetBackFaceMode(JPH::EBackFaceMode::CollideWithBackFaces);
		for (const glm::vec3& direction : ValidityDirections())
		{
			float nearest = 1.0f;
			bool back = false;
			for (const Data::Placed* placed : near)
			{
				// The ray in the mesh's own space: the fraction along it is the same in both.
				const glm::vec3 origin = glm::vec3(placed->LocalFromWorld * glm::vec4(point, 1.0f));
				const glm::vec3 reachLocal = glm::mat3(placed->LocalFromWorld) * (direction * distance);
				JPH::RayCast ray { JPH::Vec3(origin.x, origin.y, origin.z), JPH::Vec3(reachLocal.x, reachLocal.y, reachLocal.z) };
				JPH::ClosestHitCollisionCollector<JPH::CastRayCollector> collector;
				placed->Shape->CastRay(ray, settings, JPH::SubShapeIDCreator(), collector);
				if (!collector.HadHit() || collector.mHit.mFraction >= nearest)
					continue;
				nearest = collector.mHit.mFraction;
				const JPH::Vec3 hit = ray.GetPointOnRay(collector.mHit.mFraction);
				const JPH::Vec3 normal = placed->Shape->GetSurfaceNormal(collector.mHit.mSubShapeID2, hit);
				const glm::vec3 worldNormal = placed->NormalToWorld * glm::vec3(normal.GetX(), normal.GetY(), normal.GetZ());
				back = glm::dot(worldNormal, direction) > 0.0f;
			}
			if (back)
				backs++;
		}
		return static_cast<float>(backs) / static_cast<float>(c_ValidityRays);
	}

	// ------------------------------------------------------------------------------------------------

	Scope<GIBake> GIBake::Start(const Ref<Scene>& source, std::string& error)
	{
		if (!source)
		{
			error = "There's no scene to bake.";
			return nullptr;
		}
		Scope<GIBake> bake(new GIBake());
		bake->m_Scene = Scene::Copy(source);
		Scene& scene = *bake->m_Scene;
		// Baked as the light really bounces: each volume's Intensity only scales what's baked, at play.
		auto volumes = scene.GetActiveEntitiesWith<GIVolumeComponent>();
		for (entt::entity handle : volumes)
			Entity(handle, &scene).GetComponent<GIVolumeComponent>().Intensity = 1.0f;
		auto reflectionProbes = scene.GetActiveEntitiesWith<ReflectionProbeComponent>();
		if (volumes.begin() == volumes.end() && reflectionProbes.begin() == reflectionProbes.end())
		{
			error = "The scene has no GI Volume or Reflection Probe: add one (Create > Light > GI Volume, or Reflection Probe) "
				"around the area to light.";
			return nullptr;
		}
		for (entt::entity handle : reflectionProbes)
		{
			Entity entity(handle, &scene);
			if (bake->m_Reflections.size() >= LightProbeData::c_MaxReflectionProbes)
			{
				BW_CORE_WARN("GI: a scene bakes {} Reflection Probes at most; '{}' is left out", LightProbeData::c_MaxReflectionProbes, entity.GetName());
				continue;
			}
			ReflectionProbeCapture capture;
			capture.Probe = entity.GetUUID();
			capture.BoxToWorld = GetReflectionProbeBox(scene, entity);
			capture.Position = glm::vec3(capture.BoxToWorld[3]);
			capture.Size = ReflectionProbeComponent::c_Resolution;
			bake->m_Reflections.push_back(std::move(capture));
		}

		bake->m_Renderer = CreateScope<SceneRenderer>();
		bake->m_Renderer->SetViewportSize(c_CaptureSize, c_CaptureSize);
		bake->m_Renderer->SetCaptureMode(true);
		// One drawing first loads the scene's meshes, which the probes' surroundings are told from.
		RenderCamera warmUp;
		warmUp.Projection = Math::PerspectiveProjection(glm::radians(90.0f), 1.0f, 0.05f, 2000.0f);
		warmUp.NearClip = 0.05f;
		warmUp.FarClip = 2000.0f;
		scene.OnRender(*bake->m_Renderer, warmUp);

		const BakeGeometry geometry(scene);
		Ref<LightProbeData> start = CreateRef<LightProbeData>();
		for (entt::entity handle : volumes)
		{
			Entity entity(handle, &scene);
			const GIVolumeComponent& volume = entity.GetComponent<GIVolumeComponent>();
			if (start->Grids.size() >= LightProbeData::c_MaxGrids)
			{
				BW_CORE_WARN("GI: a scene bakes {} GI Volumes at most; '{}' is left out", LightProbeData::c_MaxGrids, entity.GetName());
				continue;
			}
			LightProbeGrid grid;
			grid.Volume = entity.GetUUID();
			grid.BoxToWorld = GetGIVolumeBox(scene, entity);
			grid.Counts = LightProbeGrid::CountsFor(BoxExtent(grid.BoxToWorld), volume.ProbeSpacing);
			grid.Probes.assign(grid.GetProbeCount(), ProbeSH {});
			grid.Valid.assign(grid.GetProbeCount(), 1);

			// A probe that sees mostly the backs of surfaces within a probe step or two is inside something.
			const glm::vec3 spacing = grid.GetSpacing();
			const float reach = 1.5f * std::max(std::max(spacing.x, spacing.y), spacing.z);
			std::vector<glm::vec3> positions(grid.GetProbeCount());
			for (uint32_t z = 0; z < grid.Counts.z; z++)
				for (uint32_t y = 0; y < grid.Counts.y; y++)
					for (uint32_t x = 0; x < grid.Counts.x; x++)
						positions[grid.Index(x, y, z)] = grid.GetProbePosition(x, y, z);
			JobSystem::ParallelFor(positions.size(), 16, [&](size_t begin, size_t end)
			{
				for (size_t i = begin; i < end; i++)
					grid.Valid[i] = geometry.BackfaceShare(positions[i], reach) > c_InvalidBackfaceShare ? 0 : 1;
			});

			const uint32_t bounces = std::clamp(volume.Bounces, 1u, GIVolumeComponent::c_MaxBounces);
			bake->m_Bounces.push_back(bounces);
			bake->m_MaxBounces = std::max(bake->m_MaxBounces, bounces);
			const size_t valid = static_cast<size_t>(std::count(grid.Valid.begin(), grid.Valid.end(), uint8_t(1)));
			bake->m_CapturesTotal += static_cast<uint64_t>(valid) * bounces;
			start->Grids.push_back(std::move(grid));
		}

		// The first bounce sees the scene with the volumes dark inside: only the lights and the sky.
		bake->m_Lit = start;
		scene.SetLightProbes(bake->m_Lit);
		bake->m_Next = CreateScope<LightProbeData>(*start);
		if (bake->m_CapturesTotal == 0)
			bake->FinishBounce();
		return bake;
	}

	GIBake::~GIBake()
	{
		if (m_Renderer)
			Renderer::GetDevice()->waitForIdle();
	}

	bool GIBake::IsDone() const
	{
		return m_Result != nullptr;
	}

	Ref<LightProbeData> GIBake::GetResult() const
	{
		return m_Result;
	}

	float GIBake::GetProgress() const
	{
		if (IsDone())
			return 1.0f;
		const uint64_t reflections = static_cast<uint64_t>(m_Reflections.size()) * c_ReflectionProbeCost;
		const uint64_t total = m_CapturesTotal + reflections;
		const uint64_t done = m_CapturesDone + static_cast<uint64_t>(m_Reflection) * c_ReflectionProbeCost;
		return total > 0 ? static_cast<float>(static_cast<double>(done) / static_cast<double>(total)) : 0.0f;
	}

	uint32_t GIBake::GetReflectionProbeCount() const
	{
		return static_cast<uint32_t>(m_Reflections.size());
	}

	uint32_t GIBake::GetProbeCount() const
	{
		size_t count = 0;
		for (const LightProbeGrid& grid : m_Lit->Grids)
			count += grid.GetProbeCount();
		return static_cast<uint32_t>(count);
	}

	uint32_t GIBake::GetValidProbeCount() const
	{
		size_t count = 0;
		for (const LightProbeGrid& grid : m_Lit->Grids)
			count += static_cast<size_t>(std::count(grid.Valid.begin(), grid.Valid.end(), uint8_t(1)));
		return static_cast<uint32_t>(count);
	}

	std::string GIBake::GetStatus() const
	{
		if (IsDone())
			return "Done";
		if (m_Reflecting)
			return "Reflections: probe " + std::to_string(m_Reflection + 1) + " of " + std::to_string(m_Reflections.size());
		uint32_t probe = 0, total = 0;
		for (size_t g = 0; g < m_Lit->Grids.size(); g++)
		{
			if (m_Bounce >= m_Bounces[g])
				continue;
			const LightProbeGrid& grid = m_Lit->Grids[g];
			const uint32_t valid = static_cast<uint32_t>(std::count(grid.Valid.begin(), grid.Valid.end(), uint8_t(1)));
			total += valid;
			if (g < m_Grid)
				probe += valid;
			else if (g == m_Grid)
				probe += static_cast<uint32_t>(std::count(grid.Valid.begin(), grid.Valid.begin() + static_cast<std::ptrdiff_t>(m_Probe), uint8_t(1)));
		}
		return "Bounce " + std::to_string(m_Bounce + 1) + " of " + std::to_string(m_MaxBounces) + ": probe "
			+ std::to_string(probe) + " of " + std::to_string(total);
	}

	bool GIBake::Step(uint32_t probes)
	{
		while (!IsDone() && probes > 0)
		{
			if (m_Reflecting)
			{
				CaptureReflectionProbe(m_Reflections[m_Reflection++]);
				probes = probes > c_ReflectionProbeCost ? probes - c_ReflectionProbeCost : 0;
				if (m_Reflection >= m_Reflections.size())
				{
					m_Lit->ReflectionProbes = std::move(m_Reflections);
					m_Reflections.clear();
					m_Result = m_Lit;
				}
				continue;
			}
			if (m_Grid >= m_Next->Grids.size())
			{
				FinishBounce();
				continue;
			}
			LightProbeGrid& grid = m_Next->Grids[m_Grid];
			// A volume with fewer bounces keeps what it has.
			if (m_Bounce >= m_Bounces[m_Grid] || m_Probe >= grid.GetProbeCount())
			{
				m_Grid++;
				m_Probe = 0;
				continue;
			}
			const size_t index = m_Probe++;
			if (!grid.Valid[index])
				continue;
			const uint32_t x = static_cast<uint32_t>(index % grid.Counts.x);
			const uint32_t y = static_cast<uint32_t>((index / grid.Counts.x) % grid.Counts.y);
			const uint32_t z = static_cast<uint32_t>(index / (static_cast<size_t>(grid.Counts.x) * grid.Counts.y));
			CaptureProbe(grid, index, grid.GetProbePosition(x, y, z));
			m_CapturesDone++;
			probes--;
		}
		return IsDone();
	}

	void GIBake::CaptureProbe(LightProbeGrid& target, size_t index, const glm::vec3& position)
	{
		ProbeSH sh;
		for (int face = 0; face < 6; face++)
		{
			RenderCamera camera;
			camera.Position = position;
			camera.View = glm::lookAt(position, position + c_FaceForward[face], c_FaceUp[face]);
			camera.NearClip = 0.05f;
			camera.FarClip = 2000.0f;
			camera.Projection = Math::PerspectiveProjection(glm::radians(90.0f), 1.0f, camera.NearClip, camera.FarClip);
			m_Scene->OnRender(*m_Renderer, camera);
			const std::vector<glm::vec4> pixels = Renderer::ReadbackTextureFloat(m_Renderer->GetHDRImage());
			SH::AccumulateCubeFace(sh, pixels, c_CaptureSize, glm::mat3(glm::inverse(camera.View)));
		}
		target.Probes[index] = sh;
	}

	void GIBake::CaptureReflectionProbe(ReflectionProbeCapture& capture)
	{
		const uint32_t size = capture.Size;
		if (!m_ReflectionRenderer)
		{
			m_ReflectionRenderer = CreateScope<SceneRenderer>();
			m_ReflectionRenderer->SetViewportSize(size, size);
			m_ReflectionRenderer->SetCaptureMode(true);
		}
		capture.Faces.assign(capture.GetValueCount(), 0);
		const size_t faceValues = static_cast<size_t>(size) * size * 4;
		for (uint32_t face = 0; face < 6; face++)
		{
			RenderCamera camera;
			camera.Position = capture.Position;
			camera.View = glm::lookAt(capture.Position, capture.Position + c_FaceForward[face], c_FaceUp[face]);
			camera.NearClip = 0.05f;
			camera.FarClip = 2000.0f;
			camera.Projection = Math::PerspectiveProjection(glm::radians(90.0f), 1.0f, camera.NearClip, camera.FarClip);
			m_Scene->OnRender(*m_ReflectionRenderer, camera);
			const std::vector<glm::vec4> pixels = Renderer::ReadbackTextureFloat(m_ReflectionRenderer->GetHDRImage());
			if (pixels.size() < static_cast<size_t>(size) * size)
				continue;

			// The camera's picture into the cube face as the GPU reads it: each texel takes the pixel its
			// direction falls on (the same grid, so exactly one, mirrored or turned as the face needs).
			const glm::mat3 worldToCamera = glm::mat3(camera.View);
			uint16_t* out = capture.Faces.data() + face * faceValues;
			for (uint32_t y = 0; y < size; y++)
			{
				for (uint32_t x = 0; x < size; x++)
				{
					const glm::vec3 view = worldToCamera * Cube::TexelDirection(face, x, y, size);
					const float u = view.x / -view.z, v = view.y / -view.z;
					const int column = std::clamp(static_cast<int>(std::floor((u + 1.0f) * 0.5f * static_cast<float>(size))), 0, static_cast<int>(size) - 1);
					const int row = std::clamp(static_cast<int>(std::floor((1.0f - v) * 0.5f * static_cast<float>(size))), 0, static_cast<int>(size) - 1);
					const glm::vec4& pixel = pixels[static_cast<size_t>(row) * size + static_cast<size_t>(column)];
					uint16_t* texel = out + (static_cast<size_t>(y) * size + x) * 4;
					for (int c = 0; c < 3; c++)
						texel[c] = static_cast<uint16_t>(glm::packHalf1x16(std::clamp(std::isfinite(pixel[c]) ? pixel[c] : 0.0f, 0.0f, 65000.0f)));
					texel[3] = static_cast<uint16_t>(glm::packHalf1x16(1.0f));
				}
			}
		}
	}

	void GIBake::FinishBounce()
	{
		m_Lit = Ref<LightProbeData>(std::move(m_Next));
		m_Scene->SetLightProbes(m_Lit);
		m_Bounce++;
		m_Grid = 0;
		m_Probe = 0;
		if (m_Bounce >= m_MaxBounces || m_CapturesTotal == 0)
		{
			// The light is done; Reflection Probes, if any, look at the scene it lights.
			if (m_Reflections.empty())
				m_Result = m_Lit;
			else
				m_Reflecting = true;
			return;
		}
		m_Next = CreateScope<LightProbeData>(*m_Lit);
	}

}
