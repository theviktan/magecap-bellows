#include "VoxelSculpting.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <array>
#include <cmath>

namespace Bellows::VoxelSculpting {

	namespace {

		// A box of voxels around a ball, one voxel wider for soft edges, clipped to the grid.
		VoxelBox BallBox(const VoxelData& data, glm::vec3 center, float radius)
		{
			VoxelBox box;
			box.Min = glm::max(glm::ivec3(glm::floor(center - radius - 1.0f)), glm::ivec3(0));
			box.Max = glm::min(glm::ivec3(glm::floor(center + radius + 1.0f)), data.GetSize() - 1);
			return box;
		}

		void Grow(VoxelBox& box, glm::ivec3 voxel)
		{
			box.Add({ voxel, voxel });
		}

		uint8_t FillOf(float amount)
		{
			return static_cast<uint8_t>(std::clamp(std::lround(amount * 255.0f), 0L, 255L));
		}

	}

	const char* VoxelToolName(VoxelTool tool)
	{
		switch (tool)
		{
			case VoxelTool::Select:		return "Select";
			case VoxelTool::Place:		return "Place";
			case VoxelTool::Remove:		return "Remove";
			case VoxelTool::Add:		return "Add";
			case VoxelTool::Dig:		return "Dig";
			case VoxelTool::Paint:		return "Paint";
			case VoxelTool::Smooth:		return "Smooth";
			case VoxelTool::Flatten:	return "Flatten";
			case VoxelTool::Box:		return "Box";
		}
		return "Select";
	}

	bool UsesBrush(VoxelTool tool)
	{
		return tool == VoxelTool::Add || tool == VoxelTool::Dig || tool == VoxelTool::Paint || tool == VoxelTool::Smooth || tool == VoxelTool::Flatten;
	}

	bool KeepsToStartPlane(VoxelTool tool)
	{
		return tool == VoxelTool::Add || tool == VoxelTool::Dig;
	}

	GridPlace GridPlace::Make(const glm::mat4& entityWorld, glm::vec3 gridOrigin, float voxelSize)
	{
		GridPlace place;
		const float size = std::max(voxelSize, 1e-6f);
		place.World = entityWorld * glm::translate(glm::mat4(1.0f), gridOrigin) * glm::scale(glm::mat4(1.0f), glm::vec3(size));
		place.ToGrid = glm::inverse(place.World);
		place.MetersPerVoxel = std::max(glm::length(glm::vec3(place.World[0])), 1e-6f);
		return place;
	}

	std::optional<VoxelHit> RayToVoxels(const VoxelData& data, const GridPlace& place, const glm::vec3& origin, const glm::vec3& direction)
	{
		const glm::vec3 gridOrigin = place.GridPoint(origin);
		const glm::vec3 gridDirection = glm::vec3(place.ToGrid * glm::vec4(direction, 0.0f));
		const float length = glm::length(gridDirection);
		if (!(length > 0.0f) || !std::isfinite(length))
			return std::nullopt;
		const glm::vec3 unit = gridDirection / length;
		const glm::vec3 size(data.GetSize());
		// Far enough to cross the whole grid from wherever the camera is.
		const float reach = glm::length(gridOrigin - size * 0.5f) + glm::length(size) + 1.0f;
		VoxelHit hit;
		if (!data.Raycast(gridOrigin, unit, reach, hit.Voxel, hit.Face))
			return std::nullopt;
		// Where the ray crosses the face it came in through.
		const int axis = hit.Face.x != 0 ? 0 : hit.Face.y != 0 ? 1 : 2;
		const float plane = static_cast<float>(hit.Voxel[axis] + (hit.Face[axis] > 0 ? 1 : 0));
		const float t = std::abs(unit[axis]) > 1e-6f ? (plane - gridOrigin[axis]) / unit[axis] : 0.0f;
		hit.Point = gridOrigin + unit * std::max(t, 0.0f);
		hit.Point = glm::clamp(hit.Point, glm::vec3(hit.Voxel), glm::vec3(hit.Voxel) + 1.0f);
		return hit;
	}

