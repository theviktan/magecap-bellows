#pragma once

#include "Bellows/Core/Base.h"
#include "Bellows/Renderer/Texture.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace Bellows {

	// What a material texture is for, which decides how it's compressed.
	enum class MaterialTextureUse : uint8_t
	{
		Color,		// Albedo, emissive: sRGB, BC7
		Data,		// Metallic, roughness, occlusion: linear, BC7
		Normal,		// Normal maps: linear, BC5 (red and green; the shader works out blue)
		Effect,		// Particles, trails, beams, effect shapes, decals: sRGB, BC7 weighted for see-through edges
	};

	// Material textures, imported: compressed for the GPU (BC7, or BC5 for normal maps) with their mips,
	// once, into the project's import cache (<project>/.bellows/Imported), and loaded from there afterwards
	// until the source file changes. Sprites, UI images and other pictures drawn as they are aren't
	// imported. A texture whose .bimport says "Texture": { "Compression": "None" } is loaded as before.
	namespace TextureImport {

		// Bumped when what an import makes changes, so old cache files are made again.
		constexpr uint32_t c_Version = 1;

		TextureColorSpace GetColorSpace(MaterialTextureUse use);
		CompressedFormat GetFormat(MaterialTextureUse use);
		// Block compression needs whole 4 by 4 blocks: both sides a multiple of 4.
		bool CanCompress(uint32_t width, uint32_t height);

		// Compresses RGBA8 pixels and the mips made from them (Texture2D::BuildMipLevels), on the job system.
		CompressedImage Compress(const uint8_t* pixels, uint32_t width, uint32_t height, MaterialTextureUse use);
		// One BC7 block (mode 5) for 4 by 4 RGBA8 pixels whose fully see-through pixels stay exactly so: alpha
		// runs from exactly 0 to the block's most, color along the box of the pixels that show. Plainer than the encoder's;
		// an effect's picture uses it for the rare block the encoder can't keep see-through (faint mip edges).
		void WriteSeeThroughBlock(const uint8_t* rgba, uint8_t* block);

		// A .btex file's bytes, and back. Load says why it can't use the bytes (damaged, a newer Bellows).
		std::vector<uint8_t> Save(const CompressedImage& image);
		std::optional<CompressedImage> Load(std::span<const uint8_t> bytes, std::string& reason);

		// Whether a texture file's .bimport allows compressing it (it does unless it says "None").
		bool IsCompressionAllowed(const std::filesystem::path& file);
		// Sets it in the file's .bimport, keeping what else is there. False when that can't be written.
		bool SetCompressionAllowed(const std::filesystem::path& file, bool allowed);

		// An image ready for the GPU: compressed (from the cache, or imported into it now), or decoded as it
		// is when it can't be compressed (a high dynamic range or odd-sized image, no cache, or "None").
		// Neither when the image can't be read.
		struct ImportedImage
		{
			std::optional<CompressedImage> Compressed;
			std::optional<DecodedImage> Decoded;
		};
		// Without the GPU, so on any thread: the encoded image 'data', named in the cache (ImportCache.h) by
		// 'source' (the file it's in) and 'index' (which image of that file, for a model's; nothing for an
		// image file). Without a cache it's decoded as it is.
		ImportedImage ImportImage(const void* data, size_t size, const std::filesystem::path& source, std::optional<uint32_t> index,
			MaterialTextureUse use, const std::string& debugName);
		Ref<Texture2D> CreateTexture(const ImportedImage& image, MaterialTextureUse use, const std::string& debugName);
		// What an import of one image for one use is named by in the cache, besides its source (ImportCache).
		std::string GetCacheDetails(std::optional<uint32_t> index, MaterialTextureUse use);
		// The cached import of a model's image, without reading the model: nothing when there's none (not
		// imported yet, or it couldn't be compressed). Used by the model cache.
		std::optional<CompressedImage> LoadCached(const std::filesystem::path& source, uint32_t index, MaterialTextureUse use);

		// A material texture from an image file, imported or as Texture2D::LoadFromFile makes it.
		Ref<Texture2D> LoadMaterialTexture(const std::filesystem::path& file, MaterialTextureUse use);

	}

}
