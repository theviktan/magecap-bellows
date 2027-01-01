#include "bwpch.h"
#include "Bellows/Asset/TextureImport.h"

#include "Bellows/Asset/AssetDatabase.h"
#include "Bellows/Asset/ImportCache.h"
#include "Bellows/Core/FileSystem.h"
#include "Bellows/Core/JobSystem.h"

#include <bc7decomp.h>
#include <bc7enc.h>
#include <rgbcx.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <mutex>

namespace Bellows {

	namespace {

		constexpr char c_Magic[4] = { 'B', 'T', 'E', 'X' };
		constexpr uint32_t c_FileVersion = 1;
		constexpr uint32_t c_MaxSize = 16384;		// The largest texture side Vulkan promises

		// What a .btex file starts with (little-endian); then, for each level, its byte count (u32) and bytes.
		struct FileHeader
		{
			char Magic[4];
			uint32_t Version;
			uint32_t Format;
			uint32_t Width;
			uint32_t Height;
			uint32_t LevelCount;
		};
		static_assert(sizeof(FileHeader) == 24, "FileHeader is written as it is in memory, so it has no padding");

		// Whether a compressed block keeps every fully see-through pixel fully see-through: otherwise
		// additive, bright particles show a faint square around the picture. (A nearly see-through pixel
		// that becomes fully so changes nothing that shows.)
		bool KeepsSeeThroughEdges(const uint8_t* rgba, const uint8_t* block)
		{
			bc7decomp::color_rgba decoded[16];
			if (!bc7decomp::unpack_bc7(block, decoded))
				return false;
			for (int i = 0; i < 16; i++)
			{
				if (rgba[i * 4 + 3] == 0 && decoded[i].m_comps[3] != 0)
					return false;
			}
			return true;
		}

		void WriteBits(uint8_t* block, uint32_t& position, uint32_t count, uint32_t value)
		{
			for (uint32_t i = 0; i < count; i++, position++)
			{
				const uint8_t bit = static_cast<uint8_t>(1u << (position & 7));
				block[position >> 3] = static_cast<uint8_t>(((value >> i) & 1u) ? block[position >> 3] | bit : block[position >> 3] & ~bit);
			}
		}

		// An effect's picture: its see-through edges are what shows, so alpha is weighted more heavily
		// than brightness. A block that lets see-through pixels show is tried again with alpha weighted more
		// still, then with alpha above all in mode 5 (alpha apart, 8-bit ends with no shared bit), mode 7
		// and mode 6 (a mode whose ends share a low bit with the color can't always reach 0), and last
		// with a block made here.
		void EncodeEffectBlock(const uint8_t* rgba, uint8_t* out)
		{
			static const bc7enc_compress_block_params c_Effect = []
			{
				bc7enc_compress_block_params params;
				bc7enc_compress_block_params_init(&params);
				bc7enc_compress_block_params_init_perceptual_weights(&params);
				params.m_weights[3] = 256;
				params.m_max_partitions = 16;
				return params;
			}();
			static const std::array<bc7enc_compress_block_params, 4> c_Retries = []
			{
				std::array<bc7enc_compress_block_params, 4> retries { c_Effect, c_Effect, c_Effect, c_Effect };
				retries[0].m_weights[3] = 2048;
				// The most alpha can weigh: bc7enc multiplies a perceptual weight by 4 and an alpha error
				// (up to 255 squared) by that in 32 bits, which 8192 keeps below 2^31 (its mode 7 partition
				// estimate adds a pixel's errors in a signed int; its rough selectors keep that below 2^31 too).
				for (size_t i = 1; i < retries.size(); i++)
					retries[i].m_weights[3] = 8192;
				retries[1].m_mode_mask = 1u << 5;
				retries[2].m_mode_mask = 1u << 7;
				retries[3].m_mode_mask = 1u << 6;
				return retries;
			}();
			bc7enc_compress_block(out, rgba, &c_Effect);
			for (const bc7enc_compress_block_params& retry : c_Retries)
			{
				if (KeepsSeeThroughEdges(rgba, out))
					return;
				bc7enc_compress_block(out, rgba, &retry);
			}
			if (!KeepsSeeThroughEdges(rgba, out))
				TextureImport::WriteSeeThroughBlock(rgba, out);
		}