	VoxelBox BoxBetween(const VoxelHit& start, const VoxelHit& end, const BrushSettings& brush)
	{
		// Filling builds on the faces clicked; emptying digs into the voxels clicked.
		const glm::ivec3 a = brush.BoxFill ? start.Voxel + start.Face : start.Voxel;
		const glm::ivec3 b = brush.BoxFill ? end.Voxel + end.Face : end.Voxel;
		const int height = std::clamp(brush.BoxHeight, 1, BrushSettings::MaxBoxHeight);
		VoxelBox box;
		box.Min = glm::min(a, b);
		box.Max = glm::max(a, b);
		if (brush.BoxFill)
			box.Max.y = box.Min.y + height - 1;
		else
			box.Min.y = box.Max.y - height + 1;
		return box;
	}

	void VoxelPatch::Apply(VoxelData& data) const
	{
		for (const VoxelChunkState& chunk : Chunks)
			data.RestoreChunk(chunk);
	}

	VoxelPatch VoxelPatch::CaptureLike(const VoxelData& data) const
	{
		VoxelPatch now;
		now.Path = Path;
		for (const VoxelChunkState& chunk : Chunks)
			now.Chunks.push_back(data.CaptureChunk(chunk.Chunk));
		return now;
	}

	VoxelBox Paint(VoxelData& data, glm::vec3 center, float radius, uint8_t material)
	{
		VoxelBox changed;
		const VoxelBox box = BallBox(data, center, radius);
		for (int z = box.Min.z; z <= box.Max.z; z++)
			for (int y = box.Min.y; y <= box.Max.y; y++)
				for (int x = box.Min.x; x <= box.Max.x; x++)
				{
					const glm::ivec3 voxel(x, y, z);
					if (glm::length(glm::vec3(voxel) + 0.5f - center) > radius)
						continue;
					const Voxel here = data.Get(voxel);
					if (!here.IsSolid() || here.Material == material)
						continue;
					data.Set(voxel, { material, here.Fill });
					Grow(changed, voxel);
				}
		return changed;
	}

	VoxelBox Smooth(VoxelData& data, glm::vec3 center, float radius, float amount, bool smooth)
	{
		const VoxelBox box = BallBox(data, center, radius);
		VoxelBox changed;
		if (box.IsEmpty())
			return changed;
		// Every new value comes from the voxels as they were, so the order of the loop doesn't matter.
		struct Change { glm::ivec3 Where; Voxel Value; };
		std::vector<Change> changes;
		for (int z = box.Min.z; z <= box.Max.z; z++)
			for (int y = box.Min.y; y <= box.Max.y; y++)
				for (int x = box.Min.x; x <= box.Max.x; x++)
				{
					const glm::ivec3 voxel(x, y, z);
					const float distance = glm::length(glm::vec3(voxel) + 0.5f - center);
					if (distance > radius)
						continue;
					// The 27 voxels around it: how full they are on average, and the most common material.
					float total = 0.0f;
					int solid = 0;
					std::array<int, 256> counts {};
					for (int dz = -1; dz <= 1; dz++)
						for (int dy = -1; dy <= 1; dy++)
							for (int dx = -1; dx <= 1; dx++)
							{
								const glm::ivec3 near = voxel + glm::ivec3(dx, dy, dz);
								// Below the grid counts as the bottom layer, so the bottom isn't eaten away.
								const Voxel other = data.Get({ near.x, std::max(near.y, 0), near.z });
								total += static_cast<float>(other.Fill) / 255.0f;
								if (other.IsSolid())
								{
									solid++;
									counts[other.Material]++;
								}
							}
					uint8_t common = 0;
					for (int m = 1; m < 256; m++)
						if (counts[m] > counts[common])
							common = static_cast<uint8_t>(m);
					const Voxel here = data.Get(voxel);
					Voxel next = here;
					if (smooth)
					{
						// Softer toward the brush's edge.
						const float weight = std::clamp(amount, 0.0f, 1.0f) * (1.0f - 0.5f * distance / std::max(radius, 1e-3f));
						const float fill = std::lerp(static_cast<float>(here.Fill) / 255.0f, total / 27.0f, weight);
						const uint8_t level = FillOf(fill);
						next = level == 0 ? Voxel {} : Voxel { here.IsSolid() ? here.Material : common, level };
					}
					else
					{
						// Blocky: a voxel goes with what most of the voxels around it are.
						if (solid >= 14 && !here.IsSolid())
							next = { common, 255 };
						else if (solid <= 13 && here.IsSolid())
							next = {};
					}
					if (!(next == here))
						changes.push_back({ voxel, next });
				}
		for (const Change& change : changes)
		{
			data.Set(change.Where, change.Value);
			Grow(changed, change.Where);
		}
		return changed;
	}

