#include "bwpch.h"
#include "Bellows/Scene/TerrainData.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <limits>

namespace Bellows {

	namespace {

		static_assert(std::endian::native == std::endian::little, "The .bterrain format is little-endian, as every supported platform is");

		constexpr char c_Magic[4] = { 'B', 'T', 'R', 'N' };
		constexpr uint32_t c_FileVersion = 1;
		constexpr size_t c_HeaderSize = 16;	// Magic, version, resolution, layer count

		// How much of a brush reaches 'distance' from its center: all of it at the center, none at the
		// radius, smoothly between (no ridge where the brush ends).
		float Falloff(float distance, float radius)
		{
			if (radius <= 0.0f || distance >= radius)
				return 0.0f;
			const float t = distance / radius;
			const float inner = 1.0f - t * t;
			return inner * inner;
		}

		void Append(std::vector<uint8_t>& bytes, const void* data, size_t size)
		{
			const uint8_t* begin = static_cast<const uint8_t*>(data);
			bytes.insert(bytes.end(), begin, begin + size);
		}

	}

	void TerrainRegion::Add(const TerrainRegion& other)
	{
		if (other.IsEmpty())
			return;
		if (IsEmpty())
		{
			*this = other;
			return;
		}
		MinX = std::min(MinX, other.MinX);
		MinZ = std::min(MinZ, other.MinZ);
		MaxX = std::max(MaxX, other.MaxX);
		MaxZ = std::max(MaxZ, other.MaxZ);
	}

	TerrainData::TerrainData(uint32_t resolution)
		: m_Resolution(std::clamp(resolution, c_MinResolution, c_MaxResolution))
	{
		const size_t samples = static_cast<size_t>(GetSampleCount()) * GetSampleCount();
		m_Heights.assign(samples, 0.0f);
		m_Weights.assign(samples * c_MaxLayers, 0);
		for (size_t i = 0; i < samples; i++)
			m_Weights[i * c_MaxLayers] = 255;
		m_Holes.assign((static_cast<size_t>(m_Resolution) * m_Resolution + 7) / 8, 0);
		MarkAllChanged();
	}

	void TerrainData::SetHeight(uint32_t x, uint32_t z, float height)
	{
		if (x > m_Resolution || z > m_Resolution || !std::isfinite(height))
			return;
		m_Heights[Index(x, z)] = height;
		MarkChanged({ static_cast<int>(x), static_cast<int>(z), static_cast<int>(x), static_cast<int>(z) });
	}

	float TerrainData::SampleHeight(float x, float z) const
	{
		const float limit = static_cast<float>(m_Resolution);
		if (!std::isfinite(x) || !std::isfinite(z))
			return 0.0f;
		x = std::clamp(x, 0.0f, limit);
		z = std::clamp(z, 0.0f, limit);
		const uint32_t cellX = std::min(static_cast<uint32_t>(x), m_Resolution - 1);
		const uint32_t cellZ = std::min(static_cast<uint32_t>(z), m_Resolution - 1);
		const float fx = x - static_cast<float>(cellX);
		const float fz = z - static_cast<float>(cellZ);
		// Each cell is two triangles split along the diagonal from (x, z) to (x + 1, z + 1), as the chunk
		// meshes and the physics height field (Jolt's) split it.
		const float h00 = GetHeight(cellX, cellZ);
		const float h10 = GetHeight(cellX + 1, cellZ);
		const float h01 = GetHeight(cellX, cellZ + 1);
		const float h11 = GetHeight(cellX + 1, cellZ + 1);
		if (fx >= fz)
			return h00 + (h10 - h00) * fx + (h11 - h10) * fz;
		return h00 + (h01 - h00) * fz + (h11 - h01) * fx;
	}

	glm::vec3 TerrainData::SampleNormal(uint32_t x, uint32_t z, float cellSize) const
	{
		const uint32_t left = x > 0 ? x - 1 : x, right = std::min(x + 1, m_Resolution);
		const uint32_t back = z > 0 ? z - 1 : z, front = std::min(z + 1, m_Resolution);
		const float dx = (GetHeight(right, z) - GetHeight(left, z)) / (static_cast<float>(right - left) * cellSize);
		const float dz = (GetHeight(x, front) - GetHeight(x, back)) / (static_cast<float>(front - back) * cellSize);
		return { -dx, 1.0f, -dz };
	}

	glm::vec2 TerrainData::GetHeightRange() const
	{
		const auto [low, high] = std::minmax_element(m_Heights.begin(), m_Heights.end());
		return { *low, *high };
	}