		void EncodeBlock(const uint8_t* rgba, CompressedFormat format, bool effect, uint8_t* out)
		{
			if (format == CompressedFormat::BC5)
			{
				rgbcx::encode_bc5(out, rgba, 0, 1, 4);
				return;
			}
			if (effect)
			{
				EncodeEffectBlock(rgba, out);
				return;
			}
			// Perceptual weights for color, even ones for data; a middle setting that keeps importing quick.
			static const bc7enc_compress_block_params c_Color = []
			{
				bc7enc_compress_block_params params;
				bc7enc_compress_block_params_init(&params);
				bc7enc_compress_block_params_init_perceptual_weights(&params);
				params.m_max_partitions = 16;
				return params;
			}();
			static const bc7enc_compress_block_params c_Data = []
			{
				bc7enc_compress_block_params params;
				bc7enc_compress_block_params_init(&params);
				bc7enc_compress_block_params_init_linear_weights(&params);
				params.m_max_partitions = 16;
				return params;
			}();
			bc7enc_compress_block(out, rgba, format == CompressedFormat::BC7SRGB ? &c_Color : &c_Data);
		}

		// One level's blocks, block rows shared out on the job system. Pixels past the edge of a level
		// smaller than a block repeat the last ones.
		std::vector<uint8_t> CompressLevel(const std::vector<uint8_t>& pixels, uint32_t width, uint32_t height, CompressedFormat format, bool effect)
		{
			const uint32_t blocksWide = (width + 3) / 4, blocksHigh = (height + 3) / 4;
			std::vector<uint8_t> out(CompressedImage::GetLevelSize(width, height));
			JobSystem::ParallelFor(blocksHigh, 4, [&](size_t begin, size_t end)
			{
				uint8_t block[16 * 4];
				for (size_t by = begin; by < end; by++)
				{
					for (uint32_t bx = 0; bx < blocksWide; bx++)
					{
						for (uint32_t y = 0; y < 4; y++)
						{
							const uint32_t sy = std::min(static_cast<uint32_t>(by) * 4 + y, height - 1);
							for (uint32_t x = 0; x < 4; x++)
							{
								const uint32_t sx = std::min(bx * 4 + x, width - 1);
								std::memcpy(&block[(y * 4 + x) * 4], &pixels[(static_cast<size_t>(sy) * width + sx) * 4], 4);
							}
						}
						EncodeBlock(block, format, effect, &out[(by * blocksWide + bx) * CompressedImage::c_BlockBytes]);
					}
				}
			});
			return out;
		}

		// The cache file for an import of one image for one use.
		std::filesystem::path CachePath(const std::filesystem::path& source, std::optional<uint32_t> index, MaterialTextureUse use)
		{
			return ImportCache::GetPath(source, "texture", TextureImport::c_Version, TextureImport::GetCacheDetails(index, use), ".btex");
		}

		std::optional<CompressedImage> ReadCached(const std::filesystem::path& cachePath, MaterialTextureUse use, std::string& reason)
		{
			const Buffer bytes = ImportCache::Read(cachePath);
			if (!bytes)
				return std::nullopt;
			std::optional<CompressedImage> cached = TextureImport::Load(std::span<const uint8_t>(bytes.Data(), static_cast<size_t>(bytes.Size())), reason);
			if (cached && cached->Format != TextureImport::GetFormat(use))
			{
				reason = "is for another use";
				return std::nullopt;
			}
			return cached;
		}

	}

	namespace TextureImport {

		TextureColorSpace GetColorSpace(MaterialTextureUse use)
		{
			return use == MaterialTextureUse::Color || use == MaterialTextureUse::Effect ? TextureColorSpace::SRGB : TextureColorSpace::Linear;
		}

		CompressedFormat GetFormat(MaterialTextureUse use)
		{
			switch (use)
			{
				case MaterialTextureUse::Color:		return CompressedFormat::BC7SRGB;
				case MaterialTextureUse::Effect:	return CompressedFormat::BC7SRGB;
				case MaterialTextureUse::Normal:	return CompressedFormat::BC5;
				default:							return CompressedFormat::BC7;
			}
		}

