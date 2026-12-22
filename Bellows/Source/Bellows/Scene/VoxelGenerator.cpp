#include "bwpch.h"
#include "Bellows/Scene/VoxelGenerator.h"

#include "Bellows/Core/JobSystem.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace Bellows::VoxelGenerator {

	namespace {

		uint32_t Hash(int x, int y, int z, uint32_t seed)
		{
			uint32_t h = seed * 0x9E3779B1u;
			h ^= static_cast<uint32_t>(x) * 0x85EBCA77u;
			h ^= static_cast<uint32_t>(y) * 0xC2B2AE3Du;
			h ^= static_cast<uint32_t>(z) * 0x27D4EB2Fu;
			h ^= h >> 15;
			h *= 0x2C1B3C6Du;
			h ^= h >> 12;
			h *= 0x297A2D39u;
			h ^= h >> 15;
			return h;
		}

		float Fade(float t)
		{
			return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f);
		}

		float Gradient2D(uint32_t hash, float x, float y)
		{
			// Eight directions around the circle.
			static constexpr float c_Directions[8][2] = {
				{ 1.0f, 0.0f }, { -1.0f, 0.0f }, { 0.0f, 1.0f }, { 0.0f, -1.0f },
				{ 0.7071f, 0.7071f }, { -0.7071f, 0.7071f }, { 0.7071f, -0.7071f }, { -0.7071f, -0.7071f },
			};
			const float* direction = c_Directions[hash & 7u];
			return direction[0] * x + direction[1] * y;
		}

		float Gradient3D(uint32_t hash, float x, float y, float z)
		{
			// The twelve directions to a cube's edges.
			switch (hash % 12u)
			{
				case 0: return x + y;
				case 1: return -x + y;
				case 2: return x - y;
				case 3: return -x - y;
				case 4: return x + z;
				case 5: return -x + z;
				case 6: return x - z;
				case 7: return -x - z;
				case 8: return y + z;
				case 9: return -y + z;
				case 10: return y - z;
				default: return -y - z;
			}
		}

		// Sums octaves of noise, each twice as fine and 'persistence' times as strong, scaled back to about -1 to 1.
		template<typename NoiseAt>
		float Octaves(int octaves, float persistence, NoiseAt noiseAt)
		{
			float sum = 0.0f, amplitude = 1.0f, total = 0.0f, frequency = 1.0f;
			for (int octave = 0; octave < octaves; octave++)
			{
				sum += noiseAt(frequency, static_cast<uint32_t>(octave)) * amplitude;
				total += amplitude;
				amplitude *= persistence;
				frequency *= 2.0f;
			}
			return sum / total;
		}

	}

	float Noise2D(float x, float y, uint32_t seed)
	{
		const int x0 = static_cast<int>(std::floor(x)), y0 = static_cast<int>(std::floor(y));
		const float fx = x - static_cast<float>(x0), fy = y - static_cast<float>(y0);
		const float n00 = Gradient2D(Hash(x0, y0, 0, seed), fx, fy);
		const float n10 = Gradient2D(Hash(x0 + 1, y0, 0, seed), fx - 1.0f, fy);
		const float n01 = Gradient2D(Hash(x0, y0 + 1, 0, seed), fx, fy - 1.0f);
		const float n11 = Gradient2D(Hash(x0 + 1, y0 + 1, 0, seed), fx - 1.0f, fy - 1.0f);
		const float u = Fade(fx), v = Fade(fy);
		// Two-dimensional gradient noise reaches about 0.7; scaled so it reaches about 1.
		return 1.41f * (std::lerp(std::lerp(n00, n10, u), std::lerp(n01, n11, u), v));
	}

	float Noise3D(float x, float y, float z, uint32_t seed)
	{
		const int x0 = static_cast<int>(std::floor(x)), y0 = static_cast<int>(std::floor(y)), z0 = static_cast<int>(std::floor(z));
		const float fx = x - static_cast<float>(x0), fy = y - static_cast<float>(y0), fz = z - static_cast<float>(z0);
		float corners[8];
		for (int i = 0; i < 8; i++)
		{
			const int dx = i & 1, dy = (i >> 1) & 1, dz = (i >> 2) & 1;
			corners[i] = Gradient3D(Hash(x0 + dx, y0 + dy, z0 + dz, seed), fx - static_cast<float>(dx), fy - static_cast<float>(dy),
				fz - static_cast<float>(dz));
		}
		const float u = Fade(fx), v = Fade(fy), w = Fade(fz);
		const float x00 = std::lerp(corners[0], corners[1], u), x10 = std::lerp(corners[2], corners[3], u);
		const float x01 = std::lerp(corners[4], corners[5], u), x11 = std::lerp(corners[6], corners[7], u);
		return std::lerp(std::lerp(x00, x10, v), std::lerp(x01, x11, v), w);
	}

	float SurfaceHeight(const VoxelGenerateSettings& settings, glm::ivec3 gridSize, int x, int z)
	{
		const float bumpiness = std::clamp(settings.Bumpiness, 0.0f, 1.0f);
		// Hills from about 64 voxels across (gentle) to about 12 (bumpy), with more fine detail the bumpier.
		const float frequency = std::lerp(1.0f / 64.0f, 1.0f / 12.0f, bumpiness);
		const float persistence = std::lerp(0.3f, 0.6f, bumpiness);
		const float noise = Octaves(4, persistence, [&](float scale, uint32_t octave)
		{
			return Noise2D(static_cast<float>(x) * frequency * scale, static_cast<float>(z) * frequency * scale, settings.Seed * 7919u + octave);
		});
		const float height = std::clamp(settings.HillHeight, 0.0f, VoxelGenerateSettings::MaxHillHeight);
		const float middle = 0.4f * static_cast<float>(gridSize.y);
		return std::clamp(middle + std::clamp(noise, -1.0f, 1.0f) * height * 0.5f, 1.0f, static_cast<float>(gridSize.y));
	}

	void Generate(VoxelData& data, const VoxelGenerateSettings& settings, int materialCount, bool smooth)
	{
		const glm::ivec3 size = data.GetSize();
		if (materialCount < 1)
		{
			data.Fill([](glm::ivec3) { return Voxel {}; });
			return;
		}
		auto keep = [materialCount](uint8_t material) { return static_cast<uint8_t>(std::clamp<int>(material, 1, materialCount)); };
		const uint8_t top = keep(settings.TopMaterial), middle = keep(settings.MiddleMaterial), deep = keep(settings.DeepMaterial);
		const int topDepth = std::clamp(settings.TopDepth, 0, VoxelGenerateSettings::MaxLayerDepth);
		const int middleDepth = std::clamp(settings.MiddleDepth, 0, VoxelGenerateSettings::MaxLayerDepth);
		const float caves = std::clamp(settings.Caves, 0.0f, 1.0f);
		// Tunnels where the cave noise is near 0: the wider the band, the more of the stone is hollow.
		const float tunnelWidth = caves * 0.22f;

		// Each column's height once, not once per voxel.
		std::vector<float> heights(static_cast<size_t>(size.x) * size.z);
		for (int z = 0; z < size.z; z++)
			for (int x = 0; x < size.x; x++)
				heights[static_cast<size_t>(z) * size.x + x] = SurfaceHeight(settings, size, x, z);
		// Layers keep their depth across the slope, as rock strata do, so on a slope they reach further down:
		// a smooth surface there crosses voxels deeper than its own, which then still show the top material.
		std::vector<float> stretch(heights.size());
		for (int z = 0; z < size.z; z++)
			for (int x = 0; x < size.x; x++)
			{
				auto heightAt = [&](int cx, int cz)
				{
					return heights[static_cast<size_t>(std::clamp(cz, 0, size.z - 1)) * size.x + std::clamp(cx, 0, size.x - 1)];
				};
				const float slopeX = 0.5f * (heightAt(x + 1, z) - heightAt(x - 1, z));
				const float slopeZ = 0.5f * (heightAt(x, z + 1) - heightAt(x, z - 1));
				stretch[static_cast<size_t>(z) * size.x + x] = std::sqrt(1.0f + slopeX * slopeX + slopeZ * slopeZ);
			}

		// Every voxel first, into one array, a slab of z at a time on the job system.
		const size_t sliceSize = static_cast<size_t>(size.x) * size.y;
		std::vector<Voxel> voxels(sliceSize * size.z);
		auto indexOf = [&size, sliceSize](glm::ivec3 voxel) { return static_cast<size_t>(voxel.z) * sliceSize + static_cast<size_t>(voxel.y) * size.x + voxel.x; };
		JobSystem::ParallelFor(static_cast<size_t>(size.z), 1, [&](size_t begin, size_t end)
		{
			for (size_t slab = begin; slab < end; slab++)
				for (int y = 0; y < size.y; y++)
					for (int x = 0; x < size.x; x++)
					{
						const glm::ivec3 voxel(x, y, static_cast<int>(slab));
						const float surface = heights[slab * size.x + x];
						const float layerScale = stretch[slab * size.x + x];
						// A smooth surface's sharp bumps cross voxels a little deeper still.
						const float topBottom = static_cast<float>(topDepth) * layerScale + (smooth && topDepth > 0 ? 0.5f : 0.0f);
						const float middleBottom = static_cast<float>(topDepth + middleDepth) * layerScale;
						const float below = surface - (static_cast<float>(y) + 0.5f);	// Voxels under the surface (negative above it)
						float density = below;
						// Caves stay under the dirt, with a solid layer at the very bottom.
						if (tunnelWidth > 0.0f && y >= 1 && below > middleBottom + 1.5f)
						{
							const float noise = Octaves(2, 0.5f, [&](float scale, uint32_t octave)
							{
								const float f = scale / 16.0f;
								return Noise3D(static_cast<float>(x) * f, static_cast<float>(y) * f * 1.6f, static_cast<float>(slab) * f,
									settings.Seed * 104729u + 11u + octave);
							});
							// About a voxel of change across the tunnel wall, for a smooth wall's fill.
							density = std::min(density, (std::abs(noise) - tunnelWidth) * 10.0f);
						}
						const float amount = smooth ? std::clamp(density + 0.5f, 0.0f, 1.0f) : (density > 0.0f ? 1.0f : 0.0f);
						if (amount <= 0.0f)
							continue;
						const uint8_t material = below < topBottom ? top : below < middleBottom ? middle : deep;
						voxels[indexOf(voxel)] = { material, static_cast<uint8_t>(std::max(1L, std::lround(amount * 255.0f))) };
					}
		});

		// Caves can cut pieces off; nothing may float, so only what joins the bottom layer through solid
		// voxels (face to face) is kept.
		std::vector<uint8_t> grounded(voxels.size(), 0);
		std::vector<glm::ivec3> open;
		for (int z = 0; z < size.z; z++)
			for (int x = 0; x < size.x; x++)
			{
				const size_t index = indexOf({ x, 0, z });
				if (voxels[index].IsSolid())
				{
					grounded[index] = 1;
					open.push_back({ x, 0, z });
				}
			}
		static constexpr glm::ivec3 c_Neighbors[6] = { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 } };
		while (!open.empty())
		{
			const glm::ivec3 voxel = open.back();
			open.pop_back();
			for (const glm::ivec3& step : c_Neighbors)
			{
				const glm::ivec3 next = voxel + step;
				if (next.x < 0 || next.y < 0 || next.z < 0 || next.x >= size.x || next.y >= size.y || next.z >= size.z)
					continue;
				const size_t index = indexOf(next);
				if (!grounded[index] && voxels[index].IsSolid())
				{
					grounded[index] = 1;
					open.push_back(next);
				}
			}
		}
		data.Fill([&](glm::ivec3 voxel) -> Voxel
		{
			const size_t index = indexOf(voxel);
			return grounded[index] ? voxels[index] : Voxel {};
		});
	}

}
