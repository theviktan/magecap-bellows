#include "bwpch.h"
#include "Bellows/Asset/TextureImport.h"

#include "Bellows/Asset/AssetDatabase.h"
#include "Bellows/Core/FileSystem.h"
#include "Bellows/Core/JobSystem.h"
#include "Bellows/Core/Sha256.h"

#include <bc7enc.h>
#include <rgbcx.h>

#include <algorithm>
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

		std::filesystem::path& CacheDirectory()
		{
			static std::filesystem::path s_Directory;
			return s_Directory;
		}

		// Two loads of the same texture at once (two models naming one image) write its cache file once.
		std::mutex& CacheWriteMutex()
		{
			static std::mutex s_Mutex;
			return s_Mutex;
		}

		void EncodeBlock(const uint8_t* rgba, CompressedFormat format, uint8_t* out)
		{
			if (format == CompressedFormat::BC5)
			{
				rgbcx::encode_bc5(out, rgba, 0, 1, 4);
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
		std::vector<uint8_t> CompressLevel(const std::vector<uint8_t>& pixels, uint32_t width, uint32_t height, CompressedFormat format)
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
						EncodeBlock(block, format, &out[(by * blocksWide + bx) * CompressedImage::c_BlockBytes]);
					}
				}
			});
			return out;
		}

		// The cache file for an import: named by what it was made from, so a changed file (or a new
		// Bellows that imports differently) makes a new one.
		std::filesystem::path CachePath(const std::filesystem::path& source, std::optional<uint32_t> index, MaterialTextureUse use)
		{
			std::error_code error;
			const uint64_t size = std::filesystem::file_size(source, error);
			const auto written = std::filesystem::last_write_time(source, error).time_since_epoch().count();
			std::string key = "texture|" + std::to_string(TextureImport::c_Version) + "|" + std::to_string(static_cast<int>(use)) + "|"
				+ std::filesystem::absolute(source, error).generic_string() + "|" + std::to_string(size) + "|" + std::to_string(written);
			if (index)
				key += "|image " + std::to_string(*index);
			const std::string hash = Sha256::Hex(key);
			return CacheDirectory() / hash.substr(0, 2) / (hash.substr(2, 30) + ".btex");
		}

	}

	namespace TextureImport {

		TextureColorSpace GetColorSpace(MaterialTextureUse use)
		{
			return use == MaterialTextureUse::Color ? TextureColorSpace::SRGB : TextureColorSpace::Linear;
		}

		CompressedFormat GetFormat(MaterialTextureUse use)
		{
			switch (use)
			{
				case MaterialTextureUse::Color:		return CompressedFormat::BC7SRGB;
				case MaterialTextureUse::Normal:	return CompressedFormat::BC5;
				default:							return CompressedFormat::BC7;
			}
		}

		bool CanCompress(uint32_t width, uint32_t height)
		{
			return width >= 4 && height >= 4 && width % 4 == 0 && height % 4 == 0 && width <= c_MaxSize && height <= c_MaxSize;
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
				Texture2D::CalculateMipCount(width, height), use == MaterialTextureUse::Color);
			uint32_t levelWidth = width, levelHeight = height;
			for (const std::vector<uint8_t>& level : levels)
			{
				image.Levels.push_back(CompressLevel(level, levelWidth, levelHeight, image.Format));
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

		void SetCacheDirectory(const std::filesystem::path& directory)
		{
			CacheDirectory() = directory;
		}

		const std::filesystem::path& GetCacheDirectory()
		{
			return CacheDirectory();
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
			const bool import = !CacheDirectory().empty() && FileSystem::Exists(source) && (index || IsCompressionAllowed(source));
			const std::filesystem::path cachePath = import ? CachePath(source, index, use) : std::filesystem::path();
			if (import && FileSystem::Exists(cachePath))
			{
				const Buffer bytes = FileSystem::ReadBinaryFile(cachePath);
				std::string reason;
				std::optional<CompressedImage> cached = Load(std::span<const uint8_t>(bytes.Data(), static_cast<size_t>(bytes.Size())), reason);
				if (cached && cached->Format == GetFormat(use))
				{
					imported.Compressed = std::move(cached);
					return imported;
				}
				BW_CORE_WARN("The imported copy of '{}' {}, so it's imported again", debugName, reason.empty() ? "is for another use" : reason);
			}
			imported.Decoded = Texture2D::Decode(data, size, debugName);
			if (!import || !imported.Decoded || imported.Decoded->HighDynamicRange || !CanCompress(imported.Decoded->Width, imported.Decoded->Height))
				return imported;

			imported.Compressed = Compress(imported.Decoded->GetPixels8(), imported.Decoded->Width, imported.Decoded->Height, use);
			imported.Decoded.reset();
			const std::vector<uint8_t> bytes = Save(*imported.Compressed);
			std::lock_guard lock(CacheWriteMutex());
			if (!FileSystem::WriteBinaryFile(cachePath, bytes.data(), bytes.size()))
				BW_CORE_WARN("The imported copy of '{}' couldn't be kept in '{}'; it's imported again next time", debugName, cachePath.parent_path().string());
			return imported;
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
