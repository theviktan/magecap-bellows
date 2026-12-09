#pragma once

#include "Bellows/Core/Base.h"
#include "Bellows/Core/UUID.h"
#include "Bellows/Math/AABB.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

class dtNavMesh;
class dtNavMeshQuery;

namespace Bellows {

	// The agents a navmesh is baked for. A wider or taller agent than this can still walk it, but may
	// brush walls or ceilings.
	struct NavMeshSettings
	{
		float AgentRadius = 0.4f;		// Meters kept from walls
		float AgentHeight = 1.8f;		// Meters of headroom needed
		float MaxClimb = 0.4f;			// Highest step walked up, meters
		float MaxSlope = 45.0f;			// Steepest ground walked, degrees

		static constexpr float MinRadius = 0.05f, MaxRadius = 5.0f;
		static constexpr float MinHeight = 0.1f, MaxHeight = 20.0f;
		static constexpr float MaxClimbLimit = 5.0f;
		static constexpr float MaxSlopeLimit = 89.0f;

		// The same settings, every value held to its range (and a NaN to the default).
		NavMeshSettings Clamped() const;
		bool operator==(const NavMeshSettings&) const = default;
	};

	// How an agent gets from one end of a navigation link to the other.
	enum class NavLinkKind : uint8_t
	{
		Jump = 0,		// Through the air in an arc
		Climb			// Straight up or down at the lower end, then across (a ladder)
	};

	// A rectangle of a terrain's height grid to bake from: its heights and holes, copied, so a bake on
	// another thread never reads a terrain the game is changing.
	struct NavMeshTerrain
	{
		glm::mat4 GridToWorld { 1.0f };	// (sample x, height, sample z) of the whole grid to world space
		uint32_t FirstX = 0, FirstZ = 0;	// The rectangle's first sample
		uint32_t SamplesX = 0, SamplesZ = 0;
		std::vector<float> Heights;		// SamplesX by SamplesZ, row by row
		std::vector<uint8_t> Holes;		// One per cell, (SamplesX - 1) by (SamplesZ - 1): 1 where it's a hole
		AABB Bounds;						// In world space

		size_t GetCellCount() const { return SamplesX > 1 && SamplesZ > 1 ? static_cast<size_t>(SamplesX - 1) * (SamplesZ - 1) : 0; }
	};

	// A link agents may take between two places on the navmesh that aren't walkably connected: a gap to
	// jump, a ledge to drop from, a ladder. Each end must lie within LinkReach of the navmesh.
	struct NavMeshLink
	{
		glm::vec3 Start { 0.0f };
		glm::vec3 End { 0.0f };
		bool TwoWay = true;			// Also from End to Start
		NavLinkKind Kind = NavLinkKind::Jump;
		UUID Entity = 0;				// The NavLink's entity, told to scripts when agents cross it
	};

	// What a navmesh is baked from, in world space: triangles (colliders), terrains and links.
	struct NavMeshGeometry
	{
		std::vector<glm::vec3> Vertices;
		std::vector<uint32_t> Indices;	// Three per triangle
		std::vector<NavMeshTerrain> Terrains;
		std::vector<NavMeshLink> Links;
		AABB Bounds;

		void AddTriangle(const glm::vec3& a, const glm::vec3& b, const glm::vec3& c);
		void AddTerrain(NavMeshTerrain terrain);
		void AddLink(const NavMeshLink& link);
		size_t GetTriangleCount() const { return Indices.size() / 3; }
		size_t GetTerrainCellCount() const;
		bool IsEmpty() const { return GetTriangleCount() == 0 && GetTerrainCellCount() == 0; }
		// Changes when any triangle does: a baked navmesh with another hash is out of date.
		uint64_t ComputeHash(const NavMeshSettings& settings) const;
	};

	// Where a link's crossing goes, as baked: what an agent crossing it needs.
	struct NavMeshLinkInfo
	{
		UUID Entity = 0;
		NavLinkKind Kind = NavLinkKind::Jump;
		bool operator==(const NavMeshLinkInfo&) const = default;
	};

