#include "bwpch.h"
#include "Bellows/Scene/VoxelData.h"

#include "Bellows/Core/JobSystem.h"
#include "Bellows/Serialization/BinaryStream.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace Bellows {

	namespace {

		constexpr int c_ChunkVolume = VoxelData::c_ChunkSize * VoxelData::c_ChunkSize * VoxelData::c_ChunkSize;
		constexpr uint32_t c_FileMagic = 0x584F5642;	// "BVOX"
		constexpr uint32_t c_FileVersion = 1;
		// A change to a voxel this close to a chunk's edge also changes what the next chunk draws: a smooth
		// surface's corners reach one voxel over, and their normals one more.
		constexpr int c_NeighborReach = 2;

		Voxel Normalized(Voxel voxel)
		{
			if (voxel.Material == 0 || voxel.Fill == 0)
				return {};
			return voxel;
		}

		glm::ivec3 FloorDiv(glm::ivec3 value, int divisor)
		{
			return glm::ivec3(
				value.x >= 0 ? value.x / divisor : (value.x - divisor + 1) / divisor,
				value.y >= 0 ? value.y / divisor : (value.y - divisor + 1) / divisor,
				value.z >= 0 ? value.z / divisor : (value.z - divisor + 1) / divisor);
		}

	}

	void VoxelBox::Add(const VoxelBox& other)
	{
		if (other.IsEmpty())
			return;
		if (IsEmpty())
		{
			*this = other;
			return;
		}
		Min = glm::min(Min, other.Min);
		Max = glm::max(Max, other.Max);
	}

	VoxelData::VoxelData(glm::ivec3 size)
	{
		m_Size = glm::clamp(size, glm::ivec3(1), c_MaxSize);
		m_ChunkCount = (m_Size + c_ChunkSize - 1) / c_ChunkSize;
		m_Chunks.resize(static_cast<size_t>(m_ChunkCount.x) * m_ChunkCount.y * m_ChunkCount.z);
	}

	bool VoxelData::Contains(glm::ivec3 voxel) const
	{
		return voxel.x >= 0 && voxel.y >= 0 && voxel.z >= 0 && voxel.x < m_Size.x && voxel.y < m_Size.y && voxel.z < m_Size.z;
	}

	Voxel VoxelData::Get(glm::ivec3 voxel) const
	{
		if (!Contains(voxel))
			return {};
		const Chunk& chunk = m_Chunks[ChunkIndex(voxel / c_ChunkSize)];
		return chunk.Voxels.empty() ? chunk.Uniform : chunk.Voxels[LocalIndex(voxel % c_ChunkSize)];
	}

	bool VoxelData::Set(glm::ivec3 voxel, Voxel value)
	{
		if (!Contains(voxel))
			return false;
		value = Normalized(value);
		Chunk& chunk = m_Chunks[ChunkIndex(voxel / c_ChunkSize)];
		const int local = LocalIndex(voxel % c_ChunkSize);
		const Voxel current = chunk.Voxels.empty() ? chunk.Uniform : chunk.Voxels[local];
		if (current == value)
			return true;
		if (chunk.Voxels.empty())
			chunk.Voxels.assign(c_ChunkVolume, chunk.Uniform);
		chunk.Voxels[local] = value;
		chunk.Damage.erase(static_cast<uint16_t>(local));
		Touch(voxel);
		return true;
	}

	void VoxelData::Touch(glm::ivec3 voxel)
	{
		m_Version++;
		const glm::ivec3 first = glm::max(FloorDiv(voxel - c_NeighborReach, c_ChunkSize), glm::ivec3(0));
		const glm::ivec3 last = glm::min(FloorDiv(voxel + c_NeighborReach, c_ChunkSize), m_ChunkCount - 1);
		for (int z = first.z; z <= last.z; z++)
			for (int y = first.y; y <= last.y; y++)
				for (int x = first.x; x <= last.x; x++)
					m_Chunks[ChunkIndex({ x, y, z })].Version = m_Version;
	}

	VoxelBox VoxelData::Clip(glm::vec3 min, glm::vec3 max) const
	{
		VoxelBox box;
		if (!(min.x <= max.x && min.y <= max.y && min.z <= max.z))
			return box;
		// A voxel's middle is at its coordinates + 0.5; one voxel more on each side catches a soft edge.
		box.Min = glm::max(glm::ivec3(glm::floor(min - 1.0f)), glm::ivec3(0));
		box.Max = glm::min(glm::ivec3(glm::floor(max + 1.0f)), m_Size - 1);
		return box;
	}

	template<typename Coverage>
	VoxelBox VoxelData::ApplyShape(const VoxelBox& box, uint8_t material, bool smooth, Coverage coverage)
	{
		VoxelBox changed;
		if (box.IsEmpty())
			return changed;
		for (int z = box.Min.z; z <= box.Max.z; z++)
			for (int y = box.Min.y; y <= box.Max.y; y++)
				for (int x = box.Min.x; x <= box.Max.x; x++)
				{
					// How far inside the shape the voxel's middle is (negative outside), in voxels.
					const float depth = coverage(glm::vec3(x, y, z) + 0.5f);
					const float amount = smooth ? std::clamp(depth + 0.5f, 0.0f, 1.0f) : (depth >= 0.0f ? 1.0f : 0.0f);
					if (amount <= 0.0f)
						continue;
					const glm::ivec3 voxel(x, y, z);
					const Voxel current = Get(voxel);
					Voxel next = current;
					const uint8_t level = static_cast<uint8_t>(std::lround(amount * 255.0f));
					if (material == 0)
					{
						next.Fill = std::min<uint8_t>(current.Fill, static_cast<uint8_t>(255 - level));
					}
					else
					{
						next.Fill = std::max(current.Fill, level);
						// The shape's material takes over where the shape is more than half of the voxel.
						if (!current.IsSolid() || amount >= 0.5f)
							next.Material = material;
					}
					next = Normalized(next);
					if (next != current)
					{
						Set(voxel, next);
						changed.Add({ voxel, voxel });
					}
				}
		return changed;
	}

	VoxelBox VoxelData::SetSphere(glm::vec3 center, float radius, uint8_t material, bool smooth)
	{
		if (!(radius > 0.0f) || !std::isfinite(radius) || !std::isfinite(center.x + center.y + center.z))
			return {};
		return ApplyShape(Clip(center - radius, center + radius), material, smooth,
			[&](glm::vec3 point) { return radius - glm::length(point - center); });
	}

	VoxelBox VoxelData::SetBox(glm::vec3 min, glm::vec3 max, uint8_t material, bool smooth)
	{
		if (!std::isfinite(min.x + min.y + min.z + max.x + max.y + max.z))
			return {};
		const glm::vec3 low = glm::min(min, max), high = glm::max(min, max);
		return ApplyShape(Clip(low, high), material, smooth, [&](glm::vec3 point)
		{
			const glm::vec3 inside = glm::min(point - low, high - point);
			return std::min({ inside.x, inside.y, inside.z });
		});
	}

	void VoxelData::Fill(const std::function<Voxel(glm::ivec3)>& voxelAt)
	{
		m_Version++;
		JobSystem::ParallelFor(m_Chunks.size(), 1, [&](size_t begin, size_t end)
		{
			for (size_t index = begin; index < end; index++)
			{
				const int i = static_cast<int>(index);
				const glm::ivec3 chunkCoords(i % m_ChunkCount.x, (i / m_ChunkCount.x) % m_ChunkCount.y, i / (m_ChunkCount.x * m_ChunkCount.y));
				const glm::ivec3 origin = chunkCoords * c_ChunkSize;
				Chunk& chunk = m_Chunks[index];
				chunk.Damage.clear();
				chunk.Voxels.assign(c_ChunkVolume, Voxel {});
				bool uniform = true;
				for (int z = 0; z < c_ChunkSize; z++)
					for (int y = 0; y < c_ChunkSize; y++)
						for (int x = 0; x < c_ChunkSize; x++)
						{
							const glm::ivec3 voxel = origin + glm::ivec3(x, y, z);
							if (!Contains(voxel))
								continue;
							const Voxel value = Normalized(voxelAt(voxel));
							chunk.Voxels[LocalIndex({ x, y, z })] = value;
							uniform = uniform && value == chunk.Voxels[0];
						}
				// A chunk all one voxel (inside the grid) keeps one value. One at the grid's edge that isn't
				// all air keeps its array, so the air past the edge stays air.
				const glm::ivec3 extent = glm::min(m_Size - origin, glm::ivec3(c_ChunkSize));
				if (uniform && (extent == glm::ivec3(c_ChunkSize) || !chunk.Voxels[0].IsSolid()))
				{
					chunk.Uniform = chunk.Voxels[0];
					chunk.Voxels.clear();
					chunk.Voxels.shrink_to_fit();
				}
				chunk.Version = m_Version;
			}
		});
	}

	void VoxelData::CopyFrom(const VoxelData& other)
	{
		if (&other == this)
			return;
		const uint64_t version = std::max(m_Version, other.m_Version) + 1;
		m_Size = other.m_Size;
		m_ChunkCount = other.m_ChunkCount;
		m_Chunks = other.m_Chunks;
		m_Version = version;
		for (Chunk& chunk : m_Chunks)
			chunk.Version = version;
	}

	VoxelChunkState VoxelData::CaptureChunk(glm::ivec3 chunk) const
	{
		VoxelChunkState state;
		state.Chunk = chunk;
		if (glm::any(glm::lessThan(chunk, glm::ivec3(0))) || glm::any(glm::greaterThanEqual(chunk, m_ChunkCount)))
			return state;
		const Chunk& c = m_Chunks[ChunkIndex(chunk)];
		state.Uniform = c.Uniform;
		state.Voxels = c.Voxels;
		state.Damage.assign(c.Damage.begin(), c.Damage.end());
		return state;
	}

	void VoxelData::RestoreChunk(const VoxelChunkState& state)
	{
		if (glm::any(glm::lessThan(state.Chunk, glm::ivec3(0))) || glm::any(glm::greaterThanEqual(state.Chunk, m_ChunkCount))
			|| (!state.Voxels.empty() && state.Voxels.size() != static_cast<size_t>(c_ChunkVolume)))
			return;
		Chunk& c = m_Chunks[ChunkIndex(state.Chunk)];
		c.Uniform = state.Uniform;
		c.Voxels = state.Voxels;
		c.Damage.clear();
		for (const auto& [index, damage] : state.Damage)
			c.Damage[index] = damage;
		// Meshes reach two voxels past their chunk, so the chunks beside it build again too.
		m_Version++;
		const glm::ivec3 first = glm::max(state.Chunk - 1, glm::ivec3(0));
		const glm::ivec3 last = glm::min(state.Chunk + 1, m_ChunkCount - 1);
		for (int z = first.z; z <= last.z; z++)
			for (int y = first.y; y <= last.y; y++)
				for (int x = first.x; x <= last.x; x++)
					m_Chunks[ChunkIndex({ x, y, z })].Version = m_Version;
	}

	std::vector<glm::ivec3> VoxelData::ChunksIn(const VoxelBox& box) const
	{
		std::vector<glm::ivec3> chunks;
		if (box.IsEmpty())
			return chunks;
		const glm::ivec3 first = glm::max(FloorDiv(box.Min, c_ChunkSize), glm::ivec3(0));
		const glm::ivec3 last = glm::min(FloorDiv(box.Max, c_ChunkSize), m_ChunkCount - 1);
		for (int z = first.z; z <= last.z; z++)
			for (int y = first.y; y <= last.y; y++)
				for (int x = first.x; x <= last.x; x++)
					chunks.push_back({ x, y, z });
		return chunks;
	}

	uint8_t VoxelData::GetDamage(glm::ivec3 voxel) const
	{
		if (!Contains(voxel))
			return 0;
		const Chunk& chunk = m_Chunks[ChunkIndex(voxel / c_ChunkSize)];
		const auto it = chunk.Damage.find(static_cast<uint16_t>(LocalIndex(voxel % c_ChunkSize)));
		return it != chunk.Damage.end() ? it->second : 0;
	}

	void VoxelData::SetDamage(glm::ivec3 voxel, uint8_t damage)
	{
		if (!Contains(voxel) || !Get(voxel).IsSolid())
			return;
		Chunk& chunk = m_Chunks[ChunkIndex(voxel / c_ChunkSize)];
		const uint16_t local = static_cast<uint16_t>(LocalIndex(voxel % c_ChunkSize));
		if (damage == 0)
			chunk.Damage.erase(local);
		else
			chunk.Damage[local] = damage;
	}

	bool VoxelData::Raycast(glm::vec3 origin, glm::vec3 direction, float maxDistance, glm::ivec3& outVoxel, glm::ivec3& outFace) const
	{
		const float length = glm::length(direction);
		if (!(length > 0.0f) || !std::isfinite(length) || !std::isfinite(origin.x + origin.y + origin.z) || !(maxDistance > 0.0f))
			return false;
		direction /= length;

		// Starts where the ray enters the grid, so a ray from outside walks only the voxels it crosses.
		float start = 0.0f, end = maxDistance;
		for (int axis = 0; axis < 3; axis++)
		{
			const float low = 0.0f, high = static_cast<float>(m_Size[axis]);
			if (std::abs(direction[axis]) < 1e-12f)
			{
				if (origin[axis] < low || origin[axis] >= high)
					return false;
				continue;
			}
			float t0 = (low - origin[axis]) / direction[axis], t1 = (high - origin[axis]) / direction[axis];
			if (t0 > t1)
				std::swap(t0, t1);
			start = std::max(start, t0);
			end = std::min(end, t1);
		}
		if (start > end)
			return false;

		glm::vec3 position = origin + direction * start;
		glm::ivec3 voxel = glm::clamp(glm::ivec3(glm::floor(position)), glm::ivec3(0), m_Size - 1);
		glm::ivec3 step(0), face(0);
		glm::vec3 next(std::numeric_limits<float>::infinity()), delta(std::numeric_limits<float>::infinity());
		for (int axis = 0; axis < 3; axis++)
		{
			if (direction[axis] > 0.0f)
			{
				step[axis] = 1;
				delta[axis] = 1.0f / direction[axis];
				next[axis] = start + (static_cast<float>(voxel[axis] + 1) - position[axis]) / direction[axis];
			}
			else if (direction[axis] < 0.0f)
			{
				step[axis] = -1;
				delta[axis] = -1.0f / direction[axis];
				next[axis] = start + (static_cast<float>(voxel[axis]) - position[axis]) / direction[axis];
			}
		}
		// The face a ray from outside enters through: the axis whose plane it crossed last.
		if (start > 0.0f)
		{
			int entry = 0;
			float latest = -std::numeric_limits<float>::infinity();
			for (int axis = 0; axis < 3; axis++)
			{
				if (direction[axis] == 0.0f)
					continue;
				const float t = ((direction[axis] > 0.0f ? 0.0f : static_cast<float>(m_Size[axis])) - origin[axis]) / direction[axis];
				if (t > latest)
				{
					latest = t;
					entry = axis;
				}
			}
			face[entry] = -step[entry];
		}

		float travelled = start;
		while (travelled <= end && Contains(voxel))
		{
			if (Get(voxel).IsSolid())
			{
				outVoxel = voxel;
				outFace = face;
				return true;
			}
			int axis = 0;
			if (next.y < next[axis])
				axis = 1;
			if (next.z < next[axis])
				axis = 2;
			travelled = next[axis];
			next[axis] += delta[axis];
			voxel[axis] += step[axis];
			face = glm::ivec3(0);
			face[axis] = -step[axis];
		}
		return false;
	}

	uint64_t VoxelData::GetChunkVersion(glm::ivec3 chunk) const
	{
		return m_Chunks[ChunkIndex(chunk)].Version;
	}

	bool VoxelData::IsChunkEmpty(glm::ivec3 chunk) const
	{
		const Chunk& c = m_Chunks[ChunkIndex(chunk)];
		if (c.Voxels.empty())
			return !c.Uniform.IsSolid();
		// Only the voxels inside the grid count (a chunk at the edge reaches past it).
		const glm::ivec3 extent = glm::min(m_Size - chunk * c_ChunkSize, glm::ivec3(c_ChunkSize));
		for (int z = 0; z < extent.z; z++)
			for (int y = 0; y < extent.y; y++)
				for (int x = 0; x < extent.x; x++)
					if (c.Voxels[LocalIndex({ x, y, z })].IsSolid())
						return false;
		return true;
	}

	size_t VoxelData::CountSolid() const
	{
		size_t count = 0;
		for (int cz = 0; cz < m_ChunkCount.z; cz++)
			for (int cy = 0; cy < m_ChunkCount.y; cy++)
				for (int cx = 0; cx < m_ChunkCount.x; cx++)
				{
					const glm::ivec3 origin = glm::ivec3(cx, cy, cz) * c_ChunkSize;
					const glm::ivec3 extent = glm::min(m_Size - origin, glm::ivec3(c_ChunkSize));
					const Chunk& chunk = m_Chunks[ChunkIndex({ cx, cy, cz })];
					if (chunk.Voxels.empty())
					{
						if (chunk.Uniform.IsSolid())
							count += static_cast<size_t>(extent.x) * extent.y * extent.z;
						continue;
					}
					for (int z = 0; z < extent.z; z++)
						for (int y = 0; y < extent.y; y++)
							for (int x = 0; x < extent.x; x++)
								count += chunk.Voxels[LocalIndex({ x, y, z })].IsSolid() ? 1 : 0;
				}
		return count;
	}

	Ref<VoxelData> VoxelData::Clone() const
	{
		return CreateRef<VoxelData>(*this);
	}

	std::vector<uint8_t> VoxelData::Serialize() const
	{
		BinaryWriter writer;
		writer.Write(c_FileMagic);
		writer.Write(c_FileVersion);
		writer.Write(m_Size);
		uint32_t damaged = 0;
		for (const Chunk& chunk : m_Chunks)
		{
			damaged += static_cast<uint32_t>(chunk.Damage.size());
			// A chunk all one voxel is that voxel; any other, runs of equal voxels.
			const bool uniform = chunk.Voxels.empty()
				|| std::all_of(chunk.Voxels.begin(), chunk.Voxels.end(), [&](const Voxel& v) { return v == chunk.Voxels[0]; });
			if (uniform)
			{
				writer.Write(uint8_t(0));
				writer.Write(chunk.Voxels.empty() ? chunk.Uniform : chunk.Voxels[0]);
				continue;
			}
			std::vector<std::pair<uint16_t, Voxel>> runs;
			for (const Voxel& voxel : chunk.Voxels)
			{
				if (!runs.empty() && runs.back().second == voxel && runs.back().first < UINT16_MAX)
					runs.back().first++;
				else
					runs.push_back({ uint16_t(1), voxel });
			}
			writer.Write(uint8_t(1));
			writer.Write(static_cast<uint32_t>(runs.size()));
			for (const auto& [count, voxel] : runs)
			{
				writer.Write(count);
				writer.Write(voxel);
			}
		}
		writer.Write(damaged);
		for (size_t index = 0; index < m_Chunks.size(); index++)
		{
			for (const auto& [local, damage] : m_Chunks[index].Damage)
			{
				writer.Write(static_cast<uint32_t>(index));
				writer.Write(local);
				writer.Write(damage);
			}
		}
		return writer.TakeBytes();
	}

	Ref<VoxelData> VoxelData::Deserialize(std::span<const uint8_t> bytes, std::string& error)
	{
		BinaryReader reader(bytes);
		uint32_t magic = 0, version = 0;
		glm::ivec3 size(0);
		if (!reader.Read(magic) || magic != c_FileMagic)
		{
			error = "It isn't a voxel terrain file (.bvoxel)";
			return nullptr;
		}
		if (!reader.Read(version) || version != c_FileVersion)
		{
			error = "It's a voxel terrain file of a version this Bellows can't read";
			return nullptr;
		}
		if (!reader.Read(size) || glm::any(glm::lessThan(size, glm::ivec3(1))) || glm::any(glm::greaterThan(size, c_MaxSize)))
		{
			error = "The voxel terrain file's size is damaged";
			return nullptr;
		}

		Ref<VoxelData> data = CreateRef<VoxelData>(size);
		auto damaged = [&error] { error = "The voxel terrain file is damaged"; return nullptr; };
		auto valid = [](const Voxel& voxel) { return (voxel.Material == 0) == (voxel.Fill == 0); };
		for (Chunk& chunk : data->m_Chunks)
		{
			uint8_t kind = 0;
			if (!reader.Read(kind))
				return damaged();
			if (kind == 0)
			{
				if (!reader.Read(chunk.Uniform) || !valid(chunk.Uniform))
					return damaged();
				continue;
			}
			uint32_t runCount = 0;
			if (kind != 1 || !reader.Read(runCount) || runCount == 0 || runCount > static_cast<uint32_t>(c_ChunkVolume))
				return damaged();
			chunk.Voxels.reserve(c_ChunkVolume);
			for (uint32_t run = 0; run < runCount; run++)
			{
				uint16_t count = 0;
				Voxel voxel;
				if (!reader.Read(count) || !reader.Read(voxel) || count == 0 || !valid(voxel)
					|| chunk.Voxels.size() + count > static_cast<size_t>(c_ChunkVolume))
					return damaged();
				chunk.Voxels.insert(chunk.Voxels.end(), count, voxel);
			}
			if (chunk.Voxels.size() != static_cast<size_t>(c_ChunkVolume))
				return damaged();
		}
		uint32_t damagedCount = 0;
		if (!reader.Read(damagedCount) || damagedCount > data->m_Chunks.size() * static_cast<size_t>(c_ChunkVolume))
			return damaged();
		for (uint32_t i = 0; i < damagedCount; i++)
		{
			uint32_t chunkIndex = 0;
			uint16_t local = 0;
			uint8_t damage = 0;
			if (!reader.Read(chunkIndex) || !reader.Read(local) || !reader.Read(damage)
				|| chunkIndex >= data->m_Chunks.size() || local >= c_ChunkVolume || damage == 0)
				return damaged();
			data->m_Chunks[chunkIndex].Damage[local] = damage;
		}
		if (!reader.IsAtEnd())
			return damaged();
		data->m_Version = 1;
		for (Chunk& chunk : data->m_Chunks)
			chunk.Version = 1;
		return data;
	}

}
