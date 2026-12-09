#pragma once

#include "Bellows/Core/Base.h"
#include "Bellows/Core/UUID.h"
#include "Bellows/Scene/TerrainData.h"

#include <glm/glm.hpp>

#include <optional>
#include <vector>

// What the editor's terrain tools do, kept apart from the UI so the tests can drive it: where the
// mouse's ray meets a terrain, what a stroke of each tool does to the ground, and the patches of ground
// undo puts back.
namespace Bellows::TerrainSculpting {

	enum class TerrainTool : uint8_t
	{
		Select = 0,	// No tool: clicks pick and the gizmo moves
		Raise,
		Lower,
		Smooth,
		Flatten,	// To the height under the brush where the stroke started
		Paint,
		Holes,
		FillHoles,
	};

	const char* TerrainToolName(TerrainTool tool);

	struct BrushSettings
	{
		float Radius = 6.0f;		// Meters
		float Strength = 0.5f;		// 0-1
		uint32_t Layer = 0;			// Paint's layer
	};

	// Where a ray (world space) first meets the ground of a terrain 'size' meters across under 'world',
	// holes left out; nothing when it misses.
	std::optional<glm::vec3> RayToTerrain(const TerrainData& data, float size, const glm::mat4& world, const glm::vec3& origin, const glm::vec3& direction);

	// A rectangle of a terrain as it was: its heights, weights and holes. Put back with Apply.
	struct TerrainPatch
	{
		UUID Entity = 0;
		TerrainRegion Region;			// Samples; holes cover the cells from Min to Max - 1
		std::vector<float> Heights;
		std::vector<uint8_t> Weights;
		std::vector<uint8_t> Holes;		// One per cell

		static TerrainPatch Capture(UUID entity, const TerrainData& data, const TerrainRegion& region);
		// Writes the patch into 'data' (nothing when its resolution changed since).
		void Apply(TerrainData& data) const;
	};

	// One stroke of a tool, from the mouse going down to it letting go. Each Step works at the brush's
	// place for that frame; End gives the ground as it was before the stroke, for undo.
	class TerrainStroke
	{
	public:
		bool IsActive() const { return m_Active; }
		TerrainTool GetTool() const { return m_Tool; }
		UUID GetEntity() const { return m_Entity; }

		// 'start' is the brush's first place (world); Flatten levels to the ground's height there.
		void Begin(TerrainTool tool, UUID entity, const TerrainData& data, float size, const glm::mat4& world, const glm::vec3& start);
		// Applies the tool at 'position' (world) for 'seconds' of brushing; returns the samples changed.
		TerrainRegion Step(TerrainData& data, float size, const glm::mat4& world, const glm::vec3& position, const BrushSettings& brush, float seconds);
		// The patch to undo the stroke with, or nothing when it changed nothing.
		std::optional<TerrainPatch> End();
		void Cancel();
	private:
		bool m_Active = false;
		TerrainTool m_Tool = TerrainTool::Select;
		UUID m_Entity = 0;
		Ref<TerrainData> m_Before;
		TerrainRegion m_Changed;
		float m_FlattenHeight = 0.0f;	// In the terrain's own space
	};

}
