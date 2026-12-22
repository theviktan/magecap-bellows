#pragma once

#include "Bellows/Scene/VoxelData.h"

#include <cstdint>

namespace Bellows {

	// What the voxel terrain generator makes: rolling hills over a floor of stone, with caves through the
	// stone, the same every time for the same seed and grid.
	struct VoxelGenerateSettings
	{
		static constexpr float MaxHillHeight = 256.0f;
		static constexpr int MaxLayerDepth = 64;

		uint32_t Seed = 1;
		float HillHeight = 8.0f;		// Voxels from the lowest valleys to the highest tops, at most
		float Bumpiness = 0.5f;			// 0 long, gentle hills to 1 many small, rough ones
		float Caves = 0.3f;				// 0 none to 1 most of the stone hollow (tunnels under the dirt)
		int TopDepth = 1;				// Voxels of the top material (grass) at the surface
		int MiddleDepth = 3;			// Voxels of the middle material (dirt) under it; stone below

		// Material numbers for the three layers; each is kept to the terrain's materials (1 to 'count').
		uint8_t TopMaterial = 1;
		uint8_t MiddleMaterial = 2;
		uint8_t DeepMaterial = 3;

		bool operator==(const VoxelGenerateSettings&) const = default;
	};

	namespace VoxelGenerator {

		// Gradient noise from -1 to 1 (about), smooth, the same for the same seed and point.
		float Noise2D(float x, float y, uint32_t seed);
		float Noise3D(float x, float y, float z, uint32_t seed);

		// The ground's height at a column, in voxels from the grid's bottom (before caves).
		float SurfaceHeight(const VoxelGenerateSettings& settings, glm::ivec3 gridSize, int x, int z);

		// Fills every voxel of 'data' anew. The ground's middle sits at 40 percent of the grid's height, the
		// hills rise and fall about it within the grid, and the bottom voxel layer is always solid (caves stop
		// above it). Nothing floats: a piece the caves cut off from the bottom layer is left out. With 'smooth'
		// the surface and the caves' walls get partial fill, for a smooth terrain.
		// 'materialCount' keeps the layers' material numbers to the terrain's materials.
		void Generate(VoxelData& data, const VoxelGenerateSettings& settings, int materialCount, bool smooth);

	}

}