		bool CanCompress(uint32_t width, uint32_t height)
		{
			return width >= 4 && height >= 4 && width % 4 == 0 && height % 4 == 0 && width <= c_MaxSize && height <= c_MaxSize;
		}

		void WriteSeeThroughBlock(const uint8_t* rgba, uint8_t* block)
		{
			constexpr int c_Weights[4] = { 0, 21, 43, 64 };	// BC7's 2-bit interpolation weights, out of 64
			// The color box spans the pixels that show: effects draw color times alpha, so a fully see-through
			// pixel's color is never seen and would only pull the rest off (all 16 when none shows).
			uint8_t low[3] = { 255, 255, 255 }, high[3] = { 0, 0, 0 }, alphaHigh = 0;
			for (int i = 0; i < 16; i++)
				alphaHigh = std::max(alphaHigh, rgba[i * 4 + 3]);
			for (int i = 0; i < 16; i++)
			{
				if (alphaHigh != 0 && rgba[i * 4 + 3] == 0)
					continue;
				for (int c = 0; c < 3; c++)
				{
					low[c] = std::min(low[c], rgba[i * 4 + c]);
					high[c] = std::max(high[c], rgba[i * 4 + c]);
				}
			}
			// Color ends are 7 bits, read back as (v << 1) | (v >> 6).
			uint32_t colorEnds[2][3];
			int decodedEnds[2][3];
			for (int c = 0; c < 3; c++)
			{
				colorEnds[0][c] = low[c] >> 1;
				colorEnds[1][c] = high[c] >> 1;
				for (int e = 0; e < 2; e++)
					decodedEnds[e][c] = static_cast<int>((colorEnds[e][c] << 1) | (colorEnds[e][c] >> 6));
			}
			int colorIndex[16], alphaIndex[16];
			for (int i = 0; i < 16; i++)
			{
				int bestColor = 0, bestColorError = INT32_MAX, bestAlpha = 0, bestAlphaError = INT32_MAX;
				for (int k = 0; k < 4; k++)
				{
					int colorError = 0;
					for (int c = 0; c < 3; c++)
					{
						const int value = (decodedEnds[0][c] * (64 - c_Weights[k]) + decodedEnds[1][c] * c_Weights[k] + 32) >> 6;
						colorError += (value - rgba[i * 4 + c]) * (value - rgba[i * 4 + c]);
					}
					if (colorError < bestColorError)
					{
						bestColorError = colorError;
						bestColor = k;
					}
					const int alpha = (alphaHigh * c_Weights[k] + 32) >> 6;
					// A see-through pixel takes only index 0, which is exactly 0.
					const int alphaError = rgba[i * 4 + 3] == 0 && alpha != 0 ? INT32_MAX : std::abs(alpha - rgba[i * 4 + 3]);
					if (alphaError < bestAlphaError)
					{
						bestAlphaError = alphaError;
						bestAlpha = k;
					}
				}
				colorIndex[i] = bestColor;
				alphaIndex[i] = bestAlpha;
			}
			// The first pixel's indices have only one bit (the anchor): swap ends so it's 0 or 1. An alpha
			// swap keeps see-through pixels exact, as index 3 is then exactly 0.
			uint32_t alphaEnds[2] = { 0, alphaHigh };
			if (colorIndex[0] >= 2)
			{
				std::swap(colorEnds[0], colorEnds[1]);
				for (int& index : colorIndex)
					index = 3 - index;
			}
			if (alphaIndex[0] >= 2)
			{
				std::swap(alphaEnds[0], alphaEnds[1]);
				for (int& index : alphaIndex)
					index = 3 - index;
			}
			std::memset(block, 0, CompressedImage::c_BlockBytes);
			uint32_t position = 0;
			WriteBits(block, position, 6, 1u << 5);	// Mode 5
			WriteBits(block, position, 2, 0);			// No channel rotation
			for (int c = 0; c < 3; c++)
			{
				WriteBits(block, position, 7, colorEnds[0][c]);
				WriteBits(block, position, 7, colorEnds[1][c]);
			}
			WriteBits(block, position, 8, alphaEnds[0]);
			WriteBits(block, position, 8, alphaEnds[1]);
			for (int i = 0; i < 16; i++)
				WriteBits(block, position, i == 0 ? 1 : 2, static_cast<uint32_t>(colorIndex[i]));
			for (int i = 0; i < 16; i++)
				WriteBits(block, position, i == 0 ? 1 : 2, static_cast<uint32_t>(alphaIndex[i]));
		}

