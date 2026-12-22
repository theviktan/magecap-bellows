#pragma once

#include "Bellows/Core/Base.h"
#include "Bellows/Core/UUID.h"
#include "Bellows/Scene/VoxelData.h"

#include <glm/glm.hpp>

#include <map>
#include <optional>
#include <string>
#include <tuple>
#include <vector>

// What the editor's voxel terrain tools do, kept apart from the UI so the tests can drive it: where the
// mouse's ray meets a voxel terrain, what a stroke of each tool does to its voxels, and the chunks undo
// puts back.
namespace Bellows::VoxelSculpting {

	enum class VoxelTool : uint8_t
	{
		Select = 0,	// No tool: clicks pick and the gizmo moves
		Place,		// One block on the face clicked
		Remove,		// The block clicked
		Add,		// A ball of the material where the brush is
		Dig,		// A ball emptied
		Paint,		// Solid voxels in the ball take the material
		Smooth,		// Rounds off bumps and fills dips
		Flatten,	// Levels to the height where the stroke started
		Box,		// Drag from corner to corner; filled or emptied when the mouse lets go
	};

	const char* VoxelToolName(VoxelTool tool);
	// True for the tools that work with a ball the size of the brush's radius.
	bool UsesBrush(VoxelTool tool);
	// Add and Dig keep to the plane their stroke started on: otherwise the mouse's ray meets what the stroke
	// just added (or the hole it dug), and a drag climbs toward the camera instead of running along the ground.
	bool KeepsToStartPlane(VoxelTool tool);

	struct BrushSettings
	{
		static constexpr float MinRadius = 0.05f;
		static constexpr float MaxRadius = 64.0f;
		static constexpr int MaxBoxHeight = 64;

		float Radius = 2.0f;		// Meters
		float Strength = 0.5f;		// 0-1: how fast Smooth works
		uint8_t Material = 1;		// Place, Add, Paint, Flatten's fill and Box's fill
		bool BoxFill = true;		// Box fills (up from the clicked faces) or empties (down into them)
		int BoxHeight = 1;			// Voxels
	};

	// Where a terrain's grid is: its entity's world transform and its voxel size, giving grid units (a
	// voxel's corner at its coordinates) from world positions and back.
	struct GridPlace
	{
		glm::mat4 World { 1.0f };		// Grid units to world
		glm::mat4 ToGrid { 1.0f };		// World to grid units
		float MetersPerVoxel = 1.0f;	// Along the grid's x axis, with the entity's scale

		static GridPlace Make(const glm::mat4& entityWorld, glm::vec3 gridOrigin, float voxelSize);
		glm::vec3 GridPoint(const glm::vec3& world) const { return glm::vec3(ToGrid * glm::vec4(world, 1.0f)); }
		glm::vec3 WorldPoint(const glm::vec3& grid) const { return glm::vec3(World * glm::vec4(grid, 1.0f)); }
	};

	// The voxel a ray meets: which one, the face it came in through (outward, one axis), and where (grid units).
	struct VoxelHit
	{
		glm::ivec3 Voxel { 0 };
		glm::ivec3 Face { 0, 1, 0 };
		glm::vec3 Point { 0.0f };
	};

	// Where a ray (world space) first meets a solid voxel; nothing when it misses.
	std::optional<VoxelHit> RayToVoxels(const VoxelData& data, const GridPlace& place, const glm::vec3& origin, const glm::vec3& direction);

	// The box a Box stroke from 'start' to 'end' fills or empties.
	VoxelBox BoxBetween(const VoxelHit& start, const VoxelHit& end, const BrushSettings& brush);

	// Chunks of one voxel file as they were. Put back with Apply.
	struct VoxelPatch
	{
		std::string Path;
		std::vector<VoxelChunkState> Chunks;

		void Apply(VoxelData& data) const;
		// The same chunks as they are in 'data' now (for redo).
		VoxelPatch CaptureLike(const VoxelData& data) const;
	};

	// One stroke of a tool, from the mouse going down to it letting go. Each Step works where the mouse is
	// that frame; End finishes it (a box is made then) and gives the chunks as they were before, for undo.
	class VoxelStroke
	{
	public:
		bool IsActive() const { return m_Active; }
		VoxelTool GetTool() const { return m_Tool; }
		UUID GetEntity() const { return m_Entity; }
		// A Box stroke's corners so far (for drawing it).
		std::optional<VoxelBox> GetBox() const;

		void Begin(VoxelTool tool, UUID entity, const std::string& path, const VoxelHit& start, const BrushSettings& brush);
		// Where a ray (world space) meets the plane through the stroke's first point, facing out of the face
		// it started on; nothing when the ray runs along it or away.
		std::optional<VoxelHit> OnStartPlane(const GridPlace& place, const glm::vec3& origin, const glm::vec3& direction) const;
		// Applies the tool at 'hit' for 'seconds'; 'radius' is the brush's in voxels. Returns the voxels changed.
		VoxelBox Step(VoxelData& data, const VoxelHit& hit, const BrushSettings& brush, float radius, bool smooth, float seconds);
		// Ends the stroke; the patch to undo it with, or nothing when it changed nothing.
		std::optional<VoxelPatch> End(VoxelData& data);
		void Cancel();
	private:
		// Keeps the chunks of 'box' as they are, the first time the stroke reaches each.
		void Keep(const VoxelData& data, const VoxelBox& box);
	private:
		bool m_Active = false;
		VoxelTool m_Tool = VoxelTool::Select;
		UUID m_Entity = 0;
		std::string m_Path;
		VoxelHit m_Start;
		VoxelHit m_Last;
		BrushSettings m_Brush;
		bool m_Smooth = false;
		bool m_Placed = false;			// Place and Remove act once a stroke
		float m_SmoothTime = 0.0f;		// A blocky Smooth's time since its last pass
		float m_FlattenLevel = 0.0f;	// Grid units
		std::map<std::tuple<int, int, int>, VoxelChunkState> m_Before;
		bool m_Changed = false;
	};

	// Each tool's work on the voxels, on its own; each returns the voxels it changed.
	VoxelBox Paint(VoxelData& data, glm::vec3 center, float radius, uint8_t material);
	VoxelBox Smooth(VoxelData& data, glm::vec3 center, float radius, float amount, bool smooth);
	VoxelBox Flatten(VoxelData& data, glm::vec3 center, float radius, float level, uint8_t material, bool smooth);

}