	void TerrainData::SetLayer(uint32_t x, uint32_t z, uint32_t layer)
	{
		if (x > m_Resolution || z > m_Resolution || layer >= c_MaxLayers)
			return;
		uint8_t* weights = &m_Weights[Index(x, z) * c_MaxLayers];
		std::fill(weights, weights + c_MaxLayers, uint8_t(0));
		weights[layer] = 255;
		MarkChanged({ static_cast<int>(x), static_cast<int>(z), static_cast<int>(x), static_cast<int>(z) });
	}

	bool TerrainData::IsHole(uint32_t cellX, uint32_t cellZ) const
	{
		if (cellX >= m_Resolution || cellZ >= m_Resolution)
			return false;
		const size_t bit = static_cast<size_t>(cellZ) * m_Resolution + cellX;
		return (m_Holes[bit / 8] >> (bit % 8)) & 1u;
	}

	void TerrainData::SetHole(uint32_t cellX, uint32_t cellZ, bool hole)
	{
		if (cellX >= m_Resolution || cellZ >= m_Resolution)
			return;
		const size_t bit = static_cast<size_t>(cellZ) * m_Resolution + cellX;
		const uint8_t mask = static_cast<uint8_t>(1u << (bit % 8));
		m_Holes[bit / 8] = hole ? static_cast<uint8_t>(m_Holes[bit / 8] | mask) : static_cast<uint8_t>(m_Holes[bit / 8] & ~mask);
		MarkChanged({ static_cast<int>(cellX), static_cast<int>(cellZ), static_cast<int>(cellX) + 1, static_cast<int>(cellZ) + 1 });
	}

	bool TerrainData::HasHoles() const
	{
		return std::any_of(m_Holes.begin(), m_Holes.end(), [](uint8_t bits) { return bits != 0; });
	}

	TerrainRegion TerrainData::Clip(glm::vec2 center, float radius) const
	{
		if (!std::isfinite(center.x) || !std::isfinite(center.y) || !std::isfinite(radius) || radius <= 0.0f)
			return {};
		const float limit = static_cast<float>(m_Resolution);
		TerrainRegion region;
		region.MinX = static_cast<int>(std::max(std::floor(center.x - radius), 0.0f));
		region.MinZ = static_cast<int>(std::max(std::floor(center.y - radius), 0.0f));
		region.MaxX = static_cast<int>(std::min(std::ceil(center.x + radius), limit));
		region.MaxZ = static_cast<int>(std::min(std::ceil(center.y + radius), limit));
		// Wholly off the grid: the clamps above leave Min past Max.
		if (center.x + radius < 0.0f || center.y + radius < 0.0f || center.x - radius > limit || center.y - radius > limit)
			return {};
		return region;
	}

	TerrainRegion TerrainData::ApplyBrush(TerrainBrush brush, glm::vec2 center, float radius, float strength, float target)
	{
		const TerrainRegion region = Clip(center, radius);
		if (region.IsEmpty() || !std::isfinite(strength) || !std::isfinite(target))
			return {};

		// Smoothing reads the neighbors as they were before this step, so the result doesn't depend on
		// the order samples are visited in.
		std::vector<float> before;
		const int width = region.MaxX - region.MinX + 1;
		if (brush == TerrainBrush::Smooth)
		{
			before.reserve(static_cast<size_t>(width) * (region.MaxZ - region.MinZ + 1));
			for (int z = region.MinZ; z <= region.MaxZ; z++)
				for (int x = region.MinX; x <= region.MaxX; x++)
					before.push_back(GetHeight(static_cast<uint32_t>(x), static_cast<uint32_t>(z)));
		}
		auto original = [&](int x, int z)
		{
			x = std::clamp(x, region.MinX, region.MaxX);
			z = std::clamp(z, region.MinZ, region.MaxZ);
			return before[static_cast<size_t>(z - region.MinZ) * width + (x - region.MinX)];
		};

		const float amount = brush == TerrainBrush::Smooth || brush == TerrainBrush::Flatten ? std::clamp(strength, 0.0f, 1.0f) : strength;
		for (int z = region.MinZ; z <= region.MaxZ; z++)
		{
			for (int x = region.MinX; x <= region.MaxX; x++)
			{
				const float weight = Falloff(glm::length(glm::vec2(static_cast<float>(x), static_cast<float>(z)) - center), radius);
				if (weight <= 0.0f)
					continue;
				float& height = m_Heights[Index(static_cast<uint32_t>(x), static_cast<uint32_t>(z))];
				switch (brush)
				{
					case TerrainBrush::Raise:	height += amount * weight; break;
					case TerrainBrush::Lower:	height -= amount * weight; break;
					case TerrainBrush::Flatten:	height += (target - height) * amount * weight; break;
					case TerrainBrush::Smooth:
					{
						float sum = 0.0f;
						for (int dz = -1; dz <= 1; dz++)
							for (int dx = -1; dx <= 1; dx++)
								sum += original(x + dx, z + dz);
						height += (sum / 9.0f - height) * amount * weight;
						break;
					}
				}
			}
		}
		MarkChanged(region);
		return region;
	}