		CompressedImage Compress(const uint8_t* pixels, uint32_t width, uint32_t height, MaterialTextureUse use)
		{
			static std::once_flag s_Initialized;
			std::call_once(s_Initialized, [] { bc7enc_compress_block_init(); rgbcx::init(); });

			CompressedImage image;
			image.Format = GetFormat(use);
			image.Width = width;
			image.Height = height;
			const std::vector<std::vector<uint8_t>> levels = Texture2D::BuildMipLevels(width, height, pixels,
				Texture2D::CalculateMipCount(width, height), GetColorSpace(use) == TextureColorSpace::SRGB);
			uint32_t levelWidth = width, levelHeight = height;
			for (const std::vector<uint8_t>& level : levels)
			{
				image.Levels.push_back(CompressLevel(level, levelWidth, levelHeight, image.Format, use == MaterialTextureUse::Effect));
				levelWidth = std::max(levelWidth / 2, 1u);
				levelHeight = std::max(levelHeight / 2, 1u);
			}
			return image;
		}

		std::vector<uint8_t> Save(const CompressedImage& image)
		{
			std::vector<uint8_t> bytes;
			FileHeader header {};
			std::memcpy(header.Magic, c_Magic, sizeof(c_Magic));
			header.Version = c_FileVersion;
			header.Format = static_cast<uint32_t>(image.Format);
			header.Width = image.Width;
			header.Height = image.Height;
			header.LevelCount = static_cast<uint32_t>(image.Levels.size());
			const auto* headerBytes = reinterpret_cast<const uint8_t*>(&header);
			bytes.insert(bytes.end(), headerBytes, headerBytes + sizeof(header));
			for (const std::vector<uint8_t>& level : image.Levels)
			{
				const uint32_t size = static_cast<uint32_t>(level.size());
				const auto* sizeBytes = reinterpret_cast<const uint8_t*>(&size);
				bytes.insert(bytes.end(), sizeBytes, sizeBytes + sizeof(size));
				bytes.insert(bytes.end(), level.begin(), level.end());
			}
			return bytes;
		}

		std::optional<CompressedImage> Load(std::span<const uint8_t> bytes, std::string& reason)
		{
			size_t offset = 0;
			auto read = [&bytes, &offset](void* destination, size_t size)
			{
				if (bytes.size() - offset < size)
					return false;
				std::memcpy(destination, bytes.data() + offset, size);
				offset += size;
				return true;
			};
			FileHeader header {};
			if (!read(&header, sizeof(header)) || std::memcmp(header.Magic, c_Magic, sizeof(c_Magic)) != 0)
			{
				reason = "isn't an imported texture";
				return std::nullopt;
			}
			if (header.Version > c_FileVersion)
			{
				reason = "was made by a newer version of Bellows";
				return std::nullopt;
			}
			const bool knownFormat = header.Format == static_cast<uint32_t>(CompressedFormat::BC7)
				|| header.Format == static_cast<uint32_t>(CompressedFormat::BC7SRGB) || header.Format == static_cast<uint32_t>(CompressedFormat::BC5);
			if (header.Version == 0 || !knownFormat || header.Width == 0 || header.Height == 0 || header.Width > c_MaxSize || header.Height > c_MaxSize
				|| header.LevelCount == 0 || header.LevelCount > Texture2D::CalculateMipCount(header.Width, header.Height))
			{
				reason = "is damaged";
				return std::nullopt;
			}
			CompressedImage image;
			image.Format = static_cast<CompressedFormat>(header.Format);
			image.Width = header.Width;
			image.Height = header.Height;
			uint32_t width = header.Width, height = header.Height;
			for (uint32_t level = 0; level < header.LevelCount; level++)
			{
				uint32_t size = 0;
				if (!read(&size, sizeof(size)) || size != CompressedImage::GetLevelSize(width, height) || bytes.size() - offset < size)
				{
					reason = "is damaged";
					return std::nullopt;
				}
				image.Levels.emplace_back(bytes.begin() + static_cast<std::ptrdiff_t>(offset), bytes.begin() + static_cast<std::ptrdiff_t>(offset + size));
				offset += size;
				width = std::max(width / 2, 1u);
				height = std::max(height / 2, 1u);
			}
			if (offset != bytes.size())
			{
				reason = "is damaged";
				return std::nullopt;
			}
			return image;
		}

