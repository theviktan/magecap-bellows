#include "bwpch.h"
#include "Bellows/Renderer/TerrainRenderData.h"

#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Core/FileSystem.h"
#include "Bellows/Core/JobSystem.h"
#include "Bellows/Renderer/Material.h"
#include "Bellows/Renderer/Mesh.h"
#include "Bellows/Renderer/Renderer.h"
#include "Bellows/Renderer/Texture.h"
#include "Bellows/Scene/Components.h"
#include "Bellows/Scene/TerrainData.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <optional>

namespace Bellows {

	namespace {

		// One layer's image, resampled to the arrays' square size, as 8-bit RGBA levels down to 1x1.
		using MipChain = std::vector<std::vector<uint8_t>>;

		float ToLinear(uint8_t value) { return std::pow(static_cast<float>(value) / 255.0f, 2.2f); }
		uint8_t FromLinear(float value) { return static_cast<uint8_t>(std::lround(std::pow(std::clamp(value, 0.0f, 1.0f), 1.0f / 2.2f) * 255.0f)); }

		// Bilinear resampling of 'pixels' (width x height) to size x size, wrapping at the edges, as the
		// layer tiles across the terrain.
		std::vector<uint8_t> Resample(const uint8_t* pixels, uint32_t width, uint32_t height, uint32_t size)
		{
			std::vector<uint8_t> result(static_cast<size_t>(size) * size * 4);
			for (uint32_t y = 0; y < size; y++)
			{
				const float sy = (static_cast<float>(y) + 0.5f) * static_cast<float>(height) / static_cast<float>(size) - 0.5f;
				const int y0 = static_cast<int>(std::floor(sy));
				const float fy = sy - static_cast<float>(y0);
				for (uint32_t x = 0; x < size; x++)
				{
					const float sx = (static_cast<float>(x) + 0.5f) * static_cast<float>(width) / static_cast<float>(size) - 0.5f;
					const int x0 = static_cast<int>(std::floor(sx));
					const float fx = sx - static_cast<float>(x0);
					auto at = [&](int px, int py, int channel)
					{
						px = ((px % static_cast<int>(width)) + static_cast<int>(width)) % static_cast<int>(width);
						py = ((py % static_cast<int>(height)) + static_cast<int>(height)) % static_cast<int>(height);
						return static_cast<float>(pixels[(static_cast<size_t>(py) * width + px) * 4 + channel]);
					};
					for (int channel = 0; channel < 4; channel++)
					{
						const float top = at(x0, y0, channel) * (1.0f - fx) + at(x0 + 1, y0, channel) * fx;
						const float bottom = at(x0, y0 + 1, channel) * (1.0f - fx) + at(x0 + 1, y0 + 1, channel) * fx;
						result[(static_cast<size_t>(y) * size + x) * 4 + channel] = static_cast<uint8_t>(std::lround(top * (1.0f - fy) + bottom * fy));
					}
				}
			}
			return result;
		}

		// Halves a square level by averaging 2x2 blocks; color in linear light for sRGB images.
		std::vector<uint8_t> Halve(const std::vector<uint8_t>& level, uint32_t size, bool srgb)
		{
			const uint32_t half = std::max(size / 2, 1u);
			std::vector<uint8_t> result(static_cast<size_t>(half) * half * 4);
			for (uint32_t y = 0; y < half; y++)
			{
				for (uint32_t x = 0; x < half; x++)
				{
					for (int channel = 0; channel < 4; channel++)
					{
						float sum = 0.0f;
						for (uint32_t dy = 0; dy < 2; dy++)
						{
							for (uint32_t dx = 0; dx < 2; dx++)
							{
								const uint32_t sx = std::min(x * 2 + dx, size - 1), sy = std::min(y * 2 + dy, size - 1);
								const uint8_t value = level[(static_cast<size_t>(sy) * size + sx) * 4 + channel];
								sum += srgb && channel < 3 ? ToLinear(value) : static_cast<float>(value);
							}
						}
						sum *= 0.25f;
						result[(static_cast<size_t>(y) * half + x) * 4 + channel] = srgb && channel < 3 ? FromLinear(sum) : static_cast<uint8_t>(std::lround(sum));
					}
				}
			}
			return result;
		}

		MipChain BuildMips(std::vector<uint8_t> top, uint32_t size, bool srgb)
		{
			MipChain chain;
			chain.push_back(std::move(top));
			for (uint32_t levelSize = size; levelSize > 1; levelSize /= 2)
				chain.push_back(Halve(chain.back(), levelSize, srgb));
			return chain;
		}