	TerrainRegion TerrainData::Paint(uint32_t layer, glm::vec2 center, float radius, float strength)
	{
		const TerrainRegion region = Clip(center, radius);
		if (region.IsEmpty() || layer >= c_MaxLayers || !std::isfinite(strength))
			return {};
		strength = std::clamp(strength, 0.0f, 1.0f);
		for (int z = region.MinZ; z <= region.MaxZ; z++)
		{
			for (int x = region.MinX; x <= region.MaxX; x++)
			{
				const float amount = strength * Falloff(glm::length(glm::vec2(static_cast<float>(x), static_cast<float>(z)) - center), radius);
				if (amount <= 0.0f)
					continue;
				uint8_t* weights = &m_Weights[Index(static_cast<uint32_t>(x), static_cast<uint32_t>(z)) * c_MaxLayers];
				// Every other layer gives up the same share; then whole numbers that still add up to 255,
				// with what rounding leaves over going to the painted layer.
				std::array<float, c_MaxLayers> blended {};
				for (uint32_t i = 0; i < c_MaxLayers; i++)
					blended[i] = static_cast<float>(weights[i]) * (1.0f - amount) + (i == layer ? 255.0f * amount : 0.0f);
				int total = 0;
				for (uint32_t i = 0; i < c_MaxLayers; i++)
				{
					if (i == layer)
						continue;
					weights[i] = static_cast<uint8_t>(std::lround(blended[i]));
					total += weights[i];
				}
				weights[layer] = static_cast<uint8_t>(std::clamp(255 - total, 0, 255));
			}
		}
		MarkChanged(region);
		return region;
	}

	TerrainRegion TerrainData::SetHoles(glm::vec2 center, float radius, bool hole)
	{
		TerrainRegion cells = Clip(center, radius);
		if (cells.IsEmpty())
			return {};
		cells.MaxX = std::min(cells.MaxX, static_cast<int>(m_Resolution) - 1);
		cells.MaxZ = std::min(cells.MaxZ, static_cast<int>(m_Resolution) - 1);
		TerrainRegion changed;
		for (int z = cells.MinZ; z <= cells.MaxZ; z++)
		{
			for (int x = cells.MinX; x <= cells.MaxX; x++)
			{
				const glm::vec2 cellCenter(static_cast<float>(x) + 0.5f, static_cast<float>(z) + 0.5f);
				if (glm::length(cellCenter - center) > radius || IsHole(static_cast<uint32_t>(x), static_cast<uint32_t>(z)) == hole)
					continue;
				SetHole(static_cast<uint32_t>(x), static_cast<uint32_t>(z), hole);
				changed.Add({ x, z, x + 1, z + 1 });
			}
		}
		return changed;
	}

	bool TerrainData::RestoreRegion(const TerrainRegion& region, std::span<const float> heights, std::span<const uint8_t> weights,
		std::span<const uint8_t> holes)
	{
		const int last = static_cast<int>(m_Resolution);
		if (region.IsEmpty() || region.MinX < 0 || region.MinZ < 0 || region.MaxX > last || region.MaxZ > last)
			return false;
		const size_t width = static_cast<size_t>(region.MaxX - region.MinX + 1), depth = static_cast<size_t>(region.MaxZ - region.MinZ + 1);
		const size_t cellsWide = static_cast<size_t>(std::min(region.MaxX, last - 1) - region.MinX + 1);
		const size_t cellsDeep = static_cast<size_t>(std::min(region.MaxZ, last - 1) - region.MinZ + 1);
		if (heights.size() != width * depth || weights.size() != width * depth * c_MaxLayers || holes.size() != cellsWide * cellsDeep)
			return false;
		for (size_t z = 0; z < depth; z++)
		{
			for (size_t x = 0; x < width; x++)
			{
				const size_t sample = Index(static_cast<uint32_t>(region.MinX + x), static_cast<uint32_t>(region.MinZ + z));
				m_Heights[sample] = heights[z * width + x];
				std::copy_n(&weights[(z * width + x) * c_MaxLayers], c_MaxLayers, &m_Weights[sample * c_MaxLayers]);
			}
		}
		for (size_t z = 0; z < cellsDeep; z++)
		{
			for (size_t x = 0; x < cellsWide; x++)
			{
				const size_t bit = (region.MinZ + z) * m_Resolution + (region.MinX + x);
				const uint8_t mask = static_cast<uint8_t>(1u << (bit % 8));
				m_Holes[bit / 8] = holes[z * cellsWide + x] ? static_cast<uint8_t>(m_Holes[bit / 8] | mask) : static_cast<uint8_t>(m_Holes[bit / 8] & ~mask);
			}
		}
		MarkChanged(region);
		return true;
	}

