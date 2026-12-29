#include "bwpch.h"
#include "Bellows/Renderer/Texture.h"

#include "Bellows/Core/FileSystem.h"
#include "Bellows/Renderer/DeferredGpuWork.h"
#include "Bellows/Renderer/Renderer.h"

#include <stb_image.h>
#include <tinyexr.h>

namespace Bellows {

	namespace {

		// The GPU couldn't make a texture, most often because its memory is full; the texture is left
		// without an image (drawn as missing) rather than written into one that isn't there.
		void ReportTextureFailure(const std::string& name, const nvrhi::TextureDesc& desc)
		{
			BW_CORE_ERROR("Couldn't make the texture '{}' ({} x {}, {} mip level(s)), so it isn't shown. The graphics card may be out of memory: "
				"free what the game no longer shows (bellows.free_unused_assets) or use smaller textures",
				name, desc.width, desc.height, desc.mipLevels);
		}

		constexpr size_t c_MaxImageFileSize = size_t(512) * 1024 * 1024;
		// The same limit as STBI_MAX_DIMENSIONS (VendorImplementations.cpp), for OpenEXR too.
		constexpr int c_MaxImageDimension = 16384;

		// Exact sRGB <-> linear conversion tables for 8-bit values.
		struct SRGBTables
		{
			std::array<float, 256> ToLinear {};

			SRGBTables()
			{
				for (int i = 0; i < 256; i++)
				{
					const float c = static_cast<float>(i) / 255.0f;
					ToLinear[i] = c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
				}
			}
		};

		const SRGBTables& GetSRGBTables()
		{
			static SRGBTables s_Tables;
			return s_Tables;
		}

		uint8_t LinearToSRGB8(float linear)
		{
			linear = std::clamp(linear, 0.0f, 1.0f);
			const float encoded = linear <= 0.0031308f ? linear * 12.92f : 1.055f * std::pow(linear, 1.0f / 2.4f) - 0.055f;
			return static_cast<uint8_t>(std::lround(encoded * 255.0f));
		}

		// 2x2 box-filtered downsample. Color channels are averaged in linear space for sRGB textures;
		// alpha is always linear. Odd dimensions clamp at the edge.
		std::vector<uint8_t> DownsampleRGBA8(const std::vector<uint8_t>& source, uint32_t width, uint32_t height, bool srgb)
		{
			const uint32_t newWidth = std::max(width / 2, 1u);
			const uint32_t newHeight = std::max(height / 2, 1u);
			std::vector<uint8_t> result(static_cast<size_t>(newWidth) * newHeight * 4);
			const auto& tables = GetSRGBTables();

			for (uint32_t y = 0; y < newHeight; y++)
			{
				for (uint32_t x = 0; x < newWidth; x++)
				{
					float sum[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
					for (uint32_t dy = 0; dy < 2; dy++)
					{
						for (uint32_t dx = 0; dx < 2; dx++)
						{
							const uint32_t sx = std::min(x * 2 + dx, width - 1);
							const uint32_t sy = std::min(y * 2 + dy, height - 1);
							const uint8_t* pixel = &source[(static_cast<size_t>(sy) * width + sx) * 4];
							for (int c = 0; c < 3; c++)
								sum[c] += srgb ? tables.ToLinear[pixel[c]] : static_cast<float>(pixel[c]) / 255.0f;
							sum[3] += static_cast<float>(pixel[3]) / 255.0f;
						}
					}

					uint8_t* destination = &result[(static_cast<size_t>(y) * newWidth + x) * 4];
					for (int c = 0; c < 3; c++)
					{
						const float average = sum[c] * 0.25f;
						destination[c] = srgb ? LinearToSRGB8(average) : static_cast<uint8_t>(std::lround(std::clamp(average, 0.0f, 1.0f) * 255.0f));
					}
					destination[3] = static_cast<uint8_t>(std::lround(std::clamp(sum[3] * 0.25f, 0.0f, 1.0f) * 255.0f));
				}
			}
			return result;
		}

	}

	namespace {

		bool IsOpenEXR(const void* data, size_t size)
		{
			static constexpr uint8_t c_Magic[4] = { 0x76, 0x2F, 0x31, 0x01 };
			return size >= 4 && std::memcmp(data, c_Magic, 4) == 0;
		}

