#pragma once

#include "Bellows/Core/Base.h"
#include "Bellows/Math/AABB.h"
#include "Bellows/Renderer/Mesh.h"
#include "Bellows/Renderer/ShaderInterop.h"

#include <glm/glm.hpp>
#include <nvrhi/nvrhi.h>

#include <string>
#include <vector>

namespace Bellows {

	class Material;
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

		static constexpr uint32_t c_LowCells = 4;			// Ground cells along a side of a low surface's cell

		struct Chunk
		{
			Ref<Mesh> ChunkMesh;		// Null when every cell of it is a hole
			AABB Bounds;				// In the terrain's space

			// For occlusion culling: a simpler surface nowhere above the ground (each corner as low as the
			// ground in the cells around it), 4 by 4 ground cells to a cell. Seen from a camera above the
			// ground, what it hides the ground hides too, nearer. The highest ground in each of its cells,
			// row by row, says where the camera is above the ground.
			std::vector<Vertex> LowVertices;
			std::vector<uint32_t> LowIndices;
			std::vector<float> LowCellTops;
			uint32_t LowCellsX = 0;
		};
		const std::vector<Chunk>& GetChunks() const { return m_Chunks; }
		// What the depth, shadow and ID passes draw the chunks with: plain, opaque, one-sided.
		Material* GetBaseMaterial() const { return m_BaseMaterial.get(); }
		nvrhi::IBindingSet* GetBindingSet() const { return m_BindingSet; }

		// True when the chunks' low surfaces may hide things from a camera at 'localEye' (in the terrain's
		// space): the terrain has no holes (a sight line could dive through one), and the camera is over
		// it, higher than all the ground around it by more than 'clearance' (its near plane's distance).
		bool CanHideWithLowSurfaces(const glm::vec3& localEye, float clearance) const;
		// How far from the eye a perspective camera's near plane reaches: its corners, past the near
		// distance itself. The GPU cuts away everything nearer the eye than the plane.
		static float NearPlaneReach(float nearClip, const glm::mat4& projection);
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
		bool m_HasHoles = false;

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