		// A layer's image file decoded and resampled, or nothing (logged) when it can't be read.
		std::optional<MipChain> LoadLayerImage(const std::string& assetPath, uint32_t size, bool srgb)
		{
			if (assetPath.empty())
				return std::nullopt;
			const Buffer file = FileSystem::ReadBinaryFile(AssetManager::GetAbsolutePath(assetPath));
			if (!file)
			{
				BW_CORE_ERROR("Terrain layer image '{}' could not be read", assetPath);
				return std::nullopt;
			}
			const std::optional<DecodedImage> image = Texture2D::Decode(file.Data(), file.Size(), assetPath);
			if (!image || !image->GetPixels8())
			{
				BW_CORE_ERROR("Terrain layer image '{}' is not an 8-bit image Bellows can read", assetPath);
				return std::nullopt;
			}
			return BuildMips(Resample(image->GetPixels8(), image->Width, image->Height, size), size, srgb);
		}

		nvrhi::TextureHandle CreateLayerArray(const std::vector<MipChain>& layers, bool srgb, const char* name)
		{
			const uint32_t size = TerrainRenderData::c_LayerTextureSize;
			nvrhi::TextureDesc desc;
			desc.dimension = nvrhi::TextureDimension::Texture2DArray;
			desc.width = size;
			desc.height = size;
			desc.arraySize = static_cast<uint32_t>(layers.size());
			desc.mipLevels = static_cast<uint32_t>(layers.front().size());
			desc.format = srgb ? nvrhi::Format::SRGBA8_UNORM : nvrhi::Format::RGBA8_UNORM;
			desc.debugName = name;
			desc.initialState = nvrhi::ResourceStates::ShaderResource;
			desc.keepInitialState = true;
			nvrhi::TextureHandle texture = Renderer::GetDevice()->createTexture(desc);
			if (!texture)
				return nullptr;
			Renderer::ExecuteImmediate([&](nvrhi::ICommandList* commandList)
			{
				for (uint32_t slice = 0; slice < layers.size(); slice++)
				{
					uint32_t levelSize = size;
					for (uint32_t mip = 0; mip < layers[slice].size(); mip++)
					{
						commandList->writeTexture(texture, slice, mip, layers[slice][mip].data(), static_cast<size_t>(levelSize) * 4);
						levelSize = std::max(levelSize / 2, 1u);
					}
				}
			});
			return texture;
		}

		// A layer without an image of its own: one color all over (white albedo, a flat normal map).
		MipChain SolidLayer(uint8_t r, uint8_t g, uint8_t b)
		{
			MipChain chain;
			for (uint32_t size = TerrainRenderData::c_LayerTextureSize; ; size /= 2)
			{
				std::vector<uint8_t> level(static_cast<size_t>(size) * size * 4);
				for (size_t i = 0; i < level.size(); i += 4)
				{
					level[i] = r;
					level[i + 1] = g;
					level[i + 2] = b;
					level[i + 3] = 255;
				}
				chain.push_back(std::move(level));
				if (size == 1)
					break;
			}
			return chain;
		}

	}

	TerrainRenderData::TerrainRenderData()
		: m_BaseMaterial(CreateRef<Material>("Terrain"))
	{
	}

	TerrainRenderData::~TerrainRenderData() = default;

