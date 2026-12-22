#pragma once

#include "Bellows/Renderer/Mesh.h"
#include "Bellows/Scene/VoxelData.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <vector>

namespace Bellows {

	enum class VoxelStyle : uint8_t
	{
		Blocky,		// Every solid voxel a cube
		Smooth,		// A surface through the voxels' fill (Surface Nets), rounded and sloped
	};

	// Which way a piece of surface faces, so a material can look different on top (grass), on the sides
	// (dirt) and underneath.
	enum class VoxelFace : uint8_t
	{
		Top,
		Side,
		Bottom,
	};

	// The triangles of one chunk's surface that share a material and face: one submesh.
	struct VoxelMeshPart
	{
		uint8_t Material = 0;
		VoxelFace Face = VoxelFace::Side;
		std::vector<Vertex> Vertices;
		std::vector<uint32_t> Indices;
	};

	namespace VoxelMesher {

		// The surface of one chunk (chunk coordinates, VoxelData::c_ChunkSize voxels a side), in parts sorted by
		// material, then face. Positions are 'voxelSize' meters a voxel, with the grid's corner (0, 0, 0) at
		// 'origin'. UVs count voxels, so a texture repeats once per voxel: (x, z) on top and below, the
		// horizontal axis and height on the sides, with the picture's top up. The grid's edge is a wall: a
		// terrain is closed all round. Each chunk draws only its own voxels' faces (a smooth surface, the
		// faces between its voxels and the next), so neighboring chunks meet without gaps or overlaps.
		std::vector<VoxelMeshPart> BuildChunk(const VoxelData& data, glm::ivec3 chunk, VoxelStyle style, float voxelSize, glm::vec3 origin);

		// Which way a surface with this normal faces.
		VoxelFace FaceOf(glm::vec3 normal);

	}

}