		bool IsCompressionAllowed(const std::filesystem::path& file)
		{
			const std::filesystem::path sidecar = AssetDatabase::GetSidecarPath(file);
			if (!FileSystem::Exists(sidecar))
				return true;
			const std::optional<std::string> text = FileSystem::ReadTextFile(sidecar);
			const Json json = text ? ParseJson(*text) : Json();
			if (!json.is_object() || !json.contains("Texture") || !json["Texture"].is_object())
				return true;
			std::string compression = "Auto";
			JsonRead(json["Texture"], "Compression", compression);
			return compression != "None";
		}

		bool SetCompressionAllowed(const std::filesystem::path& file, bool allowed)
		{
			return AssetDatabase::EditSidecar(file, [allowed](Json& json)
			{
				if (!json.contains("Texture") || !json["Texture"].is_object())
					json["Texture"] = Json::object();
				json["Texture"]["Compression"] = allowed ? "Auto" : "None";
			});
		}

		ImportedImage ImportImage(const void* data, size_t size, const std::filesystem::path& source, std::optional<uint32_t> index,
			MaterialTextureUse use, const std::string& debugName)
		{
			ImportedImage imported;
			if (!data || size == 0)
				return imported;
			const std::filesystem::path cachePath = index || IsCompressionAllowed(source) ? CachePath(source, index, use) : std::filesystem::path();
			// A packed game's imports are the ones its pack carries: one it lacks loads as the picture is.
			const bool import = !cachePath.empty() && !ImportCache::IsReadOnly(cachePath);
			if (!cachePath.empty() && FileSystem::Exists(cachePath))
			{
				std::string reason;
				if (std::optional<CompressedImage> cached = ReadCached(cachePath, use, reason))
				{
					imported.Compressed = std::move(cached);
					return imported;
				}
				BW_CORE_WARN("The imported copy of '{}' {}, so it's {}", debugName, reason, import ? "imported again" : "loaded as it is");
			}
			imported.Decoded = Texture2D::Decode(data, size, debugName);
			if (!import || !imported.Decoded || imported.Decoded->HighDynamicRange || !CanCompress(imported.Decoded->Width, imported.Decoded->Height))
				return imported;

			imported.Compressed = Compress(imported.Decoded->GetPixels8(), imported.Decoded->Width, imported.Decoded->Height, use);
			imported.Decoded.reset();
			const std::vector<uint8_t> bytes = Save(*imported.Compressed);
			ImportCache::Write(cachePath, bytes, debugName);
			return imported;
		}

		std::string GetCacheDetails(std::optional<uint32_t> index, MaterialTextureUse use)
		{
			std::string details = "use " + std::to_string(static_cast<int>(use));
			if (index)
				details += "|image " + std::to_string(*index);
			return details;
		}

		std::optional<CompressedImage> LoadCached(const std::filesystem::path& source, uint32_t index, MaterialTextureUse use)
		{
			std::string reason;
			return ReadCached(CachePath(source, index, use), use, reason);
		}

		Ref<Texture2D> CreateTexture(const ImportedImage& image, MaterialTextureUse use, const std::string& debugName)
		{
			if (image.Compressed)
				return Texture2D::CreateCompressed(*image.Compressed, debugName);
			if (image.Decoded)
				return Texture2D::CreateFromDecoded(*image.Decoded, GetColorSpace(use), debugName);
			return nullptr;
		}

		Ref<Texture2D> LoadMaterialTexture(const std::filesystem::path& file, MaterialTextureUse use)
		{
			const Buffer bytes = FileSystem::ReadBinaryFile(file);
			if (!bytes)
			{
				BW_CORE_ERROR("Failed to read texture '{}'", file.string());
				return nullptr;
			}
			const std::string name = file.filename().string();
			return CreateTexture(ImportImage(bytes.Data(), static_cast<size_t>(bytes.Size()), file, std::nullopt, use, name), use, name);
		}

	}

}