	void TerrainData::Offset(float offset)
	{
		if (!std::isfinite(offset))
			return;
		for (float& height : m_Heights)
			height += offset;
		MarkAllChanged();
	}

	void TerrainData::MarkChanged(const TerrainRegion& region)
	{
		if (region.IsEmpty())
			return;
		m_Version++;
		constexpr size_t c_HistoryLength = 64;
		m_History.emplace_back(m_Version, region);
		if (m_History.size() > c_HistoryLength)
			m_History.pop_front();
	}

	void TerrainData::MarkAllChanged()
	{
		MarkChanged({ 0, 0, static_cast<int>(m_Resolution), static_cast<int>(m_Resolution) });
	}

	TerrainRegion TerrainData::GetChangesSince(uint64_t version) const
	{
		if (version >= m_Version)
			return {};
		if (m_History.empty() || m_History.front().first > version + 1)
			return { 0, 0, static_cast<int>(m_Resolution), static_cast<int>(m_Resolution) };
		TerrainRegion changes;
		for (const auto& [made, region] : m_History)
		{
			if (made > version)
				changes.Add(region);
		}
		return changes;
	}

	Ref<TerrainData> TerrainData::Clone() const
	{
		Ref<TerrainData> copy = CreateRef<TerrainData>(*this);
		copy->MarkAllChanged();
		return copy;
	}

	std::vector<uint8_t> TerrainData::Serialize() const
	{
		std::vector<uint8_t> bytes;
		bytes.reserve(c_HeaderSize + m_Heights.size() * sizeof(float) + m_Weights.size() + m_Holes.size());
		const uint32_t header[3] = { c_FileVersion, m_Resolution, c_MaxLayers };
		Append(bytes, c_Magic, sizeof(c_Magic));
		Append(bytes, header, sizeof(header));
		Append(bytes, m_Heights.data(), m_Heights.size() * sizeof(float));
		Append(bytes, m_Weights.data(), m_Weights.size());
		Append(bytes, m_Holes.data(), m_Holes.size());
		return bytes;
	}

	Ref<TerrainData> TerrainData::Deserialize(std::span<const uint8_t> bytes, std::string& error)
	{
		if (bytes.size() < c_HeaderSize || std::memcmp(bytes.data(), c_Magic, sizeof(c_Magic)) != 0)
		{
			error = "it is not a terrain file";
			return nullptr;
		}
		uint32_t header[3];
		std::memcpy(header, bytes.data() + sizeof(c_Magic), sizeof(header));
		const auto [version, resolution, layers] = header;
		if (version != c_FileVersion)
		{
			error = "it was saved by a newer Bellows (terrain format " + std::to_string(version) + ")";
			return nullptr;
		}
		if (resolution < c_MinResolution || resolution > c_MaxResolution || layers != c_MaxLayers)
		{
			error = "its size is damaged";
			return nullptr;
		}

		const size_t samples = static_cast<size_t>(resolution + 1) * (resolution + 1);
		const size_t holeBytes = (static_cast<size_t>(resolution) * resolution + 7) / 8;
		const size_t expected = c_HeaderSize + samples * sizeof(float) + samples * c_MaxLayers + holeBytes;
		if (bytes.size() != expected)
		{
			error = "it is cut short or damaged (" + std::to_string(bytes.size()) + " bytes, expected " + std::to_string(expected) + ")";
			return nullptr;
		}

		Ref<TerrainData> terrain = CreateRef<TerrainData>(resolution);
		const uint8_t* cursor = bytes.data() + c_HeaderSize;
		std::memcpy(terrain->m_Heights.data(), cursor, samples * sizeof(float));
		cursor += samples * sizeof(float);
		if (!std::all_of(terrain->m_Heights.begin(), terrain->m_Heights.end(), [](float height) { return std::isfinite(height); }))
		{
			error = "some of its heights are damaged";
			return nullptr;
		}
		std::memcpy(terrain->m_Weights.data(), cursor, samples * c_MaxLayers);
		cursor += samples * c_MaxLayers;
		std::memcpy(terrain->m_Holes.data(), cursor, holeBytes);
		// Bits past the last cell mean nothing; clear them so two equal terrains save the same bytes.
		const size_t cells = static_cast<size_t>(resolution) * resolution;
		if (cells % 8 != 0)
			terrain->m_Holes.back() &= static_cast<uint8_t>((1u << (cells % 8)) - 1u);
		terrain->MarkAllChanged();
		return terrain;
	}

}