	void TerrainRenderData::Update(const TerrainData& data, const TerrainComponent& terrain)
	{
		const uint32_t resolution = data.GetResolution();
		const bool rebuildAll = m_BuiltFrom != &data || m_BuiltResolution != resolution || m_BuiltSize != terrain.Size;
		if (rebuildAll)
		{
			m_ChunksPerSide = (resolution + c_ChunkCells - 1) / c_ChunkCells;
			m_Chunks.assign(static_cast<size_t>(m_ChunksPerSide) * m_ChunksPerSide, Chunk {});
			m_BuiltFrom = &data;
			m_BuiltResolution = resolution;
			m_BuiltSize = terrain.Size;
			m_Weights[0] = nullptr;
			m_Weights[1] = nullptr;
			m_BindingSet = nullptr;
		}

		const TerrainRegion changes = rebuildAll ? TerrainRegion { 0, 0, static_cast<int>(resolution), static_cast<int>(resolution) }
			: data.GetChangesSince(m_BuiltVersion);
		m_BuiltVersion = data.GetVersion();
		if (!changes.IsEmpty())
		{
			// A sample's normal reads its neighbors, so a change reaches one sample further; a chunk owns
			// the cells from its first sample to its last.
			const int lastCell = static_cast<int>(resolution) - 1;
			const int firstX = std::clamp(changes.MinX - 2, 0, lastCell) / static_cast<int>(c_ChunkCells);
			const int firstZ = std::clamp(changes.MinZ - 2, 0, lastCell) / static_cast<int>(c_ChunkCells);
			const int lastX = std::clamp(changes.MaxX + 1, 0, lastCell) / static_cast<int>(c_ChunkCells);
			const int lastZ = std::clamp(changes.MaxZ + 1, 0, lastCell) / static_cast<int>(c_ChunkCells);
			for (int z = firstZ; z <= lastZ; z++)
				for (int x = firstX; x <= lastX; x++)
					BuildChunk(data, static_cast<uint32_t>(x), static_cast<uint32_t>(z), terrain.Size);
			UploadWeights(data);
			m_HasHoles = data.HasHoles();
		}

		UpdateLayers(terrain);
		UpdateConstants(data, terrain);

		if (!m_BindingSet)
		{
			nvrhi::BindingSetDesc desc;
			desc.addItem(nvrhi::BindingSetItem::ConstantBuffer(0, m_Constants));
			desc.addItem(nvrhi::BindingSetItem::Texture_SRV(1, m_Weights[0]));
			desc.addItem(nvrhi::BindingSetItem::Texture_SRV(2, m_Weights[1]));
			desc.addItem(nvrhi::BindingSetItem::Texture_SRV(3, m_LayerAlbedo));
			desc.addItem(nvrhi::BindingSetItem::Texture_SRV(4, m_LayerNormal));
			desc.addItem(nvrhi::BindingSetItem::Sampler(5, Renderer::GetMaterialSampler(TextureFilter::Linear, TextureWrap::Repeat, TextureWrap::Repeat)));
			desc.addItem(nvrhi::BindingSetItem::Sampler(6, Renderer::GetLinearClampSampler()));
			m_BindingSet = Renderer::GetDevice()->createBindingSet(desc, Renderer::GetTerrainBindingLayout());
		}
	}

