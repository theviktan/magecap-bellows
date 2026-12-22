#include "bwpch.h"
#include "Bellows/Navigation/SceneNavigation.h"

#include "Bellows/Core/Buffer.h"
#include "Bellows/Core/FileSystem.h"
#include "Bellows/Math/Math.h"
#include "Bellows/Scene/Components.h"
#include "Bellows/Scene/Entity.h"
#include "Bellows/Scene/Scene.h"
#include "Bellows/Scene/VoxelRenderData.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>

namespace Bellows {

	namespace {

		// Places shape-space points the way PhysicsWorld places a body's shapes: scaled sizes, turned
		// and moved by the entity's world transform.
		struct ShapePlacement
		{
			glm::vec3 Translation { 0.0f };
			glm::quat Rotation { 1.0f, 0.0f, 0.0f, 0.0f };
			glm::vec3 Scale { 1.0f };
			glm::vec3 Offset { 0.0f };		// Already scaled

			glm::vec3 operator()(const glm::vec3& point) const { return Translation + Rotation * (Offset + point); }
		};

		void AddBox(NavMeshGeometry& geometry, const ShapePlacement& place, const glm::vec3& halfExtents)
		{
			glm::vec3 corners[8];
			for (int i = 0; i < 8; i++)
				corners[i] = place(glm::vec3(i & 1 ? halfExtents.x : -halfExtents.x, i & 2 ? halfExtents.y : -halfExtents.y, i & 4 ? halfExtents.z : -halfExtents.z));
			// Two counter-clockwise triangles (seen from outside) per face.
			static const int c_Faces[6][4] = { { 0, 2, 3, 1 }, { 4, 5, 7, 6 }, { 0, 1, 5, 4 }, { 2, 6, 7, 3 }, { 0, 4, 6, 2 }, { 1, 3, 7, 5 } };
			for (const auto& face : c_Faces)
			{
				geometry.AddTriangle(corners[face[0]], corners[face[1]], corners[face[2]]);
				geometry.AddTriangle(corners[face[0]], corners[face[2]], corners[face[3]]);
			}
		}

		// A round shape as rings around the Y axis, from the bottom up: a sphere, or a capsule when its
		// rings are split by a straight middle.
		void AddRings(NavMeshGeometry& geometry, const ShapePlacement& place, float radius, float halfHeight)
		{
			constexpr int c_Slices = 12;
			constexpr int c_Stacks = 6;		// Per hemisphere
			std::vector<std::pair<float, float>> rings;	// y, ring radius
			for (int i = 0; i <= c_Stacks; i++)
			{
				const float angle = glm::half_pi<float>() * static_cast<float>(i) / c_Stacks;
				rings.emplace_back(-halfHeight - radius * std::cos(angle), radius * std::sin(angle));
			}
			for (int i = 0; i <= c_Stacks; i++)
			{
				const float angle = glm::half_pi<float>() * static_cast<float>(i) / c_Stacks;
				rings.emplace_back(halfHeight + radius * std::sin(angle), radius * std::cos(angle));
			}
			auto point = [&](size_t ring, int slice)
			{
				const float angle = glm::two_pi<float>() * static_cast<float>(slice) / c_Slices;
				return place(glm::vec3(std::cos(angle) * rings[ring].second, rings[ring].first, std::sin(angle) * rings[ring].second));
			};
			for (size_t ring = 0; ring + 1 < rings.size(); ring++)
			{
				for (int slice = 0; slice < c_Slices; slice++)
				{
					const glm::vec3 a = point(ring, slice), b = point(ring, slice + 1), c = point(ring + 1, slice + 1), d = point(ring + 1, slice);
					geometry.AddTriangle(a, c, b);
					geometry.AddTriangle(a, d, c);
				}
			}
		}

	}

	namespace {

		// True when the box's footprint (sideways) meets the area's; everything meets no area.
		bool Overlaps(const AABB* area, const AABB& box)
		{
			return !area || (box.Max.x >= area->Min.x && box.Min.x <= area->Max.x && box.Max.z >= area->Min.z && box.Min.z <= area->Max.z);
		}