		// Float RGBA pixels as a texture: kept as float, or clamped to 8 bits (with mips) for material maps.
		Ref<Texture2D> CreateFromFloatPixels(uint32_t width, uint32_t height, const float* pixels, TextureColorSpace colorSpace,
			const std::string& debugName, bool keepHighDynamicRange)
		{
			if (keepHighDynamicRange)
				return Texture2D::CreateFromRGBA32F(width, height, pixels, debugName);

			const bool srgb = colorSpace == TextureColorSpace::SRGB;
			const size_t count = static_cast<size_t>(width) * height;
			std::vector<uint8_t> rgba8(count * 4);
			for (size_t i = 0; i < count; i++)
			{
				for (int c = 0; c < 3; c++)
				{
					const float value = pixels[i * 4 + c];
					rgba8[i * 4 + c] = srgb ? LinearToSRGB8(value) : static_cast<uint8_t>(std::lround(std::clamp(value, 0.0f, 1.0f) * 255.0f));
				}
				rgba8[i * 4 + 3] = static_cast<uint8_t>(std::lround(std::clamp(pixels[i * 4 + 3], 0.0f, 1.0f) * 255.0f));
			}
			return Texture2D::CreateFromRGBA8(width, height, rgba8.data(), colorSpace, debugName);
		}

	}

	uint32_t Texture2D::CalculateMipCount(uint32_t width, uint32_t height)
	{
		uint32_t levels = 1;
		uint32_t size = std::max(width, height);
		while (size > 1)
		{
			size /= 2;
			levels++;
		}
		return levels;
	}

	Ref<Texture2D> Texture2D::LoadFromFile(const std::filesystem::path& path, TextureColorSpace colorSpace, bool keepHighDynamicRange)
	{
		Buffer data = FileSystem::ReadBinaryFile(path);
		if (!data)
		{
			BW_CORE_ERROR("Failed to read texture '{}'", path.string());
			return nullptr;
		}
		return LoadFromMemory(data.Data(), data.Size(), colorSpace, path.filename().string(), keepHighDynamicRange);
	}

	std::optional<DecodedImage> Texture2D::Decode(const void* data, size_t size, const std::string& debugName)
	{
		const auto* bytes = static_cast<const stbi_uc*>(data);
		int width = 0, height = 0, channels = 0;
		// Decoders take an int size, and no real texture file comes near this.
		if (!data || size == 0 || size > c_MaxImageFileSize)
		{
			BW_CORE_ERROR("Image '{}' is {} bytes; images can be up to {} MB", debugName, size, c_MaxImageFileSize / (1024 * 1024));
			return std::nullopt;
		}

		DecodedImage image;
		if (IsOpenEXR(data, size))
		{
			float* pixels = nullptr;
			const char* error = nullptr;
			if (LoadEXRFromMemory(&pixels, &width, &height, static_cast<const unsigned char*>(data), size, &error) != TINYEXR_SUCCESS)
			{
				BW_CORE_ERROR("Failed to decode EXR image '{}': {}", debugName, error ? error : "unknown error");
				if (error)
					FreeEXRErrorMessage(error);
				return std::nullopt;
			}
			image.Pixels.reset(pixels);
			image.HighDynamicRange = true;
			if (width > 0 && height > 0 && width <= c_MaxImageDimension && height <= c_MaxImageDimension)
			{
				image.Width = static_cast<uint32_t>(width);
				image.Height = static_cast<uint32_t>(height);
			}
		}
		else if (stbi_is_hdr_from_memory(bytes, static_cast<int>(size)))
		{
			float* pixels = stbi_loadf_from_memory(bytes, static_cast<int>(size), &width, &height, &channels, 4);
			if (!pixels)
			{
				BW_CORE_ERROR("Failed to decode HDR image '{}': {}", debugName, stbi_failure_reason());
				return std::nullopt;
			}
			image.Pixels.reset(pixels);
			image.HighDynamicRange = true;
			image.Width = static_cast<uint32_t>(width);
			image.Height = static_cast<uint32_t>(height);
		}
		else
		{
			stbi_uc* pixels = stbi_load_from_memory(bytes, static_cast<int>(size), &width, &height, &channels, 4);
			if (!pixels)
			{
				BW_CORE_ERROR("Failed to decode image '{}': {}", debugName, stbi_failure_reason());
				return std::nullopt;
			}
			image.Pixels.reset(pixels);
			image.Width = static_cast<uint32_t>(width);
			image.Height = static_cast<uint32_t>(height);
		}

		if (image.Width == 0 || image.Height == 0)
		{
			BW_CORE_ERROR("Image '{}' has no pixels, or is over {} pixels on a side", debugName, c_MaxImageDimension);
			return std::nullopt;
		}
		return image;
	}

	Ref<Texture2D> Texture2D::LoadFromMemory(const void* data, size_t size, TextureColorSpace colorSpace, const std::string& debugName,
		bool keepHighDynamicRange)
	{
		const std::optional<DecodedImage> image = Decode(data, size, debugName);
		if (!image)
			return nullptr;
		return CreateFromDecoded(*image, colorSpace, debugName, keepHighDynamicRange);
	}

