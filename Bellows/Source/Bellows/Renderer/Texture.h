#pragma once

#include "Bellows/Core/Base.h"

#include <nvrhi/nvrhi.h>

#include <cstdlib>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace Bellows {

	enum class TextureColorSpace : uint8_t
	{
		Linear = 0,	// Data textures: normals, roughness, masks
		SRGB,		// Color textures: albedo, emissive
	};

	// An image file decoded on the CPU, before it becomes a texture: Width * Height RGBA pixels, 8-bit,
	// or 32-bit float for high dynamic range files (.hdr, .exr). It owns the decoder's own buffer, so a
	// big image isn't copied on its way to the GPU (stb_image and tinyexr both allocate with malloc).
	struct DecodedImage
	{
		uint32_t Width = 0;
		uint32_t Height = 0;
		bool HighDynamicRange = false;
		std::unique_ptr<void, void (*)(void*)> Pixels { nullptr, &std::free };

		const uint8_t* GetPixels8() const { return HighDynamicRange ? nullptr : static_cast<const uint8_t*>(Pixels.get()); }
		const float* GetPixelsFloat() const { return HighDynamicRange ? static_cast<const float*>(Pixels.get()) : nullptr; }
	};

	// Block-compressed formats an imported texture can have (TextureImport.h): 4 by 4 pixels a block.
	enum class CompressedFormat : uint32_t
	{
		BC7 = 1,		// RGBA, 16 bytes a block: data textures (roughness, masks)
		BC7SRGB = 2,	// The same, sRGB: color textures (albedo, emissive)
		BC5 = 3,		// Red and green only, 16 bytes a block: normal maps (the shader works out blue)
	};

	// A compressed image with its mips: level 0 is Width by Height, each next one half as big (at least 1).
	struct CompressedImage
	{
		CompressedFormat Format = CompressedFormat::BC7;
		uint32_t Width = 0;
		uint32_t Height = 0;
		std::vector<std::vector<uint8_t>> Levels;

		static constexpr uint32_t c_BlockBytes = 16;
		// The bytes a level 'width' by 'height' pixels takes: whole 4 by 4 blocks, edges padded.
		static size_t GetLevelSize(uint32_t width, uint32_t height)
		{
			return static_cast<size_t>((width + 3) / 4) * ((height + 3) / 4) * c_BlockBytes;
		}
	};

	// 2D GPU texture with a full mip chain. Only a texture made from RGBA8 pixels can be given new ones
	// (Update), as script-made textures are (Asset/RuntimeTextures.h).
	class Texture2D
	{
	public:
		// Loads PNG/JPG/TGA/BMP (8-bit) or high dynamic range images (.hdr, OpenEXR .exr).
		// High dynamic range images become 32-bit float textures (no mips) when 'keepHighDynamicRange'
		// is set (sky environments); otherwise they are clamped to 0-1 and stored as 8-bit with mips,
		// like any material map, which keeps big downloaded maps small and free of shimmer.
		static Ref<Texture2D> LoadFromFile(const std::filesystem::path& path, TextureColorSpace colorSpace, bool keepHighDynamicRange = false);
		static Ref<Texture2D> LoadFromMemory(const void* data, size_t size, TextureColorSpace colorSpace, const std::string& debugName,
			bool keepHighDynamicRange = false);
		// Decodes an image file with the same checks LoadFromMemory makes (size, formats, dimensions), without
		// a GPU. Logs why and returns nothing when the file is refused or damaged.
		static std::optional<DecodedImage> Decode(const void* data, size_t size, const std::string& debugName);
		// A texture from an image already decoded (on another thread, say), as LoadFromMemory makes it.
		static Ref<Texture2D> CreateFromDecoded(const DecodedImage& image, TextureColorSpace colorSpace, const std::string& debugName,
			bool keepHighDynamicRange = false);
		// Creates a texture from tightly packed RGBA8 pixels.
		// 'renderTarget': it can also be drawn into, a mip at a time (a camera's view, its mip chain).
		static Ref<Texture2D> CreateFromRGBA8(uint32_t width, uint32_t height, const void* pixels, TextureColorSpace colorSpace,
			const std::string& debugName, bool generateMips = true, bool renderTarget = false);
		// Sends new pixels to a texture made by CreateFromRGBA8 (the same size, tightly packed), mips and all.
		// The draws already recorded keep what they had; the next ones see the new pixels. False when the
		// texture isn't an RGBA8 one of that size, or has no GPU texture.
		bool Update(const void* pixels);
		// Creates a texture from tightly packed RGBA32F pixels (no mips).
		static Ref<Texture2D> CreateFromRGBA32F(uint32_t width, uint32_t height, const float* pixels, const std::string& debugName);
		// Creates a texture from a compressed image and its mips, as they are.
		static Ref<Texture2D> CreateCompressed(const CompressedImage& image, const std::string& debugName);
		// The mip chain of RGBA8 pixels a texture made from them has: level 0 is the image itself; each next
		// one averages 2 by 2 pixels (color in linear light for sRGB images).
		static std::vector<std::vector<uint8_t>> BuildMipLevels(uint32_t width, uint32_t height, const void* pixels, uint32_t mipCount, bool srgb);

		nvrhi::ITexture* GetHandle() const { return m_Texture; }
		uint32_t GetWidth() const { return m_Width; }
		uint32_t GetHeight() const { return m_Height; }
		uint32_t GetMipCount() const { return m_MipCount; }
		bool IsHDR() const { return m_IsHDR; }
		const std::string& GetDebugName() const { return m_DebugName; }

		static uint32_t CalculateMipCount(uint32_t width, uint32_t height);
	private:
		nvrhi::TextureHandle m_Texture;
		uint32_t m_Width = 0;
		uint32_t m_Height = 0;
		uint32_t m_MipCount = 1;
		bool m_IsHDR = false;
		bool m_IsRGBA8 = false;
		bool m_IsSRGB = false;
		std::string m_DebugName;
	};

	// GPU cube map (environment maps). Created by Environment.
	class TextureCube
	{
	public:
		TextureCube(nvrhi::TextureHandle texture, uint32_t size, uint32_t mipCount)
			: m_Texture(std::move(texture)), m_Size(size), m_MipCount(mipCount) {}

		nvrhi::ITexture* GetHandle() const { return m_Texture; }
		uint32_t GetSize() const { return m_Size; }
		uint32_t GetMipCount() const { return m_MipCount; }
	private:
		nvrhi::TextureHandle m_Texture;
		uint32_t m_Size = 0;
		uint32_t m_MipCount = 1;
	};

}