		// The terrain's heights and holes (only those under 'area', when there is one), placed as physics
		// places its collision.
		void AddTerrain(NavMeshGeometry& geometry, Scene& scene, Entity entity, const AABB* area)
		{
			const TerrainComponent& terrain = entity.GetComponent<TerrainComponent>();
			const TerrainData* data = scene.GetTerrainData(entity);
			if (!terrain.Collision || !data)
				return;
			glm::vec3 translation(0.0f), scale(1.0f);
			glm::quat rotation(1.0f, 0.0f, 0.0f, 0.0f);
			if (!Math::DecomposeTransform(scene.GetWorldTransform(entity), translation, rotation, scale))
				return;
			const uint32_t resolution = data->GetResolution();
			const float cellSize = terrain.GetCellSize(resolution);
			const float half = terrain.Size * 0.5f;
			NavMeshTerrain part;
			part.GridToWorld = glm::translate(glm::mat4(1.0f), translation) * glm::mat4_cast(rotation) * glm::scale(glm::mat4(1.0f), glm::abs(scale))
				* glm::translate(glm::mat4(1.0f), glm::vec3(-half, 0.0f, -half)) * glm::scale(glm::mat4(1.0f), glm::vec3(cellSize, 1.0f, cellSize));

			uint32_t x0 = 0, z0 = 0, x1 = resolution, z1 = resolution;	// Samples, inclusive
			if (area)
			{
				// The area's corners, at the terrain's lowest and highest, in grid coordinates, a cell wider all round.
				const glm::vec2 heights = data->GetHeightRange();
				float lowest = std::numeric_limits<float>::max(), highest = std::numeric_limits<float>::lowest();
				for (int i = 0; i < 8; i++)
				{
					const glm::vec3 corner(i & 1 ? static_cast<float>(resolution) : 0.0f, i & 2 ? heights.y : heights.x, i & 4 ? static_cast<float>(resolution) : 0.0f);
					const float y = (part.GridToWorld * glm::vec4(corner, 1.0f)).y;
					lowest = std::min(lowest, y);
					highest = std::max(highest, y);
				}
				const glm::mat4 worldToGrid = glm::inverse(part.GridToWorld);
				glm::vec2 gridMin(std::numeric_limits<float>::max()), gridMax(std::numeric_limits<float>::lowest());
				for (int i = 0; i < 8; i++)
				{
					const glm::vec3 corner(i & 1 ? area->Max.x : area->Min.x, i & 2 ? highest : lowest, i & 4 ? area->Max.z : area->Min.z);
					const glm::vec3 grid = glm::vec3(worldToGrid * glm::vec4(corner, 1.0f));
					gridMin = glm::min(gridMin, glm::vec2(grid.x, grid.z));
					gridMax = glm::max(gridMax, glm::vec2(grid.x, grid.z));
				}
				const float limit = static_cast<float>(resolution);
				if (!(gridMax.x >= 0.0f && gridMax.y >= 0.0f && gridMin.x <= limit && gridMin.y <= limit))
					return;
				x0 = static_cast<uint32_t>(std::clamp(std::floor(gridMin.x) - 1.0f, 0.0f, limit));
				z0 = static_cast<uint32_t>(std::clamp(std::floor(gridMin.y) - 1.0f, 0.0f, limit));
				x1 = static_cast<uint32_t>(std::clamp(std::ceil(gridMax.x) + 1.0f, 0.0f, limit));
				z1 = static_cast<uint32_t>(std::clamp(std::ceil(gridMax.y) + 1.0f, 0.0f, limit));
				if (x0 >= x1 || z0 >= z1)
					return;
			}
			part.FirstX = x0;
			part.FirstZ = z0;
			part.SamplesX = x1 - x0 + 1;
			part.SamplesZ = z1 - z0 + 1;
			part.Heights.reserve(static_cast<size_t>(part.SamplesX) * part.SamplesZ);
			for (uint32_t z = z0; z <= z1; z++)
				for (uint32_t x = x0; x <= x1; x++)
					part.Heights.push_back(data->GetHeight(x, z));
			part.Holes.reserve(part.GetCellCount());
			for (uint32_t z = z0; z < z1; z++)
				for (uint32_t x = x0; x < x1; x++)
					part.Holes.push_back(data->IsHole(x, z) ? 1 : 0);
			geometry.AddTerrain(std::move(part));
		}

	}