	Ref<Texture2D> Texture2D::CreateFromDecoded(const DecodedImage& image, TextureColorSpace colorSpace, const std::string& debugName,
		bool keepHighDynamicRange)
	{
		if (image.HighDynamicRange)
			return CreateFromFloatPixels(image.Width, image.Height, image.GetPixelsFloat(), colorSpace, debugName, keepHighDynamicRange);
		return CreateFromRGBA8(image.Width, image.Height, image.GetPixels8(), colorSpace, debugName);
	}

	std::vector<std::vector<uint8_t>> Texture2D::BuildMipLevels(uint32_t width, uint32_t height, const void* pixels, uint32_t mipCount, bool srgb)
	{
		std::vector<std::vector<uint8_t>> levels;
		levels.reserve(mipCount);
		levels.emplace_back(static_cast<const uint8_t*>(pixels), static_cast<const uint8_t*>(pixels) + static_cast<size_t>(width) * height * 4);
		uint32_t levelWidth = width;
		uint32_t levelHeight = height;
		while (levels.size() < mipCount)
		{
			levels.push_back(DownsampleRGBA8(levels.back(), levelWidth, levelHeight, srgb));
			levelWidth = std::max(levelWidth / 2, 1u);
			levelHeight = std::max(levelHeight / 2, 1u);
		}
		return levels;
	}

	Ref<Texture2D> Texture2D::CreateFromRGBA8(uint32_t width, uint32_t height, const void* pixels, TextureColorSpace colorSpace,
		const std::string& debugName, bool generateMips, bool renderTarget)
	{
		// Without the renderer (tools, tests, exporting without a window) there's no GPU to make it on.
		if (width == 0 || height == 0 || !pixels || !Renderer::IsInitialized())
			return nullptr;

		const bool srgb = colorSpace == TextureColorSpace::SRGB;
		const uint32_t mipCount = generateMips ? CalculateMipCount(width, height) : 1;
		std::vector<std::vector<uint8_t>> levels = BuildMipLevels(width, height, pixels, mipCount, srgb);

		Ref<Texture2D> texture = CreateRef<Texture2D>();
		texture->m_Width = width;
		texture->m_Height = height;
		texture->m_MipCount = mipCount;
		texture->m_DebugName = debugName;
		texture->m_IsRGBA8 = true;
		texture->m_IsSRGB = srgb;

		auto upload = [texture, levels = std::move(levels), srgb, renderTarget]
		{
			nvrhi::TextureDesc desc;
			desc.width = texture->m_Width;
			desc.height = texture->m_Height;
			desc.mipLevels = texture->m_MipCount;
			desc.format = srgb ? nvrhi::Format::SRGBA8_UNORM : nvrhi::Format::RGBA8_UNORM;
			desc.debugName = texture->m_DebugName;
			desc.isRenderTarget = renderTarget;
			desc.initialState = nvrhi::ResourceStates::ShaderResource;
			desc.keepInitialState = true;

			nvrhi::TextureHandle handle = Renderer::GetDevice()->createTexture(desc);
			if (!handle)
			{
				ReportTextureFailure(texture->m_DebugName, desc);
				return false;
			}
			Renderer::ExecuteImmediate([&](nvrhi::ICommandList* commandList)
			{
				uint32_t levelWidth = texture->m_Width;
				for (uint32_t mip = 0; mip < levels.size(); mip++)
				{
					commandList->writeTexture(handle, 0, mip, levels[mip].data(), static_cast<size_t>(levelWidth) * 4);
					levelWidth = std::max(levelWidth / 2, 1u);
				}
			});
			texture->m_Texture = handle;
			return true;
		};

		// Loading on a job system thread: the mips are made here, and the main thread makes the GPU
		// texture later; the texture is handed out now, without a handle until then.
		if (DeferredGpuWork::IsDeferring())
		{
			DeferredGpuWork::Defer([upload = std::move(upload)] { upload(); });
			return texture;
		}
		return upload() ? texture : nullptr;
	}

	bool Texture2D::Update(const void* pixels)
	{
		if (!pixels || !m_IsRGBA8 || !m_Texture || !Renderer::IsInitialized())
			return false;
		const std::vector<std::vector<uint8_t>> levels = BuildMipLevels(m_Width, m_Height, pixels, m_MipCount, m_IsSRGB);
		// A later submission on the same queue: its barriers wait for the frames that read the old pixels.
		Renderer::ExecuteImmediate([&](nvrhi::ICommandList* commandList)
		{
			uint32_t levelWidth = m_Width;
			for (uint32_t mip = 0; mip < levels.size(); mip++)
			{
				commandList->writeTexture(m_Texture, 0, mip, levels[mip].data(), static_cast<size_t>(levelWidth) * 4);
				levelWidth = std::max(levelWidth / 2, 1u);
			}
		});
		return true;
	}

