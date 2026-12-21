#pragma once

#include "Bellows/Animation/AnimationClip.h"
#include "Bellows/Asset/TextureImport.h"
#include "Bellows/Animation/Skeleton.h"
#include "Bellows/Core/Base.h"
#include "Bellows/Core/Log.h"
#include "Bellows/Renderer/Material.h"
#include "Bellows/Renderer/Mesh.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace Bellows {

	// Imported models, kept in the project's import cache (ImportCache.h) as .bmodel files: everything
	// MeshImporter makes from a glTF file (vertices, triangles, LODs, UV maps, point colors, materials,
	// skeleton, skin and clips), so a model loads without parsing the file or simplifying its parts again. A
	// material's textures are named by the model's image they came from and found in the same cache
	// (TextureImport::LoadCached). Clip events aren't kept: they come from the model's .bimport, which
	// can change without the model, so they're applied after loading as after importing.
	namespace ModelCache {

		// Bump when what an import makes changes, so models are imported again.
		constexpr uint32_t c_Version = 2;

		// Where one of a model material's textures came from: which of the file's images (-1: none, or
		// one that couldn't be read) and the texture's name.
		struct TextureSource
		{
			int32_t Image = -1;
			std::string Name;
		};
		// The textures a glTF material can have, in this order.
		constexpr std::array<MaterialTexture, 5> c_MaterialTextures = { MaterialTexture::Albedo, MaterialTexture::MetallicRoughness,
			MaterialTexture::Normal, MaterialTexture::Occlusion, MaterialTexture::Emissive };
		using MaterialTextureSources = std::array<TextureSource, c_MaterialTextures.size()>;
		// What a material texture is imported for: color (albedo, emissive), a normal map, or data.
		MaterialTextureUse GetTextureUse(MaterialTexture texture);

		// What the importer said about the model, logged again whenever it loads from the cache.
		struct Message
		{
			LogLevel Level = LogLevel::Info;
			std::string Text;
		};

		// What an import knows besides the mesh: its materials' texture sources (one per material, in the
		// mesh's order) and its messages.
		struct Record
		{
			std::vector<MaterialTextureSources> MaterialTextures;
			std::vector<Message> Messages;
		};

		// A cached model read from its file, before anything is made on the GPU.
		struct CachedMaterial
		{
			std::string Name;
			MaterialProperties Properties;
			MaterialTextureSources Textures;
		};
		struct CachedClip
		{
			std::string Name;
			std::vector<AnimationTrack> Tracks;
			std::optional<bool> Loop;
		};
		struct CachedSkin
		{
			std::vector<Joint> Joints;
			std::vector<SkinVertex> Vertices;
			std::vector<CachedClip> Clips;
		};
		struct CachedModel
		{
			std::string Name;
			std::vector<Vertex> Vertices;
			std::vector<uint32_t> Indices;
			std::vector<Submesh> Submeshes;
			std::vector<CachedMaterial> Materials;
			uint32_t UVMapCount = 1;
			std::vector<glm::vec2> ExtraUVMaps;
			std::vector<glm::vec4> Colors;				// Point colors, one per vertex, or none
			std::optional<CachedSkin> Skin;
			std::vector<Message> Messages;
		};

		// A .bmodel file's bytes for an imported mesh. 'record' has one entry per material of the mesh.
		std::vector<uint8_t> Save(const Mesh& mesh, const Record& record);
		// Reads .bmodel bytes, checking every count, range and index, so damaged bytes are refused and
		// never read past (reason says why: damaged, or made by a newer Bellows).
		std::optional<CachedModel> Load(std::span<const uint8_t> bytes, std::string& reason);
		// The mesh, with its textures from the import cache, as MeshImporter made it from 'source'. Null
		// when a texture isn't in the cache (an image that couldn't be compressed, or a cleared cache):
		// the model is then imported from its file.
		Ref<Mesh> CreateMesh(CachedModel model, const std::filesystem::path& source);

	}

}
