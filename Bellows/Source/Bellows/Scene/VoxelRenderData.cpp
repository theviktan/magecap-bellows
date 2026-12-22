#include "bwpch.h"
#include "Bellows/Scene/VoxelRenderData.h"

#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Core/JobSystem.h"

#include <atomic>

namespace Bellows {

	namespace {

		const std::string& TextureFor(const VoxelMaterial& material, VoxelFace face)
		{
			// An empty side falls back to the top, an empty bottom to the side.
			const std::string& side = material.SideTexture.empty() ? material.TopTexture : material.SideTexture;
			switch (face)
			{
				case VoxelFace::Top: return material.TopTexture;
				case VoxelFace::Side: return side;
				default: return material.BottomTexture.empty() ? side : material.BottomTexture;
			}
		}

	}

	Ref<Material> VoxelRenderData::GetMaterial(uint8_t number, VoxelFace face) const
	{
		const size_t index = (static_cast<size_t>(number) - 1) * 3 + static_cast<size_t>(face);
		return number >= 1 && index < m_Materials.size() ? m_Materials[index] : nullptr;
	}

	void VoxelRenderData::BuildMaterials(const VoxelTerrainComponent& terrain)
	{
		static const char* const c_FaceNames[3] = { "Top", "Side", "Bottom" };
		// The same number of materials: the chunks' meshes keep their Material objects, changed in place, so a
		// color dragged in the Inspector doesn't mesh every chunk again.
		const bool reuse = m_Materials.size() == terrain.Materials.size() * 3;
		if (!reuse)
			m_Materials.clear();
		for (size_t index = 0; index < terrain.Materials.size(); index++)
		{
			const VoxelMaterial& voxelMaterial = terrain.Materials[index];
			for (int face = 0; face < 3; face++)
			{
				Ref<Material> material = reuse ? m_Materials[index * 3 + face] : CreateRef<Material>(voxelMaterial.Name + " " + c_FaceNames[face]);
				MaterialProperties& properties = material->EditProperties();
				properties.AlbedoColor = glm::vec4(voxelMaterial.Color, 1.0f);
				properties.Roughness = voxelMaterial.Roughness;
				properties.Metallic = 0.0f;
				const std::string& texture = TextureFor(voxelMaterial, static_cast<VoxelFace>(face));
				material->SetAlbedoMap(texture.empty() ? nullptr : AssetManager::GetMaterialTexture(texture, MaterialTextureUse::Color));
				if (!reuse)
					m_Materials.push_back(material);
			}
		}
		m_BuiltMaterials = terrain.Materials;
	}

	size_t VoxelRenderData::Update(const VoxelData& data, const VoxelTerrainComponent& terrain)
	{
		const glm::ivec3 chunkCount = data.GetChunkCount();
		const size_t count = static_cast<size_t>(chunkCount.x) * chunkCount.y * chunkCount.z;
		// More or fewer materials change which voxels are drawn; changed looks don't change the triangles.
		const bool materialCountChanged = m_BuiltMaterials.size() != terrain.Materials.size();
		if (m_BuiltMaterials != terrain.Materials)
			BuildMaterials(terrain);
		// Anything that changes every chunk's triangles starts them all again.
		if (&data != m_Data || data.GetSize() != m_Size || terrain.Style != m_Style || terrain.VoxelSize != m_VoxelSize
			|| materialCountChanged || m_Chunks.size() != count)
		{
			m_Chunks.assign(count, Chunk {});
			m_Data = &data;
			m_Size = data.GetSize();
			m_Style = terrain.Style;
			m_VoxelSize = terrain.VoxelSize;
		}

		std::vector<int> stale;
		for (int z = 0; z < chunkCount.z; z++)
			for (int y = 0; y < chunkCount.y; y++)
				for (int x = 0; x < chunkCount.x; x++)
				{
					const int index = data.ChunkIndex({ x, y, z });
					const Chunk& chunk = m_Chunks[index];
					if (!chunk.Built || chunk.BuiltVersion != data.GetChunkVersion({ x, y, z }))
						stale.push_back(index);
				}
		if (stale.empty())
			return 0;

		// Meshing is pure work on the voxels, so chunks are meshed side by side; making the Mesh objects (and
		// their GPU buffers) stays on this thread.
		const glm::vec3 origin = terrain.GetGridOrigin(m_Size);
		std::vector<std::vector<VoxelMeshPart>> built(stale.size());
		JobSystem::ParallelFor(stale.size(), 1, [&](size_t begin, size_t end)
		{
			for (size_t i = begin; i < end; i++)
			{
				const int index = stale[i];
				const glm::ivec3 chunk(index % chunkCount.x, (index / chunkCount.x) % chunkCount.y, index / (chunkCount.x * chunkCount.y));
				built[i] = VoxelMesher::BuildChunk(data, chunk, m_Style, m_VoxelSize, origin);
			}
		});

		for (size_t i = 0; i < stale.size(); i++)
		{
			const int index = stale[i];
			const glm::ivec3 chunkCoords(index % chunkCount.x, (index / chunkCount.x) % chunkCount.y, index / (chunkCount.x * chunkCount.y));
			Chunk& chunk = m_Chunks[index];
			static std::atomic<uint64_t> s_Builds { 0 };
			chunk.Built = true;
			chunk.BuiltVersion = data.GetChunkVersion(chunkCoords);
			chunk.Build = ++s_Builds;
			chunk.Geometry = nullptr;

			std::vector<Vertex> vertices;
			std::vector<uint32_t> indices;
			std::vector<Submesh> submeshes;
			std::vector<Ref<Material>> materials;
			for (VoxelMeshPart& part : built[i])
			{
				Ref<Material> material = GetMaterial(part.Material, part.Face);
				if (!material)
					continue;	// A voxel of a material number past the list isn't drawn
				Submesh submesh;
				submesh.BaseVertex = static_cast<uint32_t>(vertices.size());
				submesh.BaseIndex = static_cast<uint32_t>(indices.size());
				submesh.VertexCount = static_cast<uint32_t>(part.Vertices.size());
				submesh.IndexCount = static_cast<uint32_t>(part.Indices.size());
				submesh.MaterialIndex = static_cast<uint32_t>(materials.size());
				for (const Vertex& vertex : part.Vertices)
					submesh.BoundingBox.Expand(vertex.Position);
				submesh.Name = material->GetName();
				vertices.insert(vertices.end(), part.Vertices.begin(), part.Vertices.end());
				indices.insert(indices.end(), part.Indices.begin(), part.Indices.end());
				submeshes.push_back(std::move(submesh));
				materials.push_back(std::move(material));
			}
			if (submeshes.empty())
				continue;
			chunk.Geometry = CreateRef<Mesh>("Voxel chunk " + std::to_string(index), std::move(vertices), std::move(indices),
				std::move(submeshes), std::move(materials));
		}
		return stale.size();
	}

}