	void TerrainRenderData::BuildChunk(const TerrainData& data, uint32_t chunkX, uint32_t chunkZ, float size)
	{
		const uint32_t resolution = data.GetResolution();
		const uint32_t firstX = chunkX * c_ChunkCells, firstZ = chunkZ * c_ChunkCells;
		const uint32_t cellsX = std::min(c_ChunkCells, resolution - firstX), cellsZ = std::min(c_ChunkCells, resolution - firstZ);
		const float cellSize = size / static_cast<float>(resolution);
		const float half = size * 0.5f;

		std::vector<Vertex> vertices;
		vertices.reserve(static_cast<size_t>(cellsX + 1) * (cellsZ + 1));
		for (uint32_t z = 0; z <= cellsZ; z++)
		{
			for (uint32_t x = 0; x <= cellsX; x++)
			{
				const uint32_t sx = firstX + x, sz = firstZ + z;
				Vertex vertex;
				vertex.Position = { static_cast<float>(sx) * cellSize - half, data.GetHeight(sx, sz), static_cast<float>(sz) * cellSize - half };
				vertex.Normal = glm::normalize(data.SampleNormal(sx, sz, cellSize));
				vertex.TexCoord = { static_cast<float>(sx) / static_cast<float>(resolution), static_cast<float>(sz) / static_cast<float>(resolution) };
				vertices.push_back(vertex);
			}
		}

		// Two counter-clockwise triangles per cell, split along the same diagonal as TerrainData::SampleHeight
		// and the physics height field, so what is drawn is what is walked on.
		std::vector<uint32_t> indices;
		indices.reserve(static_cast<size_t>(cellsX) * cellsZ * 6);
		const uint32_t stride = cellsX + 1;
		for (uint32_t z = 0; z < cellsZ; z++)
		{
			for (uint32_t x = 0; x < cellsX; x++)
			{
				if (data.IsHole(firstX + x, firstZ + z))
					continue;
				const uint32_t a = z * stride + x;
				const uint32_t b = a + stride;
				indices.insert(indices.end(), { a, b, b + 1, a, b + 1, a + 1 });
			}
		}

		Chunk& chunk = m_Chunks[static_cast<size_t>(chunkZ) * m_ChunksPerSide + chunkX];
		if (indices.empty())
		{
			chunk = {};
			return;
		}
		chunk.ChunkMesh = CreateRef<Mesh>("TerrainChunk", std::move(vertices), std::move(indices), std::vector<Submesh> {},
			std::vector<Ref<Material>> { m_BaseMaterial });
		chunk.Bounds = chunk.ChunkMesh->GetBoundingBox();

		// The low surface: each low cell's lowest and highest ground, then each corner at the lowest of
		// the low cells around it (within this chunk), so the surface stays at or below the ground.
		const uint32_t lowX = (cellsX + c_LowCells - 1) / c_LowCells, lowZ = (cellsZ + c_LowCells - 1) / c_LowCells;
		std::vector<float> cellBottoms(static_cast<size_t>(lowX) * lowZ);
		chunk.LowCellTops.assign(static_cast<size_t>(lowX) * lowZ, 0.0f);
		chunk.LowCellsX = lowX;
		for (uint32_t cz = 0; cz < lowZ; cz++)
		{
			for (uint32_t cx = 0; cx < lowX; cx++)
			{
				float bottom = std::numeric_limits<float>::max();
				float top = std::numeric_limits<float>::lowest();
				for (uint32_t z = cz * c_LowCells; z <= std::min((cz + 1) * c_LowCells, cellsZ); z++)
				{
					for (uint32_t x = cx * c_LowCells; x <= std::min((cx + 1) * c_LowCells, cellsX); x++)
					{
						const float height = data.GetHeight(firstX + x, firstZ + z);
						bottom = std::min(bottom, height);
						top = std::max(top, height);
					}
				}
				cellBottoms[static_cast<size_t>(cz) * lowX + cx] = bottom;
				chunk.LowCellTops[static_cast<size_t>(cz) * lowX + cx] = top;
			}
		}
		chunk.LowVertices.clear();
		chunk.LowIndices.clear();
		for (uint32_t z = 0; z <= lowZ; z++)
		{
			for (uint32_t x = 0; x <= lowX; x++)
			{
				float lowest = std::numeric_limits<float>::max();
				for (uint32_t cz = (z > 0 ? z - 1 : 0); cz <= std::min(z, lowZ - 1); cz++)
				{
					for (uint32_t cx = (x > 0 ? x - 1 : 0); cx <= std::min(x, lowX - 1); cx++)
						lowest = std::min(lowest, cellBottoms[static_cast<size_t>(cz) * lowX + cx]);
				}
				const uint32_t sx = firstX + std::min(x * c_LowCells, cellsX), sz = firstZ + std::min(z * c_LowCells, cellsZ);
				Vertex vertex;
				vertex.Position = { static_cast<float>(sx) * cellSize - half, lowest, static_cast<float>(sz) * cellSize - half };
				chunk.LowVertices.push_back(vertex);
			}
		}
		const uint32_t lowStride = lowX + 1;
		for (uint32_t z = 0; z < lowZ; z++)
		{
			for (uint32_t x = 0; x < lowX; x++)
			{
				const uint32_t a = z * lowStride + x;
				const uint32_t b = a + lowStride;
				chunk.LowIndices.insert(chunk.LowIndices.end(), { a, b, b + 1, a, b + 1, a + 1 });
			}
		}
	}

	float TerrainRenderData::NearPlaneReach(float nearClip, const glm::mat4& projection)
	{
		const float tanHalfX = projection[0][0] != 0.0f ? 1.0f / projection[0][0] : 0.0f;
		const float tanHalfY = projection[1][1] != 0.0f ? 1.0f / projection[1][1] : 0.0f;
		return nearClip * std::sqrt(1.0f + tanHalfX * tanHalfX + tanHalfY * tanHalfY);
	}