	VoxelBox Flatten(VoxelData& data, glm::vec3 center, float radius, float level, uint8_t material, bool smooth)
	{
		VoxelBox changed;
		const VoxelBox ball = BallBox(data, center, radius);
		if (ball.IsEmpty())
			return changed;
		// A column under the brush's disc, from a radius below the level to a radius above it.
		const int low = std::max(0, static_cast<int>(std::floor(level - radius)) - 1);
		const int high = std::min(data.GetSize().y - 1, static_cast<int>(std::floor(level + radius)) + 1);
		for (int z = ball.Min.z; z <= ball.Max.z; z++)
			for (int x = ball.Min.x; x <= ball.Max.x; x++)
			{
				const glm::vec2 offset = glm::vec2(static_cast<float>(x) + 0.5f, static_cast<float>(z) + 0.5f) - glm::vec2(center.x, center.z);
				if (glm::length(offset) > radius)
					continue;
				for (int y = low; y <= high; y++)
				{
					const glm::ivec3 voxel(x, y, z);
					const Voxel here = data.Get(voxel);
					// How far under the level the voxel's middle is: the surface passes where that's 0.
					const float below = level - (static_cast<float>(y) + 0.5f);
					const float amount = smooth ? std::clamp(below + 0.5f, 0.0f, 1.0f) : (below > 0.0f ? 1.0f : 0.0f);
					Voxel next;
					if (amount > 0.0f)
						next = { here.IsSolid() ? here.Material : material, std::max<uint8_t>(FillOf(amount), 1) };
					if (!(next == here))
					{
						data.Set(voxel, next);
						Grow(changed, voxel);
					}
				}
			}
		return changed;
	}

	std::optional<VoxelBox> VoxelStroke::GetBox() const
	{
		if (!m_Active || m_Tool != VoxelTool::Box)
			return std::nullopt;
		return BoxBetween(m_Start, m_Last, m_Brush);
	}

	void VoxelStroke::Begin(VoxelTool tool, UUID entity, const std::string& path, const VoxelHit& start, const BrushSettings& brush)
	{
		m_Active = tool != VoxelTool::Select;
		m_Tool = tool;
		m_Entity = entity;
		m_Path = path;
		m_Start = start;
		m_Last = start;
		m_Brush = brush;
		m_Placed = false;
		m_SmoothTime = 0.0f;
		m_FlattenLevel = start.Point.y;
		m_Before.clear();
		m_Changed = false;
	}

	std::optional<VoxelHit> VoxelStroke::OnStartPlane(const GridPlace& place, const glm::vec3& origin, const glm::vec3& direction) const
	{
		const glm::vec3 normal(m_Start.Face);
		if (!m_Active || glm::length(normal) < 0.5f)
			return std::nullopt;
		const glm::vec3 gridOrigin = place.GridPoint(origin);
		const glm::vec3 gridDirection = glm::vec3(place.ToGrid * glm::vec4(direction, 0.0f));
		const float facing = glm::dot(gridDirection, normal);
		if (facing > -1e-6f)
			return std::nullopt;
		const float t = glm::dot(m_Start.Point - gridOrigin, normal) / facing;
		if (!(t >= 0.0f) || !std::isfinite(t))
			return std::nullopt;
		VoxelHit hit;
		hit.Point = gridOrigin + gridDirection * t;
		hit.Face = m_Start.Face;
		hit.Voxel = glm::ivec3(glm::floor(hit.Point - normal * 0.5f));
		return hit;
	}

	void VoxelStroke::Keep(const VoxelData& data, const VoxelBox& box)
	{
		for (const glm::ivec3& chunk : data.ChunksIn(box))
		{
			const auto key = std::make_tuple(chunk.x, chunk.y, chunk.z);
			if (!m_Before.contains(key))
				m_Before.emplace(key, data.CaptureChunk(chunk));
		}
	}