	// A walkable surface for agents, baked with Recast and searched with Detour. It's built in square
	// tiles, on the job system's workers, so a big world is baked piece by piece and part of it can be
	// baked again (Rebake) while the rest stays as it was.
	class NavMesh
	{
	public:
		static constexpr float TileSize = 32.0f;				// Meters
		static constexpr int MaxTiles = 16384;					// 4096 x 4096 m in all (any shape)
		static constexpr size_t MaxTriangles = 4'000'000;
		static constexpr size_t MaxTerrainCells = 64'000'000;	// 8000 x 8000
		static constexpr size_t MaxLinks = 65536;
		static constexpr size_t MaxPathCorners = 256;
		static constexpr float LinkReach = 0.5f;				// Meters a link's end may lie from the navmesh, past the agents' radius
		static constexpr unsigned short WalkableFlag = 1;		// Detour flags of polygons agents walk on, links included

		~NavMesh();
		NavMesh(const NavMesh&) = delete;
		NavMesh& operator=(const NavMesh&) = delete;

		// Bakes 'geometry'. Null, with the reason in 'error', when nothing could be baked.
		static Scope<NavMesh> Build(const NavMeshGeometry& geometry, const NavMeshSettings& settings, std::string& error);
		// A copy of 'navMesh' with the tiles that 'area' touches baked again from 'geometry' (what lies in
		// and around the area), on the same grid and with the same settings; tiles beyond the navmesh's
		// grid stay unbaked. Its source hash is 0: it wasn't baked from one whole scene. Null, with the
		// reason in 'error', when 'area' misses the grid.
		static Scope<NavMesh> Rebake(const NavMesh& navMesh, const NavMeshGeometry& geometry, const AABB& area, std::string& error);
		// The world-space box of the tiles 'area' touches (with the border a tile's bake reads around
		// it): what geometry a Rebake of 'area' needs. Invalid when 'area' misses the grid.
		AABB GetRebakeBounds(const AABB& area) const;
		// Reads what Save wrote. Null, with the reason in 'error', for a file that isn't a whole, valid navmesh.
		static Scope<NavMesh> Load(const std::vector<uint8_t>& bytes, std::string& error);
		std::vector<uint8_t> Save() const;

		const NavMeshSettings& GetSettings() const { return m_Settings; }
		// The NavMeshGeometry::ComputeHash of what it was baked from.
		uint64_t GetSourceHash() const { return m_SourceHash; }
		int GetTileCount() const;
		int GetPolygonCount() const;	// Ground polygons (links not counted)
		// The height of its voxel cells, meters: its surface lies up to this far above the ground it was baked from.
		float GetCellHeight() const;

		// The corners of the shortest path from start to end, both ends included; empty when either end
		// is off the navmesh or nothing connects them. When the end can't be reached, the path goes as
		// close as it can.
		std::vector<glm::vec3> FindPath(const glm::vec3& start, const glm::vec3& end) const;
		// The nearest point on the navmesh within 'searchDistance' meters (sideways; agents' height up
		// and down), if any.
		std::optional<glm::vec3> FindNearestPoint(const glm::vec3& point, float searchDistance) const;
		// True when an agent can stand at 'point': over the navmesh, within a step of its surface.
		bool IsNavigable(const glm::vec3& point) const;

		// Every walkable triangle, three corners each, for drawing the navmesh.
		void GetTriangles(std::vector<glm::vec3>& outCorners) const;
		// Every baked link, as two points each (start, end), for drawing the navmesh.
		void GetLinks(std::vector<glm::vec3>& outEnds) const;
		int GetLinkCount() const;

		// What the link with Detour's user id 'id' is; null for an id it doesn't have.
		const NavMeshLinkInfo* GetLinkInfo(uint32_t id) const { return id < m_Links.size() ? &m_Links[id] : nullptr; }

		dtNavMesh* GetDetourNavMesh() const { return m_NavMesh; }
	private:
		NavMesh() = default;
		bool Init(const glm::vec3& origin, int tilesX, int tilesZ, std::string& error);
		// Bakes the tiles from (x0, z0) to (x1, z1), inclusive, on the job system, and adds them.
		void BakeTiles(const NavMeshGeometry& geometry, int x0, int z0, int x1, int z1, float minY, float maxY);
		// The id of 'info' in m_Links, added when it's new.
		uint32_t GetLinkId(const NavMeshLinkInfo& info);
	private:
		NavMeshSettings m_Settings;
		uint64_t m_SourceHash = 0;
		glm::vec3 m_Origin { 0.0f };
		int m_TilesX = 0;
		int m_TilesZ = 0;
		dtNavMesh* m_NavMesh = nullptr;
		dtNavMeshQuery* m_Query = nullptr;
		std::vector<NavMeshLinkInfo> m_Links;	// By Detour's user id
	};

}