	bool TerrainRenderData::CanHideWithLowSurfaces(const glm::vec3& localEye, float clearance) const
	{
		if (m_HasHoles || m_BuiltResolution == 0 || m_BuiltSize <= 0.0f || !(clearance >= 0.0f))
			return false;
		const float cellSize = m_BuiltSize / static_cast<float>(m_BuiltResolution);
		const float half = m_BuiltSize * 0.5f;
		const float cellX = (localEye.x + half) / cellSize;
		const float cellZ = (localEye.z + half) / cellSize;
		if (!(cellX >= 0.0f && cellZ >= 0.0f && cellX <= static_cast<float>(m_BuiltResolution) && cellZ <= static_cast<float>(m_BuiltResolution)))
			return false;
		// Every low cell the near plane reaches over, and at least those next to the eye's: the ground
		// there must be lower than the camera by more than the plane reaches (its corners, 'clearance'),
		// or the GPU could cut away ground a sight line goes down through.
		const float reachCells = std::max(clearance / cellSize, static_cast<float>(c_LowCells));
		const int lastLowCell = (static_cast<int>(m_BuiltResolution) - 1) / static_cast<int>(c_LowCells);
		const auto lowRange = [&](float center, int& first, int& last)
		{
			first = std::clamp(static_cast<int>(std::floor((center - reachCells) / static_cast<float>(c_LowCells))), 0, lastLowCell);
			last = std::clamp(static_cast<int>(std::floor((center + reachCells) / static_cast<float>(c_LowCells))), 0, lastLowCell);
		};
		int firstX = 0, lastX = 0, firstZ = 0, lastZ = 0;
		lowRange(cellX, firstX, lastX);
		lowRange(cellZ, firstZ, lastZ);
		// A near plane wider than a few hundred low cells (a tiny terrain under a far near plane): the
		// ground is too close to tell, so the full ground draws.
		constexpr int c_MaxLowCellsChecked = 64 * 64;
		if ((lastX - firstX + 1) * (lastZ - firstZ + 1) > c_MaxLowCellsChecked)
			return false;
		float top = std::numeric_limits<float>::lowest();
		for (int lowZ = firstZ; lowZ <= lastZ; lowZ++)
		{
			for (int lowX = firstX; lowX <= lastX; lowX++)
			{
				const int groundX = lowX * static_cast<int>(c_LowCells);
				const int groundZ = lowZ * static_cast<int>(c_LowCells);
				const Chunk& chunk = m_Chunks[static_cast<size_t>(groundZ / static_cast<int>(c_ChunkCells)) * m_ChunksPerSide + groundX / static_cast<int>(c_ChunkCells)];
				if (chunk.LowCellTops.empty())
					return false;
				const size_t lowCell = static_cast<size_t>((groundZ % c_ChunkCells) / c_LowCells) * chunk.LowCellsX + (groundX % c_ChunkCells) / c_LowCells;
				top = std::max(top, chunk.LowCellTops[lowCell]);
			}
		}
		return localEye.y > top + clearance;
	}

	void TerrainRenderData::UploadWeights(const TerrainData& data)
	{
		const uint32_t samples = data.GetSampleCount();
		if (!m_Weights[0])
		{
			for (int map = 0; map < 2; map++)
			{
				nvrhi::TextureDesc desc;
				desc.width = samples;
				desc.height = samples;
				desc.format = nvrhi::Format::RGBA8_UNORM;
				desc.debugName = map == 0 ? "TerrainWeights0" : "TerrainWeights1";
				desc.initialState = nvrhi::ResourceStates::ShaderResource;
				desc.keepInitialState = true;
				m_Weights[map] = Renderer::GetDevice()->createTexture(desc);
			}
			m_BindingSet = nullptr;
		}

		// The data keeps eight weights per sample; each map takes four.
		const std::vector<uint8_t>& weights = data.GetWeights();
		const size_t count = static_cast<size_t>(samples) * samples;
		std::array<std::vector<uint8_t>, 2> maps { std::vector<uint8_t>(count * 4), std::vector<uint8_t>(count * 4) };
		for (size_t i = 0; i < count; i++)
		{
			std::copy_n(&weights[i * TerrainData::c_MaxLayers], 4, &maps[0][i * 4]);
			std::copy_n(&weights[i * TerrainData::c_MaxLayers + 4], 4, &maps[1][i * 4]);
		}
		Renderer::ExecuteImmediate([&](nvrhi::ICommandList* commandList)
		{
			for (int map = 0; map < 2; map++)
				commandList->writeTexture(m_Weights[map], 0, 0, maps[map].data(), static_cast<size_t>(samples) * 4);
		});
	}

