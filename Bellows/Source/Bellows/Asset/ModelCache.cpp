#include "bwpch.h"
#include "Bellows/Asset/ModelCache.h"

#include "Bellows/Asset/TextureImport.h"
#include "Bellows/Renderer/Renderer.h"
#include "Bellows/Serialization/BinaryStream.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <utility>

namespace Bellows {

	namespace {

		constexpr char c_Magic[4] = { 'B', 'M', 'D', 'L' };
		constexpr uint32_t c_FileVersion = 1;

		// Past what the importer makes (MeshImporter's own limits), so only damage reaches them.
		constexpr size_t c_MaxVertices = size_t(1) << 25;
		constexpr size_t c_MaxIndices = size_t(1) << 28;		// The model's own, and its LODs'
		constexpr size_t c_MaxSubmeshes = size_t(1) << 16;
		constexpr size_t c_MaxMaterials = size_t(1) << 16;
		constexpr size_t c_MaxLods = 16;
		constexpr size_t c_MaxTracks = Skeleton::MaxJoints * 3;
		constexpr size_t c_MaxKeys = size_t(1) << 24;
		constexpr size_t c_MaxMessages = 1024;
		constexpr size_t c_MaxName = 4096;
		constexpr size_t c_MaxMessage = 64 * 1024;

		void SetTexture(Material& material, MaterialTexture texture, Ref<Texture2D> map)
		{
			switch (texture)
			{
				case MaterialTexture::Albedo:				material.SetAlbedoMap(std::move(map)); break;
				case MaterialTexture::MetallicRoughness:	material.SetMetallicRoughnessMap(std::move(map)); break;
				case MaterialTexture::Normal:				material.SetNormalMap(std::move(map)); break;
				case MaterialTexture::Occlusion:			material.SetOcclusionMap(std::move(map)); break;
				case MaterialTexture::Emissive:				material.SetEmissiveMap(std::move(map)); break;
				default:									break;
			}
		}

		bool IsFinite(const glm::vec4& value)
		{
			return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z) && std::isfinite(value.w);
		}

		// The triangles of [first, first + count) name only the submesh's own vertices.
		bool IndicesFit(const std::vector<uint32_t>& indices, uint32_t first, uint32_t count, uint32_t vertexCount)
		{
			if (static_cast<size_t>(first) + count > indices.size() || count % 3 != 0)
				return false;
			for (uint32_t i = first; i < first + count; i++)
			{
				if (indices[i] >= vertexCount)
					return false;
			}
			return true;
		}

		bool ReadSubmesh(BinaryReader& reader, Submesh& submesh)
		{
			uint8_t skinned = 0;
			reader.Read(submesh.BaseVertex);
			reader.Read(submesh.BaseIndex);
			reader.Read(submesh.IndexCount);
			reader.Read(submesh.VertexCount);
			reader.Read(submesh.MaterialIndex);
			reader.Read(submesh.Transform);
			reader.Read(submesh.BoundingBox.Min);
			reader.Read(submesh.BoundingBox.Max);
			reader.ReadString(submesh.Name, c_MaxName);
			reader.Read(skinned);
			submesh.Skinned = skinned != 0;
			return reader.ReadArray(submesh.Lods, c_MaxLods) && skinned <= 1;
		}

