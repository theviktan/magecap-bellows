#pragma once

#include "Bellows/Core/Base.h"
#include "Bellows/Renderer/Material.h"
#include "Bellows/Renderer/Mesh.h"
#include "Bellows/Scene/Components.h"
#include "Bellows/Scene/VoxelData.h"
#include "Bellows/Scene/VoxelMesher.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <vector>

namespace Bellows {

	// A Voxel Terrain's surface as meshes, one per chunk with anything to draw, kept up to date with its
	// voxels: a chunk is built again only when its version moved (VoxelData::GetChunkVersion), or
	// everything is when the style, voxel size, grid or materials change. Each part of a chunk (a material
	// and face) is a submesh with that material's look. Made without a GPU too: physics collides with the
	// same triangles.
	class VoxelRenderData
	{
	public:
		// Brings the chunks up to date, meshing the changed ones on the job system. Returns how many were built.
		size_t Update(const VoxelData& data, const VoxelTerrainComponent& terrain);

		// The chunk's mesh, or null when it has no surface. A new Mesh object whenever it was built again.
		const Ref<Mesh>& GetChunkMesh(int chunkIndex) const { return m_Chunks[chunkIndex].Geometry; }
		// Different every time the chunk is built (a new Mesh can land where the old one was in memory, so its
		// address can't tell): whoever mirrors a chunk (its collider) keeps the build it last caught up with.
		uint64_t GetChunkBuild(int chunkIndex) const { return m_Chunks[chunkIndex].Build; }
		size_t GetChunkCount() const { return m_Chunks.size(); }
		// The material drawn for a voxel material number and face (for the editor and tests).
		Ref<Material> GetMaterial(uint8_t number, VoxelFace face) const;
	private:
		void BuildMaterials(const VoxelTerrainComponent& terrain);
	private:
		struct Chunk
		{
			Ref<Mesh> Geometry;
			uint64_t BuiltVersion = 0;
			uint64_t Build = 0;
			bool Built = false;
		};
		std::vector<Chunk> m_Chunks;
		const VoxelData* m_Data = nullptr;
		glm::ivec3 m_Size { 0 };
		VoxelStyle m_Style = VoxelStyle::Blocky;
		float m_VoxelSize = 0.0f;
		std::vector<VoxelMaterial> m_BuiltMaterials;
		std::vector<Ref<Material>> m_Materials;		// Three per material number from 1: top, side, bottom
	};

}