	NavMeshGeometry CollectNavigationGeometry(Scene& scene, const AABB* area)
	{
		NavMeshGeometry geometry;
		// Triangles go in only when they reach into the area: the collider's are filtered one by one.
		const auto addTriangle = [&geometry, area](const glm::vec3& a, const glm::vec3& b, const glm::vec3& c)
		{
			AABB box;
			box.Expand(a);
			box.Expand(b);
			box.Expand(c);
			if (Overlaps(area, box))
				geometry.AddTriangle(a, b, c);
		};
		NavMeshGeometry shapes;
		for (entt::entity handle : scene.GetActiveEntitiesWith<RigidBodyComponent>())
		{
			Entity entity(handle, &scene);
			const RigidBodyComponent& body = entity.GetComponent<RigidBodyComponent>();
			if (body.Type != RigidBodyType::Static || body.IsTrigger)
				continue;

			ShapePlacement place;
			if (!Math::DecomposeTransform(scene.GetWorldTransform(entity), place.Translation, place.Rotation, place.Scale))
				continue;
			place.Scale = glm::abs(place.Scale);

			if (const auto* box = entity.TryGetComponent<BoxColliderComponent>())
			{
				place.Offset = box->Offset * place.Scale;
				AddBox(shapes, place, glm::max(box->HalfExtents * place.Scale, glm::vec3(0.001f)));
			}
			if (const auto* sphere = entity.TryGetComponent<SphereColliderComponent>())
			{
				place.Offset = sphere->Offset * place.Scale;
				AddRings(shapes, place, std::max(sphere->Radius * std::max({ place.Scale.x, place.Scale.y, place.Scale.z }), 0.001f), 0.0f);
			}
			if (const auto* capsule = entity.TryGetComponent<CapsuleColliderComponent>())
			{
				place.Offset = capsule->Offset * place.Scale;
				AddRings(shapes, place, std::max(capsule->Radius * std::max(place.Scale.x, place.Scale.z), 0.001f),
					std::max(capsule->HalfHeight * place.Scale.y, 0.001f));
			}
			if (entity.HasComponent<MeshColliderComponent>())
			{
				const auto* meshRenderer = entity.TryGetComponent<MeshRendererComponent>();
				if (!meshRenderer || !meshRenderer->RuntimeMesh)
					continue;
				const Mesh& mesh = *meshRenderer->RuntimeMesh;
				place.Offset = glm::vec3(0.0f);
				for (const Submesh& submesh : mesh.GetSubmeshes())
				{
					const glm::mat4 vertexTransform = glm::scale(glm::mat4(1.0f), place.Scale) * submesh.Transform;
					const auto corner = [&](uint32_t i)
					{
						const uint32_t index = mesh.GetIndices()[submesh.BaseIndex + i];
						return place(glm::vec3(vertexTransform * glm::vec4(mesh.GetVertices()[submesh.BaseVertex + index].Position, 1.0f)));
					};
					for (uint32_t i = 0; i + 2 < submesh.IndexCount; i += 3)
						shapes.AddTriangle(corner(i), corner(i + 1), corner(i + 2));
				}
			}
		}
		for (size_t t = 0; t < shapes.GetTriangleCount(); t++)
			addTriangle(shapes.Vertices[shapes.Indices[t * 3]], shapes.Vertices[shapes.Indices[t * 3 + 1]], shapes.Vertices[shapes.Indices[t * 3 + 2]]);

		for (entt::entity handle : scene.GetActiveEntitiesWith<TerrainComponent>())
			AddTerrain(geometry, scene, Entity(handle, &scene), area);

		// Voxel terrains walk as their surface's triangles, a chunk at a time: a chunk wholly outside the area
		// is passed over without looking at its triangles.
		for (entt::entity handle : scene.GetActiveEntitiesWith<VoxelTerrainComponent>())
		{
			Entity entity(handle, &scene);
			const VoxelTerrainComponent& terrain = entity.GetComponent<VoxelTerrainComponent>();
			if (!terrain.Collision || !terrain.RuntimeRender)
				continue;
			const glm::mat4 world = scene.GetWorldTransform(entity);
			const VoxelRenderData& render = *terrain.RuntimeRender;
			for (size_t chunk = 0; chunk < render.GetChunkCount(); chunk++)
			{
				const Ref<Mesh>& mesh = render.GetChunkMesh(static_cast<int>(chunk));
				if (!mesh)
					continue;
				if (area)
				{
					AABB bounds;
					const AABB& local = mesh->GetBoundingBox();
					for (int corner = 0; corner < 8; corner++)
					{
						const glm::vec3 point((corner & 1) ? local.Max.x : local.Min.x, (corner & 2) ? local.Max.y : local.Min.y,
							(corner & 4) ? local.Max.z : local.Min.z);
						bounds.Expand(glm::vec3(world * glm::vec4(point, 1.0f)));
					}
					if (!Overlaps(area, bounds))
						continue;
				}
				for (const Submesh& submesh : mesh->GetSubmeshes())
				{
					const glm::mat4 toWorld = world * submesh.Transform;
					const auto corner = [&](uint32_t i)
					{
						const uint32_t index = mesh->GetIndices()[submesh.BaseIndex + i];
						return glm::vec3(toWorld * glm::vec4(mesh->GetVertices()[submesh.BaseVertex + index].Position, 1.0f));
					};
					for (uint32_t i = 0; i + 2 < submesh.IndexCount; i += 3)
						addTriangle(corner(i), corner(i + 1), corner(i + 2));
				}
			}
		}

		for (entt::entity handle : scene.GetActiveEntitiesWith<NavLinkComponent>())
		{
			Entity entity(handle, &scene);
			NavLinkComponent link = entity.GetComponent<NavLinkComponent>();
			link.Clamp();
			const glm::mat4 world = scene.GetWorldTransform(entity);
			NavMeshLink baked;
			baked.Start = glm::vec3(world[3]);
			baked.End = glm::vec3(world * glm::vec4(link.End, 1.0f));
			baked.TwoWay = link.TwoWay;
			baked.Kind = link.Kind;
			baked.Entity = entity.GetUUID();
			const float length = glm::distance(baked.Start, baked.End);
			if (!std::isfinite(length))
				continue;
			if (length > NavLinkComponent::MaxLength)
			{
				BW_CORE_WARN("Navigation: link '{}' is {:.1f} m long (its scale stretches it); links reach at most {:.0f} m, so it's left out",
					entity.GetName(), length, NavLinkComponent::MaxLength);
				continue;
			}
			if (!area || (baked.Start.x >= area->Min.x && baked.Start.x <= area->Max.x && baked.Start.z >= area->Min.z && baked.Start.z <= area->Max.z))
				geometry.AddLink(baked);
		}
		return geometry;
	}