	void TerrainRenderData::UpdateLayers(const TerrainComponent& terrain)
	{
		const size_t layerCount = std::clamp<size_t>(terrain.Layers.size(), 1, TerrainComponent::MaxLayers);
		std::string key = std::to_string(layerCount);
		for (size_t i = 0; i < std::min(terrain.Layers.size(), layerCount); i++)
			key += "|" + terrain.Layers[i].AlbedoPath + "|" + terrain.Layers[i].NormalPath;
		if (m_LayerAlbedo && key == m_LayerKey)
			return;

		// Decoding, resampling and shrinking each image is the slow part: every image on its own thread.
		std::vector<std::optional<MipChain>> images(layerCount * 2);
		JobSystem::ParallelFor(images.size(), 1, [&](size_t begin, size_t end)
		{
			for (size_t i = begin; i < end; i++)
			{
				const size_t layer = i / 2;
				if (layer < terrain.Layers.size())
					images[i] = LoadLayerImage(i % 2 == 0 ? terrain.Layers[layer].AlbedoPath : terrain.Layers[layer].NormalPath, c_LayerTextureSize, i % 2 == 0);
			}
		});
		std::vector<MipChain> albedo, normal;
		m_AlbedoBits = 0;
		m_NormalBits = 0;
		for (size_t i = 0; i < layerCount; i++)
		{
			std::optional<MipChain>& albedoImage = images[i * 2];
			std::optional<MipChain>& normalImage = images[i * 2 + 1];
			if (albedoImage)
				m_AlbedoBits |= 1u << i;
			if (normalImage)
				m_NormalBits |= 1u << i;
			albedo.push_back(albedoImage ? std::move(*albedoImage) : SolidLayer(255, 255, 255));
			normal.push_back(normalImage ? std::move(*normalImage) : SolidLayer(128, 128, 255));
		}
		m_LayerAlbedo = CreateLayerArray(albedo, true, "TerrainLayerAlbedo");
		m_LayerNormal = CreateLayerArray(normal, false, "TerrainLayerNormal");
		m_LayerKey = std::move(key);
		m_BindingSet = nullptr;
		m_ConstantsUploaded = false;
	}

	void TerrainRenderData::UpdateConstants(const TerrainData& data, const TerrainComponent& terrain)
	{
		ShaderInterop::TerrainShaderData constants {};
		const uint32_t layerCount = static_cast<uint32_t>(std::clamp<size_t>(terrain.Layers.size(), 1, TerrainComponent::MaxLayers));
		for (uint32_t i = 0; i < layerCount && i < terrain.Layers.size(); i++)
		{
			const TerrainLayer& layer = terrain.Layers[i];
			const float repeats = terrain.Size / std::max(layer.TileSize, 0.01f);
			constants.Layers[i].TintRepeats = glm::vec4(glm::clamp(layer.Tint, 0.0f, 1.0f), repeats);
			constants.Layers[i].Params = glm::vec4(std::clamp(layer.Roughness, 0.0f, 1.0f), std::clamp(layer.Metallic, 0.0f, 1.0f),
				std::clamp(layer.NormalStrength, 0.0f, 4.0f), 0.0f);
		}
		if (terrain.Layers.empty())
			constants.Layers[0] = { glm::vec4(1.0f, 1.0f, 1.0f, 1.0f), glm::vec4(0.9f, 0.0f, 1.0f, 0.0f) };
		constants.Info = glm::uvec4(layerCount, m_AlbedoBits, m_NormalBits, 0u);
		// Vertex coordinate u = x / resolution lands on sample x, whose texel's center is (x + 0.5) / samples.
		const float samples = static_cast<float>(data.GetSampleCount());
		constants.WeightUV = glm::vec4(glm::vec2(static_cast<float>(data.GetResolution()) / samples), glm::vec2(0.5f / samples));

		if (!m_Constants)
		{
			m_Constants = Renderer::GetDevice()->createBuffer(nvrhi::BufferDesc()
				.setByteSize(sizeof(ShaderInterop::TerrainShaderData))
				.setIsConstantBuffer(true)
				.setInitialState(nvrhi::ResourceStates::ConstantBuffer)
				.setKeepInitialState(true)
				.setDebugName("TerrainConstants"));
			m_BindingSet = nullptr;
			m_ConstantsUploaded = false;
		}
		if (m_ConstantsUploaded && std::memcmp(&constants, &m_UploadedConstants, sizeof(constants)) == 0)
			return;
		Renderer::ExecuteImmediate([&](nvrhi::ICommandList* commandList)
		{
			commandList->writeBuffer(m_Constants, &constants, sizeof(constants));
		});
		m_UploadedConstants = constants;
		m_ConstantsUploaded = true;
	}

}
