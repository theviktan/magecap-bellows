#pragma once

#include "Bellows/Core/Base.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace Bellows {

	// One voxel: what it's made of and how full it is. Material 0 is empty (air), 1-255 the Voxel Terrain's
	// materials. Fill (1-255 when solid, 0 when empty) shapes a smooth terrain's surface, which passes where
	// fill is about half; a blocky terrain draws every solid voxel whole. Empty and Fill 0 always go together.
	struct Voxel
	{
		uint8_t Material = 0;
		uint8_t Fill = 0;

		bool IsSolid() const { return Material != 0; }
		bool operator==(const Voxel&) const = default;
	};

	// A box of voxels, inclusive. Empty when any Min is above its Max.
	struct VoxelBox
	{
		glm::ivec3 Min { 1 };
		glm::ivec3 Max { 0 };

		bool IsEmpty() const { return Min.x > Max.x || Min.y > Max.y || Min.z > Max.z; }
		void Add(const VoxelBox& other);
	};

	// One chunk of a VoxelData as it was (its voxels and damage), for undo: CaptureChunk takes it and
	// RestoreChunk puts it back.
	struct VoxelChunkState
	{
		glm::ivec3 Chunk { 0 };
		Voxel Uniform;
		std::vector<Voxel> Voxels;				// Empty when the chunk was all Uniform
		std::vector<std::pair<uint16_t, uint8_t>> Damage;
	};

	// What a voxel terrain is made of, kept in a .bvoxel file: a fixed-size grid of voxels, stored in chunks
	// of 32 by 32 by 32, of which only chunks with something varied in them take a voxel's room each (all air
	// and all one voxel are a single value), and how damaged each voxel is (only those hit). Coordinates are
	// the grid's: x and z from 0 to the width and depth - 1, y from 0 (the bottom) to the height - 1. Where
	// that is in the world, and how big a voxel is, is the Voxel Terrain component's business.
	class VoxelData
	{
	public:
		static constexpr int c_ChunkSize = 32;
		static constexpr glm::ivec3 c_MaxSize { 512, 256, 512 };
		static constexpr glm::ivec3 c_DefaultSize { 64, 32, 64 };

		// All air, clamped to 1 to c_MaxSize along each axis.
		explicit VoxelData(glm::ivec3 size = c_DefaultSize);

		glm::ivec3 GetSize() const { return m_Size; }
		glm::ivec3 GetChunkCount() const { return m_ChunkCount; }
		bool Contains(glm::ivec3 voxel) const;

		// Air outside the grid.
		Voxel Get(glm::ivec3 voxel) const;
		// Sets one voxel (Fill 0 with any material, or material 0 with any fill, is air). False outside the grid.
		bool Set(glm::ivec3 voxel, Voxel value);

		// Shapes, in grid units (a voxel's middle is at its coordinates + 0.5), each returning the voxels it
		// changed. Filling makes voxels solid with 'material'; digging (material 0) empties them. With 'smooth'
		// the edge is soft, partly filling the voxels it crosses, so a smooth terrain's surface follows the
		// shape exactly; without it a voxel is in when its middle is.
		VoxelBox SetSphere(glm::vec3 center, float radius, uint8_t material, bool smooth);
		VoxelBox SetBox(glm::vec3 min, glm::vec3 max, uint8_t material, bool smooth);

		// Sets every voxel from 'voxelAt' at once (a generator), clearing all damage; every chunk's version
		// moves. 'voxelAt' is called once for each voxel, on several threads at once, so it reads only.
		void Fill(const std::function<Voxel(glm::ivec3)>& voxelAt);

		// Takes every voxel and all damage from 'other' (undo putting a grid back), moving every chunk's version
		// past both grids' so whoever mirrors a chunk builds it again.
		void CopyFrom(const VoxelData& other);

		// A chunk as it is now, and putting one back (moving the versions of it and the chunks beside it).
		// RestoreChunk ignores a chunk outside the grid.
		VoxelChunkState CaptureChunk(glm::ivec3 chunk) const;
		void RestoreChunk(const VoxelChunkState& state);
		// The chunks a box of voxels lies in, clipped to the grid (empty for an empty box).
		std::vector<glm::ivec3> ChunksIn(const VoxelBox& box) const;

		// How much damage a voxel has taken (0 when never hit). Cleared when the voxel changes.
		uint8_t GetDamage(glm::ivec3 voxel) const;
		void SetDamage(glm::ivec3 voxel, uint8_t damage);

		// The voxel the first solid one along a ray hits, in grid units, with the face it entered through
		// (outward from the hit voxel, one axis); false within 'maxDistance' grid units.
		bool Raycast(glm::vec3 origin, glm::vec3 direction, float maxDistance, glm::ivec3& outVoxel, glm::ivec3& outFace) const;

		// Each chunk's version moves up when a voxel in it, or one touching it, changes, so whoever mirrors a
		// chunk (its mesh, its collider) keeps the version it last built and builds again when it differs.
		uint64_t GetChunkVersion(glm::ivec3 chunk) const;
		int ChunkIndex(glm::ivec3 chunk) const { return (chunk.z * m_ChunkCount.y + chunk.y) * m_ChunkCount.x + chunk.x; }
		// True when nothing in the chunk is solid.
		bool IsChunkEmpty(glm::ivec3 chunk) const;
		// Moves up with every change.
		uint64_t GetVersion() const { return m_Version; }
		// Counts solid voxels (for tests and the Inspector).
		size_t CountSolid() const;

		Ref<VoxelData> Clone() const;

		// The .bvoxel file: a header, then each chunk as one voxel (uniform) or run-length encoded.
		std::vector<uint8_t> Serialize() const;
		// Reads a .bvoxel file; null with 'error' set when it isn't one or is damaged.
		static Ref<VoxelData> Deserialize(std::span<const uint8_t> bytes, std::string& error);
	private:
		struct Chunk
		{
			Voxel Uniform;						// Every voxel's, while Voxels is empty
			std::vector<Voxel> Voxels;			// c_ChunkSize cubed, x fastest, then y, then z
			std::unordered_map<uint16_t, uint8_t> Damage;	// By index in the chunk, voxels hit
			uint64_t Version = 0;
		};

		static int LocalIndex(glm::ivec3 local) { return (local.z * c_ChunkSize + local.y) * c_ChunkSize + local.x; }
		void Touch(glm::ivec3 voxel);
		VoxelBox Clip(glm::vec3 min, glm::vec3 max) const;
		template<typename Coverage>
		VoxelBox ApplyShape(const VoxelBox& box, uint8_t material, bool smooth, Coverage coverage);
	private:
		glm::ivec3 m_Size { 0 };
		glm::ivec3 m_ChunkCount { 0 };
		std::vector<Chunk> m_Chunks;
		uint64_t m_Version = 0;
	};

}