		bool ReadMaterial(BinaryReader& reader, ModelCache::CachedMaterial& material)
		{
			reader.ReadString(material.Name, c_MaxName);
			MaterialProperties& properties = material.Properties;
			uint8_t mode = 0, filter = 0, wrapU = 0, wrapV = 0, doubleSided = 0, unlit = 0;
			reader.Read(properties.AlbedoColor);
			reader.Read(properties.Metallic);
			reader.Read(properties.Roughness);
			reader.Read(properties.EmissiveColor);
			reader.Read(properties.EmissiveIntensity);
			reader.Read(properties.NormalStrength);
			reader.Read(properties.AlphaCutoff);
			reader.Read(properties.UVTiling);
			reader.Read(properties.UVOffset);
			reader.Read(mode);
			reader.Read(doubleSided);
			reader.Read(filter);
			reader.Read(wrapU);
			reader.Read(wrapV);
			reader.Read(unlit);
			reader.Read(properties.UVMaps);
			if (mode > static_cast<uint8_t>(AlphaMode::Blend) || filter > static_cast<uint8_t>(TextureFilter::Nearest)
				|| wrapU > static_cast<uint8_t>(TextureWrap::Mirror) || wrapV > static_cast<uint8_t>(TextureWrap::Mirror) || doubleSided > 1 || unlit > 1)
				return false;
			properties.Mode = static_cast<AlphaMode>(mode);
			properties.Filter = static_cast<TextureFilter>(filter);
			properties.WrapU = static_cast<TextureWrap>(wrapU);
			properties.WrapV = static_cast<TextureWrap>(wrapV);
			properties.DoubleSided = doubleSided != 0;
			properties.Unlit = unlit != 0;
			for (uint8_t map : properties.UVMaps)
			{
				if (map >= Mesh::MaxUVMaps)
					return false;
			}
			for (ModelCache::TextureSource& texture : material.Textures)
			{
				reader.Read(texture.Image);
				reader.ReadString(texture.Name, c_MaxName);
				if (texture.Image < -1)
					return false;
			}
			return reader.IsGood();
		}

		bool ReadClip(BinaryReader& reader, ModelCache::CachedClip& clip, size_t jointCount)
		{
			uint8_t loop = 0;
			uint32_t trackCount = 0;
			reader.ReadString(clip.Name, c_MaxName);
			reader.Read(loop);
			if (loop > 2 || !reader.ReadCount(trackCount, c_MaxTracks))
				return false;
			clip.Loop = loop == 0 ? std::nullopt : std::optional<bool>(loop == 2);
			clip.Tracks.resize(trackCount);
			for (AnimationTrack& track : clip.Tracks)
			{
				uint8_t path = 0, interpolation = 0;
				reader.Read(track.Joint);
				reader.Read(path);
				reader.Read(interpolation);
				reader.ReadArray(track.Times, c_MaxKeys);
				reader.ReadArray(track.Values, c_MaxKeys * 3);
				if (!reader.IsGood() || track.Joint >= jointCount || path > static_cast<uint8_t>(AnimationPath::Scale)
					|| interpolation > static_cast<uint8_t>(AnimationInterpolation::CubicSpline) || track.Times.empty())
					return false;
				track.Path = static_cast<AnimationPath>(path);
				track.Interpolation = static_cast<AnimationInterpolation>(interpolation);
				const size_t valuesPerKey = track.Interpolation == AnimationInterpolation::CubicSpline ? 3 : 1;
				if (track.Values.size() != track.Times.size() * valuesPerKey)
					return false;
				// As the importer leaves them: times in order, every number finite.
				for (size_t i = 0; i < track.Times.size(); i++)
				{
					if (!std::isfinite(track.Times[i]) || (i > 0 && track.Times[i] < track.Times[i - 1]))
						return false;
				}
				for (const glm::vec4& value : track.Values)
				{
					if (!IsFinite(value))
						return false;
				}
			}
			return true;
		}