	Ref<Texture2D> Texture2D::CreateCompressed(const CompressedImage& image, const std::string& debugName)
	{
		if (image.Width == 0 || image.Height == 0 || image.Levels.empty() || !Renderer::IsInitialized())
			return nullptr;
		Ref<Texture2D> texture = CreateRef<Texture2D>();
		texture->m_Width = image.Width;
		texture->m_Height = image.Height;
		texture->m_MipCount = static_cast<uint32_t>(image.Levels.size());
		texture->m_DebugName = debugName;

		auto upload = [texture, image]
		{
			nvrhi::TextureDesc desc;
			desc.width = texture->m_Width;
			desc.height = texture->m_Height;
			desc.mipLevels = texture->m_MipCount;
			switch (image.Format)
			{
				case CompressedFormat::BC7:		desc.format = nvrhi::Format::BC7_UNORM; break;
				case CompressedFormat::BC7SRGB:	desc.format = nvrhi::Format::BC7_UNORM_SRGB; break;
				case CompressedFormat::BC5:		desc.format = nvrhi::Format::BC5_UNORM; break;
			}
			desc.debugName = texture->m_DebugName;
			desc.initialState = nvrhi::ResourceStates::ShaderResource;
			desc.keepInitialState = true;
			nvrhi::TextureHandle handle = Renderer::GetDevice()->createTexture(desc);
			if (!handle)
			{
				ReportTextureFailure(texture->m_DebugName, desc);
				return false;
			}
			Renderer::ExecuteImmediate([&](nvrhi::ICommandList* commandList)
			{
				uint32_t levelWidth = texture->m_Width;
				for (uint32_t mip = 0; mip < image.Levels.size(); mip++)
				{
					// A row of blocks at a time: four rows of pixels.
					const size_t blockRow = static_cast<size_t>((levelWidth + 3) / 4) * CompressedImage::c_BlockBytes;
					commandList->writeTexture(handle, 0, mip, image.Levels[mip].data(), blockRow);
					levelWidth = std::max(levelWidth / 2, 1u);
				}
			});
			texture->m_Texture = handle;
			return true;
		};

		// Loading on a job system thread: the main thread makes the GPU texture later.
		if (DeferredGpuWork::IsDeferring())
		{
			DeferredGpuWork::Defer([upload = std::move(upload)] { upload(); });
			return texture;
		}
		return upload() ? texture : nullptr;
	}

	Ref<Texture2D> Texture2D::CreateFromRGBA32F(uint32_t width, uint32_t height, const float* pixels, const std::string& debugName)
	{
		if (!Renderer::IsInitialized())
			return nullptr;
		// Loading on a job system thread: handed out now, made on the main thread later.
		if (DeferredGpuWork::IsDeferring() && width > 0 && height > 0 && pixels)
		{
			Ref<Texture2D> texture = CreateRef<Texture2D>();
			texture->m_Width = width;
			texture->m_Height = height;
			texture->m_IsHDR = true;
			texture->m_DebugName = debugName;
			std::vector<float> copy(pixels, pixels + static_cast<size_t>(width) * height * 4);
			DeferredGpuWork::Defer([texture, copy = std::move(copy), width, height, debugName]
			{
				if (const Ref<Texture2D> made = CreateFromRGBA32F(width, height, copy.data(), debugName))
					texture->m_Texture = made->m_Texture;
			});
			return texture;
		}
		if (width == 0 || height == 0 || !pixels)
			return nullptr;

		nvrhi::TextureDesc desc;
		desc.width = width;
		desc.height = height;
		desc.format = nvrhi::Format::RGBA32_FLOAT;
		desc.debugName = debugName;
		desc.initialState = nvrhi::ResourceStates::ShaderResource;
		desc.keepInitialState = true;

		nvrhi::TextureHandle handle = Renderer::GetDevice()->createTexture(desc);
		if (!handle)
		{
			ReportTextureFailure(debugName, desc);
			return nullptr;
		}

		Renderer::ExecuteImmediate([&](nvrhi::ICommandList* commandList)
		{
			commandList->writeTexture(handle, 0, 0, pixels, static_cast<size_t>(width) * 4 * sizeof(float));
		});

		Ref<Texture2D> texture = CreateRef<Texture2D>();
		texture->m_Texture = handle;
		texture->m_Width = width;
		texture->m_Height = height;
		texture->m_MipCount = 1;
		texture->m_IsHDR = true;
		texture->m_DebugName = debugName;
		return texture;
	}

}