	std::filesystem::path GetNavMeshPath(const std::filesystem::path& sceneFile)
	{
		std::filesystem::path path = sceneFile;
		path.replace_extension(".bnav");
		return path;
	}

	Ref<NavMesh> LoadSceneNavMesh(const std::filesystem::path& sceneFile)
	{
		const std::filesystem::path path = GetNavMeshPath(sceneFile);
		if (!FileSystem::Exists(path) || FileSystem::IsDirectory(path))
			return nullptr;
		const Buffer file = FileSystem::ReadBinaryFile(path);
		const std::vector<uint8_t> bytes(file.Data(), file.Data() + file.Size());
		std::string reason;
		Scope<NavMesh> navMesh = NavMesh::Load(bytes, reason);
		if (!navMesh)
		{
			BW_CORE_ERROR("Navigation: '{}' can't be used: {}. Bake the scene's navigation again", path.filename().string(), reason);
			return nullptr;
		}
		return Ref<NavMesh>(std::move(navMesh));
	}

	bool SaveSceneNavMesh(const NavMesh& navMesh, const std::filesystem::path& sceneFile)
	{
		const std::vector<uint8_t> bytes = navMesh.Save();
		const std::filesystem::path path = GetNavMeshPath(sceneFile);
		if (!FileSystem::WriteBinaryFile(path, bytes.data(), bytes.size()))
		{
			BW_CORE_ERROR("Navigation: couldn't write '{}'", path.string());
			return false;
		}
		return true;
	}

}