	VoxelBox VoxelStroke::Step(VoxelData& data, const VoxelHit& hit, const BrushSettings& brush, float radius, bool smooth, float seconds)
	{
		VoxelBox changed;
		if (!m_Active)
			return changed;
		m_Last = hit;
		m_Brush = brush;
		m_Smooth = smooth;
		const float r = std::max(radius, 0.01f);
		const uint8_t material = std::max<uint8_t>(brush.Material, 1);
		switch (m_Tool)
		{
			case VoxelTool::Select:
				break;
			case VoxelTool::Place:
			case VoxelTool::Remove:
			{
				// Once a stroke: holding the mouse would otherwise build a column toward the camera.
				if (m_Placed)
					break;
				m_Placed = true;
				const glm::ivec3 voxel = m_Tool == VoxelTool::Place ? hit.Voxel + hit.Face : hit.Voxel;
				if (!data.Contains(voxel))
					break;
				Keep(data, { voxel, voxel });
				const Voxel next = m_Tool == VoxelTool::Place ? Voxel { material, 255 } : Voxel {};
				if (!(data.Get(voxel) == next) && data.Set(voxel, next))
					changed = { voxel, voxel };
				break;
			}
			case VoxelTool::Add:
			case VoxelTool::Dig:
				Keep(data, BallBox(data, hit.Point, r));
				changed = data.SetSphere(hit.Point, r, m_Tool == VoxelTool::Add ? material : uint8_t(0), smooth);
				break;
			case VoxelTool::Paint:
				Keep(data, BallBox(data, hit.Point, r));
				changed = Paint(data, hit.Point, r, material);
				break;
			case VoxelTool::Smooth:
				Keep(data, BallBox(data, hit.Point, r + 1.0f));
				if (smooth)
					changed = Smooth(data, hit.Point, r, std::clamp(brush.Strength * seconds * 8.0f, 0.0f, 1.0f), true);
				else
				{
					// A blocky pass is all or nothing, so stronger brushes pass more often.
					m_SmoothTime += seconds;
					if (m_SmoothTime >= std::lerp(0.4f, 0.05f, std::clamp(brush.Strength, 0.0f, 1.0f)))
					{
						m_SmoothTime = 0.0f;
						changed = Smooth(data, hit.Point, r, 1.0f, false);
					}
				}
				break;
			case VoxelTool::Flatten:
			{
				VoxelBox reach = BallBox(data, hit.Point, r);
				reach.Min.y = std::max(0, static_cast<int>(std::floor(m_FlattenLevel - r)) - 1);
				reach.Max.y = std::min(data.GetSize().y - 1, static_cast<int>(std::floor(m_FlattenLevel + r)) + 1);
				Keep(data, reach);
				changed = Flatten(data, hit.Point, r, m_FlattenLevel, material, smooth);
				break;
			}
			case VoxelTool::Box:
				// Made when the mouse lets go.
				break;
		}
		m_Changed = m_Changed || !changed.IsEmpty();
		return changed;
	}

	std::optional<VoxelPatch> VoxelStroke::End(VoxelData& data)
	{
		if (!m_Active)
			return std::nullopt;
		if (m_Tool == VoxelTool::Box)
		{
			const VoxelBox box = BoxBetween(m_Start, m_Last, m_Brush);
			Keep(data, box);
			const uint8_t material = m_Brush.BoxFill ? std::max<uint8_t>(m_Brush.Material, 1) : uint8_t(0);
			// Whole voxels: a voxel is in when its middle is inside the box's faces.
			const VoxelBox changed = data.SetBox(glm::vec3(box.Min), glm::vec3(box.Max + 1), material, false);
			m_Changed = m_Changed || !changed.IsEmpty();
		}
		m_Active = false;
		if (!m_Changed)
		{
			m_Before.clear();
			return std::nullopt;
		}
		VoxelPatch patch;
		patch.Path = m_Path;
		for (auto& [key, chunk] : m_Before)
			patch.Chunks.push_back(std::move(chunk));
		m_Before.clear();
		return patch;
	}

	void VoxelStroke::Cancel()
	{
		m_Active = false;
		m_Before.clear();
		m_Changed = false;
	}

}