		bool ReadSkin(BinaryReader& reader, ModelCache::CachedSkin& skin, size_t vertexCount)
		{
			uint32_t jointCount = 0, clipCount = 0;
			if (!reader.ReadCount(jointCount, Skeleton::MaxJoints) || jointCount == 0)
				return false;
			skin.Joints.resize(jointCount);
			for (size_t i = 0; i < skin.Joints.size(); i++)
			{
				Joint& joint = skin.Joints[i];
				reader.ReadString(joint.Name, c_MaxName);
				reader.Read(joint.Parent);
				reader.Read(joint.Rest);
				reader.Read(joint.InverseBind);
				reader.Read(joint.ParentTransform);
				// Parents come first, as Skeleton requires.
				if (!reader.IsGood() || joint.Parent < -1 || joint.Parent >= static_cast<int32_t>(i))
					return false;
			}
			if (!reader.ReadArray(skin.Vertices, c_MaxVertices) || skin.Vertices.size() != vertexCount)
				return false;
			for (const SkinVertex& vertex : skin.Vertices)
			{
				for (int j = 0; j < 4; j++)
				{
					if (vertex.Joints[j] >= jointCount)
						return false;
				}
			}
			if (!reader.ReadCount(clipCount, AnimationClip::MaxClips))
				return false;
			skin.Clips.resize(clipCount);
			for (ModelCache::CachedClip& clip : skin.Clips)
			{
				if (!ReadClip(reader, clip, jointCount))
					return false;
			}
			return true;
		}

	}

	namespace ModelCache {

		MaterialTextureUse GetTextureUse(MaterialTexture texture)
		{
			switch (texture)
			{
				case MaterialTexture::Albedo:
				case MaterialTexture::Emissive:		return MaterialTextureUse::Color;
				case MaterialTexture::Normal:		return MaterialTextureUse::Normal;
				default:							return MaterialTextureUse::Data;
			}
		}

		std::vector<uint8_t> Save(const Mesh& mesh, const Record& record)
		{
			BinaryWriter writer;
			writer.Write(c_Magic);
			writer.Write(c_FileVersion);
			writer.WriteString(mesh.GetName());
			writer.WriteArray(mesh.GetVertices());
			writer.WriteArray(mesh.GetIndices());

			writer.Write(static_cast<uint32_t>(mesh.GetSubmeshes().size()));
			for (const Submesh& submesh : mesh.GetSubmeshes())
			{
				writer.Write(submesh.BaseVertex);
				writer.Write(submesh.BaseIndex);
				writer.Write(submesh.IndexCount);
				writer.Write(submesh.VertexCount);
				writer.Write(submesh.MaterialIndex);
				writer.Write(submesh.Transform);
				writer.Write(submesh.BoundingBox.Min);
				writer.Write(submesh.BoundingBox.Max);
				writer.WriteString(submesh.Name);
				writer.Write(static_cast<uint8_t>(submesh.Skinned ? 1 : 0));
				writer.WriteArray(submesh.Lods);
			}

			const std::vector<Ref<Material>>& materials = mesh.GetMaterials();
			writer.Write(static_cast<uint32_t>(materials.size()));
			for (size_t m = 0; m < materials.size(); m++)
			{
				const MaterialProperties& properties = materials[m]->GetProperties();
				writer.WriteString(materials[m]->GetName());
				writer.Write(properties.AlbedoColor);
				writer.Write(properties.Metallic);
				writer.Write(properties.Roughness);
				writer.Write(properties.EmissiveColor);
				writer.Write(properties.EmissiveIntensity);
				writer.Write(properties.NormalStrength);
				writer.Write(properties.AlphaCutoff);
				writer.Write(properties.UVTiling);
				writer.Write(properties.UVOffset);
				writer.Write(static_cast<uint8_t>(properties.Mode));
				writer.Write(static_cast<uint8_t>(properties.DoubleSided ? 1 : 0));
				writer.Write(static_cast<uint8_t>(properties.Filter));
				writer.Write(static_cast<uint8_t>(properties.WrapU));
				writer.Write(static_cast<uint8_t>(properties.WrapV));
				writer.Write(static_cast<uint8_t>(properties.Unlit ? 1 : 0));
				writer.Write(properties.UVMaps);
				const MaterialTextureSources textures = m < record.MaterialTextures.size() ? record.MaterialTextures[m] : MaterialTextureSources();
				for (const TextureSource& texture : textures)
				{
					writer.Write(texture.Image);
					writer.WriteString(texture.Name);
				}
			}

			writer.Write(mesh.GetUVMapCount());
			writer.WriteArray(mesh.GetExtraUVMaps());
			writer.WriteArray(mesh.GetColors());

			const MeshSkin* skin = mesh.GetSkin();
			writer.Write(static_cast<uint8_t>(skin ? 1 : 0));
			if (skin)
			{
				const std::vector<Joint>& joints = skin->Rig->GetJoints();
				writer.Write(static_cast<uint32_t>(joints.size()));
				for (const Joint& joint : joints)
				{
					writer.WriteString(joint.Name);
					writer.Write(joint.Parent);
					writer.Write(joint.Rest);
					writer.Write(joint.InverseBind);
					writer.Write(joint.ParentTransform);
				}
				writer.WriteArray(skin->Vertices);
				writer.Write(static_cast<uint32_t>(skin->Clips.size()));
				for (const Ref<AnimationClip>& clip : skin->Clips)
				{
					writer.WriteString(clip->GetName());
					writer.Write(static_cast<uint8_t>(!clip->GetLoop() ? 0 : (*clip->GetLoop() ? 2 : 1)));
					writer.Write(static_cast<uint32_t>(clip->GetTracks().size()));
					for (const AnimationTrack& track : clip->GetTracks())
					{
						writer.Write(track.Joint);
						writer.Write(static_cast<uint8_t>(track.Path));
						writer.Write(static_cast<uint8_t>(track.Interpolation));
						writer.WriteArray(track.Times);
						writer.WriteArray(track.Values);
					}
				}
			}

			writer.Write(static_cast<uint32_t>(record.Messages.size()));
			for (const Message& message : record.Messages)
			{
				writer.Write(static_cast<uint8_t>(message.Level));
				writer.WriteString(message.Text);
			}
			return writer.TakeBytes();
		}

		std::optional<CachedModel> Load(std::span<const uint8_t> bytes, std::string& reason)
		{
			BinaryReader reader(bytes);
			char magic[4] = {};
			uint32_t version = 0;
			if (!reader.Read(magic) || std::memcmp(magic, c_Magic, sizeof(c_Magic)) != 0 || !reader.Read(version))
			{
				reason = "isn't an imported model";
				return std::nullopt;
			}
			if (version != c_FileVersion)
			{
				reason = version > c_FileVersion ? "was made by a newer version of Bellows" : "was made by an older version of Bellows";
				return std::nullopt;
			}
			reason = "is damaged";

			CachedModel model;
			reader.ReadString(model.Name, c_MaxName);
			reader.ReadArray(model.Vertices, c_MaxVertices);
			reader.ReadArray(model.Indices, c_MaxIndices);

			uint32_t submeshCount = 0, materialCount = 0;
			if (!reader.ReadCount(submeshCount, c_MaxSubmeshes) || submeshCount == 0)
				return std::nullopt;
			model.Submeshes.resize(submeshCount);
			for (Submesh& submesh : model.Submeshes)
			{
				if (!ReadSubmesh(reader, submesh))
					return std::nullopt;
			}

			if (!reader.ReadCount(materialCount, c_MaxMaterials) || materialCount == 0)
				return std::nullopt;
			model.Materials.resize(materialCount);
			for (CachedMaterial& material : model.Materials)
			{
				if (!ReadMaterial(reader, material))
					return std::nullopt;
			}

			// Every part's vertices, triangles, LODs and material are inside the model.
			for (const Submesh& submesh : model.Submeshes)
			{
				if (static_cast<size_t>(submesh.BaseVertex) + submesh.VertexCount > model.Vertices.size() || submesh.MaterialIndex >= materialCount
					|| !IndicesFit(model.Indices, submesh.BaseIndex, submesh.IndexCount, submesh.VertexCount))
					return std::nullopt;
				for (const SubmeshLod& lod : submesh.Lods)
				{
					if (!IndicesFit(model.Indices, lod.BaseIndex, lod.IndexCount, submesh.VertexCount) || !std::isfinite(lod.Error))
						return std::nullopt;
				}
			}

			reader.Read(model.UVMapCount);
			if (!reader.ReadArray(model.ExtraUVMaps, c_MaxVertices * (Mesh::MaxUVMaps - 1)) || model.UVMapCount < 1 || model.UVMapCount > Mesh::MaxUVMaps
				|| model.ExtraUVMaps.size() != model.Vertices.size() * (model.UVMapCount - 1))
				return std::nullopt;
			if (!reader.ReadArray(model.Colors, c_MaxVertices) || (!model.Colors.empty() && model.Colors.size() != model.Vertices.size())
				|| !std::all_of(model.Colors.begin(), model.Colors.end(), [](const glm::vec4& c) { return std::isfinite(c.x + c.y + c.z + c.w); }))
				return std::nullopt;

			uint8_t hasSkin = 0;
			if (!reader.Read(hasSkin) || hasSkin > 1)
				return std::nullopt;
			if (hasSkin)
			{
				model.Skin.emplace();
				if (!ReadSkin(reader, *model.Skin, model.Vertices.size()))
					return std::nullopt;
			}

			uint32_t messageCount = 0;
			if (!reader.ReadCount(messageCount, c_MaxMessages))
				return std::nullopt;
			model.Messages.resize(messageCount);
			for (Message& message : model.Messages)
			{
				uint8_t level = 0;
				reader.Read(level);
				reader.ReadString(message.Text, c_MaxMessage);
				if (!reader.IsGood() || level > static_cast<uint8_t>(LogLevel::Critical))
					return std::nullopt;
				message.Level = static_cast<LogLevel>(level);
			}
			if (!reader.IsAtEnd())
				return std::nullopt;
			reason.clear();
			return model;
		}

		Ref<Mesh> CreateMesh(CachedModel model, const std::filesystem::path& source)
		{
			// Each of the model's images, for each use, is one texture, shared by the materials that use it,
			// as the importer shares them.
			std::map<std::pair<int32_t, MaterialTextureUse>, Ref<Texture2D>> textures;
			std::vector<Ref<Material>> materials;
			materials.reserve(model.Materials.size());
			for (CachedMaterial& cached : model.Materials)
			{
				Ref<Material> material = CreateRef<Material>(cached.Name);
				material->SetProperties(cached.Properties);
				for (size_t t = 0; t < c_MaterialTextures.size(); t++)
				{
					const TextureSource& texture = cached.Textures[t];
					if (texture.Image < 0)
						continue;
					const MaterialTextureUse use = GetTextureUse(c_MaterialTextures[t]);
					Ref<Texture2D>& made = textures[{ texture.Image, use }];
					if (!made)
					{
						std::optional<CompressedImage> image = TextureImport::LoadCached(source, static_cast<uint32_t>(texture.Image), use);
						if (!image)
							return nullptr;
						made = Texture2D::CreateCompressed(*image, texture.Name);
						if (!made && Renderer::IsInitialized())
							return nullptr;
					}
					SetTexture(*material, c_MaterialTextures[t], made);
				}
				materials.push_back(std::move(material));
			}

			const size_t vertexCount = model.Vertices.size();
			Ref<Mesh> mesh = CreateRef<Mesh>(std::move(model.Name), std::move(model.Vertices), std::move(model.Indices),
				std::move(model.Submeshes), std::move(materials));
			if (model.UVMapCount > 1)
				mesh->SetUVMaps(model.UVMapCount, std::move(model.ExtraUVMaps));
			if (!model.Colors.empty())
				mesh->SetColors(std::move(model.Colors));
			if (model.Skin)
			{
				MeshSkin skin;
				skin.Rig = CreateRef<Skeleton>(std::move(model.Skin->Joints));
				skin.Vertices = std::move(model.Skin->Vertices);
				for (CachedClip& cached : model.Skin->Clips)
				{
					Ref<AnimationClip> clip = CreateRef<AnimationClip>(std::move(cached.Name), std::move(cached.Tracks));
					clip->SetLoop(cached.Loop);
					skin.Clips.push_back(std::move(clip));
				}
				BW_CORE_ASSERT(skin.Vertices.size() == vertexCount, "Load checked the skin's vertex count");
				mesh->SetSkin(std::move(skin));
			}
			return mesh;
		}

	}

}
