#include "TerrainSculpting.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace Bellows::TerrainSculpting {

	namespace {

		float CellSize(const TerrainData& data, float size) { return size / static_cast<float>(data.GetResolution()); }

		// A local position on the terrain's grid, in samples.
		glm::vec2 LocalToGrid(const TerrainData& data, float size, const glm::vec3& local)
		{
			return (glm::vec2(local.x, local.z) + size * 0.5f) / CellSize(data, size);
		}

		// Whether a local point is at or under the ground, over a cell that isn't a hole.
		bool IsUnderGround(const TerrainData& data, float size, const glm::vec3& local)
		{
			const glm::vec2 grid = LocalToGrid(data, size, local);
			const float last = static_cast<float>(data.GetResolution());
			if (grid.x < 0.0f || grid.y < 0.0f || grid.x > last || grid.y > last)
				return false;
			const uint32_t cellX = std::min(static_cast<uint32_t>(grid.x), data.GetResolution() - 1);
			const uint32_t cellZ = std::min(static_cast<uint32_t>(grid.y), data.GetResolution() - 1);
			return !data.IsHole(cellX, cellZ) && local.y <= data.SampleHeight(grid.x, grid.y);
		}

	}

	const char* TerrainToolName(TerrainTool tool)
	{
		switch (tool)
		{
			case TerrainTool::Select:		return "Select";
			case TerrainTool::Raise:		return "Raise";
			case TerrainTool::Lower:		return "Lower";
			case TerrainTool::Smooth:		return "Smooth";
			case TerrainTool::Flatten:		return "Flatten";
			case TerrainTool::Paint:		return "Paint";
			case TerrainTool::Holes:		return "Holes";
			case TerrainTool::FillHoles:	return "Fill Holes";
		}
		return "Select";
	}

	std::optional<glm::vec3> RayToTerrain(const TerrainData& data, float size, const glm::mat4& world, const glm::vec3& origin, const glm::vec3& direction)
	{
		const float determinant = glm::determinant(glm::mat3(world));
		if (!std::isfinite(determinant) || std::abs(determinant) < 1e-12f || glm::length(direction) < 1e-12f)
			return std::nullopt;
		const glm::mat4 toLocal = glm::inverse(world);
		const glm::vec3 start = glm::vec3(toLocal * glm::vec4(origin, 1.0f));
		const glm::vec3 along = glm::normalize(glm::vec3(toLocal * glm::vec4(direction, 0.0f)));

		// Only the box the terrain fills is searched.
		const glm::vec2 heights = data.GetHeightRange();
		const float half = size * 0.5f;
		const glm::vec3 low(-half, heights.x - 0.01f, -half), high(half, heights.y + 0.01f, half);
		float enter = 0.0f, leave = std::numeric_limits<float>::max();
		for (int axis = 0; axis < 3; axis++)
		{
			if (std::abs(along[axis]) < 1e-9f)
			{
				if (start[axis] < low[axis] || start[axis] > high[axis])
					return std::nullopt;
				continue;
			}
			float entering = (low[axis] - start[axis]) / along[axis];
			float leaving = (high[axis] - start[axis]) / along[axis];
			if (entering > leaving)
				std::swap(entering, leaving);
			enter = std::max(enter, entering);
			leave = std::min(leave, leaving);
		}
		if (enter > leave)
			return std::nullopt;

		// March half a cell at a time, then narrow the step where the ray went under the ground.
		const float step = CellSize(data, size) * 0.5f;
		float previous = enter;
		if (IsUnderGround(data, size, start + along * enter))
			return glm::vec3(world * glm::vec4(start + along * enter, 1.0f));
		for (float t = enter + step; previous < leave; t += step)
		{
			const float at = std::min(t, leave);
			if (IsUnderGround(data, size, start + along * at))
			{
				float above = previous, below = at;
				for (int i = 0; i < 24; i++)
				{
					const float middle = (above + below) * 0.5f;
					(IsUnderGround(data, size, start + along * middle) ? below : above) = middle;
				}
				return glm::vec3(world * glm::vec4(start + along * below, 1.0f));
			}
			previous = at;
		}
		return std::nullopt;
	}

	TerrainPatch TerrainPatch::Capture(UUID entity, const TerrainData& data, const TerrainRegion& region)
	{
		TerrainPatch patch;
		patch.Entity = entity;
		const int last = static_cast<int>(data.GetResolution());
		patch.Region = { std::max(region.MinX, 0), std::max(region.MinZ, 0), std::min(region.MaxX, last), std::min(region.MaxZ, last) };
		if (patch.Region.IsEmpty())
			return patch;
		for (int z = patch.Region.MinZ; z <= patch.Region.MaxZ; z++)
		{
			for (int x = patch.Region.MinX; x <= patch.Region.MaxX; x++)
			{
				patch.Heights.push_back(data.GetHeight(static_cast<uint32_t>(x), static_cast<uint32_t>(z)));
				for (uint32_t layer = 0; layer < TerrainData::c_MaxLayers; layer++)
					patch.Weights.push_back(data.GetWeight(static_cast<uint32_t>(x), static_cast<uint32_t>(z), layer));
			}
		}
		for (int z = patch.Region.MinZ; z <= std::min(patch.Region.MaxZ, last - 1); z++)
			for (int x = patch.Region.MinX; x <= std::min(patch.Region.MaxX, last - 1); x++)
				patch.Holes.push_back(data.IsHole(static_cast<uint32_t>(x), static_cast<uint32_t>(z)) ? 1 : 0);
		return patch;
	}

	void TerrainPatch::Apply(TerrainData& data) const
	{
		data.RestoreRegion(Region, Heights, Weights, Holes);
	}

	void TerrainStroke::Begin(TerrainTool tool, UUID entity, const TerrainData& data, float size, const glm::mat4& world, const glm::vec3& start)
	{
		m_Active = tool != TerrainTool::Select;
		m_Tool = tool;
		m_Entity = entity;
		m_Before = data.Clone();
		m_Changed = {};
		const glm::vec3 local = glm::vec3(glm::inverse(world) * glm::vec4(start, 1.0f));
		const glm::vec2 grid = LocalToGrid(data, size, local);
		m_FlattenHeight = data.SampleHeight(grid.x, grid.y);
	}

	TerrainRegion TerrainStroke::Step(TerrainData& data, float size, const glm::mat4& world, const glm::vec3& position, const BrushSettings& brush, float seconds)
	{
		if (!m_Active || data.GetResolution() != m_Before->GetResolution())
			return {};
		// A slow frame shouldn't dig a pit: a step counts for at most a tenth of a second.
		seconds = std::clamp(seconds, 0.0f, 0.1f);
		const glm::vec3 local = glm::vec3(glm::inverse(world) * glm::vec4(position, 1.0f));
		const glm::vec2 center = LocalToGrid(data, size, local);
		const float scale = std::max(glm::length(glm::vec3(world[0])), 1e-6f);
		const float radius = brush.Radius / (CellSize(data, size) * scale);
		const float strength = std::clamp(brush.Strength, 0.0f, 1.0f);
		// Raising runs at up to the brush's own radius in meters a second; the blends close a share of
		// the gap every frame, so they reach the same result whatever the frame rate.
		const float rise = strength * std::max(brush.Radius, 0.5f) * seconds / std::max(glm::length(glm::vec3(world[1])), 1e-6f);
		const float blend = 1.0f - std::pow(1.0f - strength * 0.95f, seconds * 10.0f);

		TerrainRegion changed;
		switch (m_Tool)
		{
			case TerrainTool::Select:		break;
			case TerrainTool::Raise:		changed = data.ApplyBrush(TerrainBrush::Raise, center, radius, rise); break;
			case TerrainTool::Lower:		changed = data.ApplyBrush(TerrainBrush::Lower, center, radius, rise); break;
			case TerrainTool::Smooth:		changed = data.ApplyBrush(TerrainBrush::Smooth, center, radius, blend); break;
			case TerrainTool::Flatten:		changed = data.ApplyBrush(TerrainBrush::Flatten, center, radius, blend, m_FlattenHeight); break;
			case TerrainTool::Paint:		changed = data.Paint(std::min(brush.Layer, TerrainData::c_MaxLayers - 1), center, radius, blend); break;
			case TerrainTool::Holes:		changed = data.SetHoles(center, radius, true); break;
			case TerrainTool::FillHoles:	changed = data.SetHoles(center, radius, false); break;
		}
		m_Changed.Add(changed);
		return changed;
	}

	std::optional<TerrainPatch> TerrainStroke::End()
	{
		if (!m_Active)
			return std::nullopt;
		std::optional<TerrainPatch> patch;
		if (!m_Changed.IsEmpty())
			patch = TerrainPatch::Capture(m_Entity, *m_Before, m_Changed);
		Cancel();
		return patch;
	}

	void TerrainStroke::Cancel()
	{
		m_Active = false;
		m_Before = nullptr;
		m_Changed = {};
	}

}
