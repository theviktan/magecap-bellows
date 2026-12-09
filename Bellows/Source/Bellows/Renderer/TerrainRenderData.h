#pragma once

#include "Bellows/Core/Base.h"
#include "Bellows/Math/AABB.h"
#include "Bellows/Renderer/ShaderInterop.h"

#include <glm/glm.hpp>
#include <nvrhi/nvrhi.h>

#include <string>
#include <vector>

namespace Bellows {

	class Material;
	class Mesh;
	class TerrainData;
	struct TerrainComponent;

	// A terrain as the GPU draws it: its grid cut into chunk meshes (holes left out), the maps of its
	// painted layer weights, its layers' textures in two texture arrays, and the binding set its
	// lighting pass reads (Terrain.frag). Kept by the Terrain component and brought up to date each
	// frame from what changed in its TerrainData.
	class TerrainRenderData
	{
	public:
		static constexpr uint32_t c_ChunkCells = 64;		// Cells along a chunk's side
		static constexpr uint32_t c_LayerTextureSize = 1024;	// Each layer's textures are resampled to this

		TerrainRenderData();
		~TerrainRenderData();

		// Rebuilds the chunks and weight maps that changed in 'data' since the last update (all of them for
		// another terrain or size), and the layer textures when the layers changed. Uploads to the GPU right away.
		void Update(const TerrainData& data, const TerrainComponent& terrain);

		struct Chunk
		{
			Ref<Mesh> ChunkMesh;		// Null when every cell of it is a hole
			AABB Bounds;				// In the terrain's space
		};
		const std::vector<Chunk>& GetChunks() const { return m_Chunks; }
		// What the depth, shadow and ID passes draw the chunks with: plain, opaque, one-sided.
		Material* GetBaseMaterial() const { return m_BaseMaterial.get(); }
		nvrhi::IBindingSet* GetBindingSet() const { return m_BindingSet; }
	private:
		void BuildChunk(const TerrainData& data, uint32_t chunkX, uint32_t chunkZ, float size);
		void UploadWeights(const TerrainData& data);
		void UpdateLayers(const TerrainComponent& terrain);
		void UpdateConstants(const TerrainData& data, const TerrainComponent& terrain);
	private:
		std::vector<Chunk> m_Chunks;
		uint32_t m_ChunksPerSide = 0;
		const TerrainData* m_BuiltFrom = nullptr;
		uint64_t m_BuiltVersion = 0;
		uint32_t m_BuiltResolution = 0;
		float m_BuiltSize = 0.0f;

		Ref<Material> m_BaseMaterial;
		nvrhi::TextureHandle m_Weights[2];
		nvrhi::TextureHandle m_LayerAlbedo, m_LayerNormal;
		std::string m_LayerKey;			// The layers' texture files the arrays were built from
		uint32_t m_AlbedoBits = 0, m_NormalBits = 0;
		nvrhi::BufferHandle m_Constants;
		ShaderInterop::TerrainShaderData m_UploadedConstants {};
		bool m_ConstantsUploaded = false;
		nvrhi::BindingSetHandle m_BindingSet;
	};

}
