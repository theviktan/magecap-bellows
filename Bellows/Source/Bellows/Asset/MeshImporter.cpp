#include "bwpch.h"
#include "Bellows/Asset/MeshImporter.h"

#include "Bellows/Asset/AssetDatabase.h"
#include "Bellows/Asset/ImportCache.h"
#include "Bellows/Asset/ModelCache.h"
#include "Bellows/Asset/TextureImport.h"

#include "Bellows/Core/FileSystem.h"
#include "Bellows/Core/JobSystem.h"
#include "Bellows/Renderer/MeshLods.h"
#include "Bellows/Renderer/Texture.h"
#include "Bellows/Serialization/JsonUtils.h"

#include <cgltf.h>
#include <glm/gtc/type_ptr.hpp>
#include <glm/gtx/matrix_decompose.hpp>

#include <algorithm>
#include <array>
#include <optional>
#include <string_view>
#include <unordered_map>

namespace Bellows {

	namespace {

		// The most a model may have: far past any game model, and below what 32-bit indices and memory
		// allow. An accessor without data is all zeros and may claim any count, so a damaged one could
		// otherwise ask for billions of vertices.
		constexpr size_t c_MaxModelVertices = size_t(1) << 25;
		constexpr size_t c_MaxModelIndices = size_t(1) << 27;

		// What the import being made on this thread says, kept for the model cache, which says it again
		// whenever the model loads from the cache.
		thread_local std::vector<ModelCache::Message>* t_Messages = nullptr;

		template<typename... Args>
		void ImportMessage(LogLevel level, fmt::format_string<Args...> format, Args&&... args)
		{
			std::string text = fmt::format(format, std::forward<Args>(args)...);
			if (level == LogLevel::Warn)
				BW_CORE_WARN("{}", text);
			else
				BW_CORE_INFO("{}", text);
			if (t_Messages)
				t_Messages->push_back({ level, std::move(text) });
		}
		template<typename... Args>
		void ImportWarn(fmt::format_string<Args...> format, Args&&... args)
		{
			ImportMessage(LogLevel::Warn, format, std::forward<Args>(args)...);
		}
		template<typename... Args>
		void ImportInfo(fmt::format_string<Args...> format, Args&&... args)
		{
			ImportMessage(LogLevel::Info, format, std::forward<Args>(args)...);
		}

		const Ref<Texture2D>& GetMaterialMap(const Material& material, MaterialTexture texture)
		{
			switch (texture)
			{
				case MaterialTexture::Albedo:				return material.GetAlbedoMap();
				case MaterialTexture::MetallicRoughness:	return material.GetMetallicRoughnessMap();
				case MaterialTexture::Normal:				return material.GetNormalMap();
				case MaterialTexture::Occlusion:			return material.GetOcclusionMap();
				case MaterialTexture::Emissive:				return material.GetEmissiveMap();
				case MaterialTexture::Roughness:			return material.GetRoughnessMap();
				default:									return material.GetMetallicMap();
			}
		}

		// The clip events a model's settings give it.
		void ApplyClipSettings(Mesh& mesh, const MeshImportSettings& settings)
		{
			const MeshSkin* skin = mesh.GetSkin();
			if (!skin)
				return;
			for (const Ref<AnimationClip>& clip : skin->Clips)
			{
				if (const auto found = settings.Clips.find(clip->GetName()); found != settings.Clips.end())
					clip->SetEvents(found->second.Events);
			}
		}

		struct GLTFImportContext
		{
			std::filesystem::path SourceFile;
			std::filesystem::path BaseDirectory;
			const cgltf_data* Data = nullptr;
			std::map<std::pair<const cgltf_image*, MaterialTextureUse>, Ref<Texture2D>> TextureCache;
			// The model's images, imported side by side before its materials are made.
			std::map<std::pair<const cgltf_image*, MaterialTextureUse>, TextureImport::ImportedImage> Imported;
		};

		std::vector<uint8_t> DecodeDataURI(const char* uri)
		{
			// data:[<mediatype>][;base64],<data>
			const char* comma = std::strchr(uri, ',');
			if (!comma || !std::strstr(uri, ";base64"))
				return {};

			const char* base64 = comma + 1;
			const size_t length = std::strlen(base64);
			// Base64 comes in groups of 4 characters; anything else is damaged (and would give a size
			// below zero, which wraps to a huge one).
			if (length == 0 || length % 4 != 0)
				return {};
			size_t padding = 0;
			if (length >= 1 && base64[length - 1] == '=') padding++;
			if (length >= 2 && base64[length - 2] == '=') padding++;
			const size_t size = length / 4 * 3 - padding;

			void* decoded = nullptr;
			cgltf_options options {};
			if (cgltf_load_buffer_base64(&options, size, base64, &decoded) != cgltf_result_success)
				return {};
			// Copied into a vector of the size first: built from the pointer range, GCC 13 at -O3 warns
			// (free-nonheap-object) that the vector frees a pointer it never allocated.
			std::vector<uint8_t> bytes(size);
			std::memcpy(bytes.data(), decoded, size);
			std::free(decoded);
			return bytes;
		}

		// cgltf reads each buffer at the size the file gives it, so a damaged size asks for gigabytes
		// before the read fails. Each must fit in what holds it: its file, or its base64 text.
		bool CheckBufferSizes(const cgltf_data& data, const std::filesystem::path& baseDirectory, std::string& outError)
		{
			for (cgltf_size i = 0; i < data.buffers_count; i++)
			{
				const cgltf_buffer& buffer = data.buffers[i];
				if (!buffer.uri)
					continue;	// The .glb's own binary chunk, which cgltf checks
				if (std::strncmp(buffer.uri, "data:", 5) == 0)
				{
					const char* comma = std::strchr(buffer.uri, ',');
					const size_t available = comma ? std::strlen(comma + 1) / 4 * 3 : 0;
					if (buffer.size > available)
					{
						outError = "buffer " + std::to_string(i) + " says it has " + std::to_string(buffer.size) + " bytes, more than its data holds";
						return false;
					}
					continue;
				}
				std::string uri = buffer.uri;
				cgltf_decode_uri(uri.data());
				uri.resize(std::strlen(uri.c_str()));
				const std::filesystem::path file = baseDirectory / std::filesystem::path(reinterpret_cast<const char8_t*>(uri.c_str()));
				const std::optional<uint64_t> fileSize = FileSystem::GetFileSize(file);
				if (!fileSize || *fileSize < buffer.size)
				{
					outError = "buffer file '" + uri + "' " + (!fileSize ? std::string("can't be read") : "has " + std::to_string(*fileSize) + " bytes; the model says "
						+ std::to_string(buffer.size));
					return false;
				}
			}
			return true;
		}

		// glTF requires every accessor's data to start on a multiple of its component size; cgltf reads
		// the values in place, and a misaligned read is undefined behavior in C++.
		bool CheckAccessorAlignment(const cgltf_data& data, std::string& outError)
		{
			const auto aligned = [](const cgltf_buffer_view* view, cgltf_size offset, cgltf_size componentSize)
			{
				if (!view || !view->buffer || !view->buffer->data || componentSize <= 1)
					return true;
				const uintptr_t address = reinterpret_cast<uintptr_t>(view->buffer->data) + view->offset + offset;
				return address % componentSize == 0 && view->stride % componentSize == 0;
			};
			for (cgltf_size i = 0; i < data.accessors_count; i++)
			{
				const cgltf_accessor& accessor = data.accessors[i];
				const cgltf_size componentSize = cgltf_component_size(accessor.component_type);
				bool ok = aligned(accessor.buffer_view, accessor.offset, componentSize);
				if (accessor.is_sparse)
				{
					ok = ok && aligned(accessor.sparse.indices_buffer_view, accessor.sparse.indices_byte_offset, cgltf_component_size(accessor.sparse.indices_component_type))
						&& aligned(accessor.sparse.values_buffer_view, accessor.sparse.values_byte_offset, componentSize);
				}
				if (!ok)
				{
					outError = "accessor " + std::to_string(i) + "'s data isn't aligned to its " + std::to_string(componentSize) + "-byte values, as glTF requires";
					return false;
				}
			}
			return true;
		}

		TextureWrap WrapOf(cgltf_wrap_mode mode)
		{
			switch (mode)
			{
				case cgltf_wrap_mode_clamp_to_edge:		return TextureWrap::Clamp;
				case cgltf_wrap_mode_mirrored_repeat:	return TextureWrap::Mirror;
				default:								return TextureWrap::Repeat;
			}
		}

		// A Bellows material has one sampler for all its textures: it takes the sampler of the first of
		// its textures that has one, base color first. Magnified NEAREST (pixel art, palettes) is pixelated.
		void ImportSampler(const cgltf_material& source, MaterialProperties& properties)
		{
			const cgltf_texture_view* views[] = { &source.pbr_metallic_roughness.base_color_texture, &source.emissive_texture,
				&source.pbr_metallic_roughness.metallic_roughness_texture, &source.normal_texture, &source.occlusion_texture };
			for (const cgltf_texture_view* view : views)
			{
				if (!view->texture || !view->texture->sampler)
					continue;
				const cgltf_sampler& sampler = *view->texture->sampler;
				properties.Filter = sampler.mag_filter == cgltf_filter_type_nearest ? TextureFilter::Nearest : TextureFilter::Linear;
				properties.WrapU = WrapOf(sampler.wrap_s);
				properties.WrapV = WrapOf(sampler.wrap_t);
				return;
			}
		}

		std::string ImageName(const cgltf_image* image)
		{
			return image->name ? image->name : (image->uri ? image->uri : "EmbeddedTexture");
		}

		// An image's file bytes, from the .glb, a data URI or a file beside the model; empty when there are none.
		std::vector<uint8_t> ReadImageBytes(const GLTFImportContext& context, const cgltf_image* image)
		{
			if (image->buffer_view)
			{
				const cgltf_buffer_view* bufferView = image->buffer_view;
				if (!bufferView->buffer->data)
					return {};
				const auto* bytes = static_cast<const uint8_t*>(bufferView->buffer->data) + bufferView->offset;
				return std::vector<uint8_t>(bytes, bytes + bufferView->size);
			}
			if (!image->uri)
				return {};
			if (std::strncmp(image->uri, "data:", 5) == 0)
				return DecodeDataURI(image->uri);
			std::string uri = image->uri;
			cgltf_decode_uri(uri.data());
			uri.resize(std::strlen(uri.c_str()));
			const Buffer file = FileSystem::ReadBinaryFile(context.BaseDirectory / std::filesystem::path(reinterpret_cast<const char8_t*>(uri.c_str())));
			return file ? std::vector<uint8_t>(file.Data(), file.Data() + file.Size()) : std::vector<uint8_t>();
		}

		// Imports every image the model's materials use, for the use each has (TextureImport.h: compressed,
		// from the project's import cache), on the job system, so a model with many textures loads in a
		// fraction of the time; making the GPU textures stays on this thread.
		void ImportImages(GLTFImportContext& context)
		{
			std::vector<std::pair<const cgltf_image*, MaterialTextureUse>> images;
			for (cgltf_size i = 0; i < context.Data->materials_count; i++)
			{
				const cgltf_material& material = context.Data->materials[i];
				const std::pair<const cgltf_texture_view*, MaterialTextureUse> views[] = {
					{ &material.pbr_metallic_roughness.base_color_texture, MaterialTextureUse::Color },
					{ &material.pbr_metallic_roughness.metallic_roughness_texture, MaterialTextureUse::Data },
					{ &material.normal_texture, MaterialTextureUse::Normal },
					{ &material.occlusion_texture, MaterialTextureUse::Data },
					{ &material.emissive_texture, MaterialTextureUse::Color },
				};
				for (const auto& [view, use] : views)
				{
					if (!view->texture || !view->texture->image)
						continue;
					const std::pair<const cgltf_image*, MaterialTextureUse> image(view->texture->image, use);
					if (std::find(images.begin(), images.end(), image) == images.end())
						images.push_back(image);
				}
			}
			std::vector<TextureImport::ImportedImage> imported(images.size());
			JobSystem::ParallelFor(images.size(), 1, [&](size_t begin, size_t end)
			{
				for (size_t i = begin; i < end; i++)
				{
					const auto& [image, use] = images[i];
					const std::vector<uint8_t> bytes = ReadImageBytes(context, image);
					const uint32_t index = static_cast<uint32_t>(image - context.Data->images);
					imported[i] = TextureImport::ImportImage(bytes.data(), bytes.size(), context.SourceFile, index, use, ImageName(image));
				}
			});
			for (size_t i = 0; i < images.size(); i++)
				context.Imported[images[i]] = std::move(imported[i]);
		}

		Ref<Texture2D> LoadTexture(GLTFImportContext& context, const cgltf_texture_view& view, MaterialTextureUse use)
		{
			if (!view.texture || !view.texture->image)
				return nullptr;

			const std::pair<const cgltf_image*, MaterialTextureUse> key(view.texture->image, use);
			if (auto it = context.TextureCache.find(key); it != context.TextureCache.end())
				return it->second;

			const std::string debugName = ImageName(view.texture->image);
			Ref<Texture2D> texture;
			if (auto imported = context.Imported.find(key); imported != context.Imported.end())
				texture = TextureImport::CreateTexture(imported->second, use, debugName);
			if (!texture)
				ImportWarn("glTF: could not load texture '{}'", debugName);
			context.TextureCache[key] = texture;
			return texture;
		}

		// The UV map a texture reads: its texCoord, or KHR_texture_transform's when that sets one.
		int TextureUVMap(const cgltf_texture_view& view)
		{
			return view.has_transform && view.transform.has_texcoord ? view.transform.texcoord : view.texcoord;
		}

		// Sets each of a material's textures to the UV map the file gives it. Bellows reads up to
		// Mesh::MaxUVMaps maps; a texture on a later one reads the first, with a warning.
		void ImportTextureUVMaps(const cgltf_material& source, const std::string& materialName, MaterialProperties& properties)
		{
			const std::pair<MaterialTexture, const cgltf_texture_view*> views[] = {
				{ MaterialTexture::Albedo, &source.pbr_metallic_roughness.base_color_texture },
				{ MaterialTexture::MetallicRoughness, &source.pbr_metallic_roughness.metallic_roughness_texture },
				{ MaterialTexture::Normal, &source.normal_texture },
				{ MaterialTexture::Occlusion, &source.occlusion_texture },
				{ MaterialTexture::Emissive, &source.emissive_texture },
			};
			for (const auto& [texture, view] : views)
			{
				if (!view->texture)
					continue;
				const int map = TextureUVMap(*view);
				if (map < 0 || map >= static_cast<int>(Mesh::MaxUVMaps))
				{
					ImportWarn("glTF: material '{}' puts its {} texture on UV map {} (TEXCOORD_{}); Bellows reads UV maps 0 to {}, so it uses map 0",
						materialName, MaterialTextureToString(texture), map, map, Mesh::MaxUVMaps - 1);
					continue;
				}
				properties.UVMaps[static_cast<size_t>(texture)] = static_cast<uint8_t>(map);
			}
		}

		Ref<Material> ImportMaterial(GLTFImportContext& context, const cgltf_material& source, size_t index)
		{
			Ref<Material> material = CreateRef<Material>(source.name ? source.name : ("Material" + std::to_string(index)));
			MaterialProperties& properties = material->EditProperties();

			if (source.has_pbr_metallic_roughness)
			{
				const cgltf_pbr_metallic_roughness& pbr = source.pbr_metallic_roughness;
				properties.AlbedoColor = glm::make_vec4(pbr.base_color_factor);
				properties.Metallic = pbr.metallic_factor;
				properties.Roughness = pbr.roughness_factor;
				material->SetAlbedoMap(LoadTexture(context, pbr.base_color_texture, MaterialTextureUse::Color));
				material->SetMetallicRoughnessMap(LoadTexture(context, pbr.metallic_roughness_texture, MaterialTextureUse::Data));
			}

			material->SetNormalMap(LoadTexture(context, source.normal_texture, MaterialTextureUse::Normal));
			if (source.normal_texture.texture)
				properties.NormalStrength = source.normal_texture.scale;
			material->SetOcclusionMap(LoadTexture(context, source.occlusion_texture, MaterialTextureUse::Data));
			material->SetEmissiveMap(LoadTexture(context, source.emissive_texture, MaterialTextureUse::Color));

			ImportSampler(source, properties);
			properties.EmissiveColor = glm::make_vec3(source.emissive_factor);
			properties.EmissiveIntensity = source.has_emissive_strength ? source.emissive_strength.emissive_strength : 1.0f;

			switch (source.alpha_mode)
			{
				case cgltf_alpha_mode_mask:		properties.Mode = AlphaMode::Mask; break;
				case cgltf_alpha_mode_blend:	properties.Mode = AlphaMode::Blend; break;
				default:						properties.Mode = AlphaMode::Opaque; break;
			}
			properties.AlphaCutoff = source.alpha_cutoff;
			properties.DoubleSided = source.double_sided;
			properties.Unlit = source.unlit;
			ImportTextureUVMaps(source, material->GetName(), properties);
			return material;
		}

		// Extensions a file may require: the ones the importer reads (emissive strength, unlit) or that
		// cgltf's accessor reads already handle (quantized vertex data).
		constexpr std::string_view c_SupportedRequiredExtensions[] = { "KHR_materials_emissive_strength", "KHR_materials_unlit", "KHR_mesh_quantization" };

		// The skeleton of one glTF skin: its joints in parents-first order, and where each node went.
		struct ImportedSkin
		{
			const cgltf_skin* Source = nullptr;
			Ref<Skeleton> Rig;
			std::vector<uint32_t> JointOfSkinIndex;			// skin->joints[i] -> our joint index
			std::unordered_map<const cgltf_node*, uint32_t> JointOfNode;
		};

		JointPose LocalPose(const cgltf_node& node)
		{
			JointPose pose;
			if (node.has_matrix)
			{
				glm::mat4 matrix(1.0f);
				std::memcpy(glm::value_ptr(matrix), node.matrix, sizeof(float) * 16);
				glm::vec3 skew(0.0f);
				glm::vec4 perspective(0.0f);
				glm::decompose(matrix, pose.Scale, pose.Rotation, pose.Translation, skew, perspective);
				return pose;
			}
			if (node.has_translation)
				pose.Translation = glm::make_vec3(node.translation);
			if (node.has_rotation)
				pose.Rotation = glm::normalize(glm::quat(node.rotation[3], node.rotation[0], node.rotation[1], node.rotation[2]));
			if (node.has_scale)
				pose.Scale = glm::make_vec3(node.scale);
			return pose;
		}

		glm::mat4 LocalMatrix(const cgltf_node& node)
		{
			glm::mat4 matrix(1.0f);
			cgltf_node_transform_local(&node, glm::value_ptr(matrix));
			return matrix;
		}

		std::optional<ImportedSkin> ImportSkin(const cgltf_skin& skin)
		{
			if (skin.joints_count == 0)
				return std::nullopt;
			if (skin.joints_count > Skeleton::MaxJoints)
			{
				ImportWarn("glTF: a skin has {} joints and a model can have up to {}, so it is imported without animation", skin.joints_count, Skeleton::MaxJoints);
				return std::nullopt;
			}

			std::unordered_map<const cgltf_node*, cgltf_size> skinIndex;
			for (cgltf_size i = 0; i < skin.joints_count; i++)
			{
				if (!skin.joints[i] || !skinIndex.emplace(skin.joints[i], i).second)
				{
					ImportWarn("glTF: a skin lists a joint twice or not at all, so the model is imported without animation");
					return std::nullopt;
				}
			}

			// Each joint's nearest ancestor that is a joint too, and how deep it is among joints, so
			// sorting by depth puts parents first.
			struct Found { const cgltf_node* Node; const cgltf_node* ParentJoint; int Depth; glm::mat4 Between; cgltf_size Index; };
			std::vector<Found> found;
			for (cgltf_size i = 0; i < skin.joints_count; i++)
			{
				const cgltf_node* node = skin.joints[i];
				glm::mat4 between(1.0f);
				const cgltf_node* parent = node->parent;
				while (parent && !skinIndex.contains(parent))
				{
					between = LocalMatrix(*parent) * between;
					parent = parent->parent;
				}
				int depth = 0;
				for (const cgltf_node* up = parent; up; up = up->parent)
					depth += skinIndex.contains(up) ? 1 : 0;
				found.push_back({ node, parent, depth, between, i });
			}
			std::stable_sort(found.begin(), found.end(), [](const Found& a, const Found& b) { return a.Depth < b.Depth; });

			ImportedSkin result;
			result.Source = &skin;
			result.JointOfSkinIndex.resize(skin.joints_count);
			for (size_t j = 0; j < found.size(); j++)
			{
				result.JointOfNode[found[j].Node] = static_cast<uint32_t>(j);
				result.JointOfSkinIndex[found[j].Index] = static_cast<uint32_t>(j);
			}

			std::vector<Joint> joints(found.size());
			for (size_t j = 0; j < found.size(); j++)
			{
				Joint& joint = joints[j];
				joint.Name = found[j].Node->name ? found[j].Node->name : "Joint " + std::to_string(j);
				joint.Parent = found[j].ParentJoint ? static_cast<int32_t>(result.JointOfNode.at(found[j].ParentJoint)) : -1;
				joint.Rest = LocalPose(*found[j].Node);
				joint.ParentTransform = found[j].Between;
				if (skin.inverse_bind_matrices && skin.inverse_bind_matrices->count >= skin.joints_count)
				{
					glm::mat4 inverseBind(1.0f);
					cgltf_accessor_read_float(skin.inverse_bind_matrices, found[j].Index, glm::value_ptr(inverseBind), 16);
					const float* values = glm::value_ptr(inverseBind);
					if (std::all_of(values, values + 16, [](float value) { return std::isfinite(value); }))
						joint.InverseBind = inverseBind;
				}
			}
			result.Rig = CreateRef<Skeleton>(std::move(joints));
			return result;
		}

		// The nodes the file's animations move (translation, rotation or scale), in the order first met. A
		// skinned mesh's own node isn't one: glTF places a skinned mesh by its joints, not its node.
		std::vector<const cgltf_node*> FindMovedNodes(const cgltf_data& data)
		{
			std::vector<const cgltf_node*> moved;
			for (cgltf_size a = 0; a < data.animations_count; a++)
			{
				const cgltf_animation& animation = data.animations[a];
				for (cgltf_size c = 0; c < animation.channels_count; c++)
				{
					const cgltf_animation_channel& channel = animation.channels[c];
					const bool transform = channel.target_path == cgltf_animation_path_type_translation
						|| channel.target_path == cgltf_animation_path_type_rotation || channel.target_path == cgltf_animation_path_type_scale;
					if (transform && channel.target_node && !channel.target_node->skin
						&& std::find(moved.begin(), moved.end(), channel.target_node) == moved.end())
						moved.push_back(channel.target_node);
				}
			}
			return moved;
		}

		// Moving parts: nodes the animations move that aren't joints of 'skin' join it as joints, so the
		// Animator plays them as it plays bones, and the parts under each move with it. That's every
		// moved node of a model with no skin (MageCap Forge's Foundry doors, sails and wheels; 'skin' is
		// empty then), and a skinned character's too, when clips also move blocks around it or the
		// character as a whole. Nodes in between that don't move stay as they are, folded into the
		// joints' ParentTransform; the skin's own joints keep their bind matrices, and a part's is where
		// the file puts it. False, with the skin as it was, when nothing new moves or too much would.
		bool AddMovingParts(ImportedSkin& skin, const cgltf_data& data, const std::string& file)
		{
			std::vector<const cgltf_node*> added;
			for (const cgltf_node* node : FindMovedNodes(data))
			{
				if (!skin.JointOfNode.contains(node))
					added.push_back(node);
			}
			if (added.empty())
				return false;
			const size_t existing = skin.Rig ? skin.Rig->GetJointCount() : 0;
			if (existing + added.size() > Skeleton::MaxJoints)
			{
				ImportWarn("'{}': animations move {} parts besides the skeleton's {} bones, and a model can have up to {}, so those parts don't move",
					file, added.size(), existing, Skeleton::MaxJoints);
				return false;
			}

			// Every joint's node: the skin's in their order, then the new parts.
			std::vector<const cgltf_node*> nodes(existing, nullptr);
			for (const auto& [node, joint] : skin.JointOfNode)
				nodes[joint] = node;
			nodes.insert(nodes.end(), added.begin(), added.end());
			std::unordered_map<const cgltf_node*, size_t> member;
			for (size_t i = 0; i < nodes.size(); i++)
				member[nodes[i]] = i;

			struct Found { size_t Old; const cgltf_node* ParentJoint; int Depth; glm::mat4 Between; };
			std::vector<Found> found;
			for (size_t i = 0; i < nodes.size(); i++)
			{
				glm::mat4 between(1.0f);
				const cgltf_node* parent = nodes[i]->parent;
				while (parent && !member.contains(parent))
				{
					between = LocalMatrix(*parent) * between;
					parent = parent->parent;
				}
				int depth = 0;
				for (const cgltf_node* up = parent; up; up = up->parent)
					depth += member.contains(up) ? 1 : 0;
				found.push_back({ i, parent, depth, between });
			}
			std::stable_sort(found.begin(), found.end(), [](const Found& a, const Found& b) { return a.Depth < b.Depth; });

			std::vector<uint32_t> newIndex(nodes.size());
			std::unordered_map<const cgltf_node*, uint32_t> jointOfNode;
			for (size_t j = 0; j < found.size(); j++)
			{
				newIndex[found[j].Old] = static_cast<uint32_t>(j);
				jointOfNode[nodes[found[j].Old]] = static_cast<uint32_t>(j);
			}
			std::vector<Joint> joints(found.size());
			for (size_t j = 0; j < found.size(); j++)
			{
				const size_t old = found[j].Old;
				Joint& joint = joints[j];
				if (old < existing)
					joint = skin.Rig->GetJoints()[old];
				else
				{
					joint.Name = nodes[old]->name && nodes[old]->name[0] ? nodes[old]->name : "Part " + std::to_string(old - existing + 1);
					joint.Rest = LocalPose(*nodes[old]);
				}
				joint.Parent = found[j].ParentJoint ? static_cast<int32_t>(jointOfNode.at(found[j].ParentJoint)) : -1;
				joint.ParentTransform = found[j].Between;
			}
			// A part is bound where the file puts it: its rest place undone, so the rest pose draws it there.
			std::vector<glm::mat4> restModel;
			Skeleton(joints).ComputeModelMatrices({}, restModel);
			for (size_t j = 0; j < joints.size(); j++)
			{
				if (found[j].Old >= existing)
					joints[j].InverseBind = glm::inverse(restModel[j]);
			}

			for (uint32_t& joint : skin.JointOfSkinIndex)
				joint = newIndex[joint];
			skin.JointOfNode = std::move(jointOfNode);
			skin.Rig = CreateRef<Skeleton>(std::move(joints));
			return true;
		}

		// A clip's name and whether its file says it loops: MageCap Forge's Foundry writes
		// extras.magecapFoundry.loop, and other tools (Godot's convention) end a looping clip's name in
		// "-loop", which is dropped from the name.
		std::optional<bool> ClipLoopMark(const cgltf_animation& animation, std::string& name)
		{
			std::optional<bool> loop;
			constexpr std::string_view suffix = "-loop";
			if (name.size() > suffix.size() && name.ends_with(suffix))
			{
				name.resize(name.size() - suffix.size());
				loop = true;
			}
			if (animation.extras.data)
			{
				const Json extras = ParseJson(animation.extras.data);
				if (extras.is_object())
				{
					const auto foundry = extras.find("magecapFoundry");
					if (foundry != extras.end() && foundry->is_object())
					{
						const auto mark = foundry->find("loop");
						if (mark != foundry->end() && mark->is_boolean())
							loop = mark->get<bool>();
					}
				}
			}
			return loop;
		}

		// A primitive's joints and weights, as our joints; vertices without usable weights follow the first joint.
		void ImportSkinVertices(const cgltf_primitive& primitive, const ImportedSkin& skin, size_t vertexCount, std::vector<SkinVertex>& outVertices)
		{
			const cgltf_accessor* jointData = nullptr;
			const cgltf_accessor* weightData = nullptr;
			for (cgltf_size i = 0; i < primitive.attributes_count; i++)
			{
				const cgltf_attribute& attribute = primitive.attributes[i];
				if (attribute.type == cgltf_attribute_type_joints && attribute.index == 0)
					jointData = attribute.data;
				else if (attribute.type == cgltf_attribute_type_weights && attribute.index == 0)
					weightData = attribute.data;
			}
			const size_t start = outVertices.size();
			outVertices.resize(start + vertexCount);
			if (!jointData || !weightData || jointData->count < vertexCount || weightData->count < vertexCount)
				return;
			for (size_t v = 0; v < vertexCount; v++)
			{
				cgltf_uint joints[4] = {};
				glm::vec4 weights(0.0f);
				cgltf_accessor_read_uint(jointData, v, joints, 4);
				cgltf_accessor_read_float(weightData, v, glm::value_ptr(weights), 4);
				SkinVertex& vertex = outVertices[start + v];
				float total = 0.0f;
				for (int k = 0; k < 4; k++)
				{
					const bool usable = joints[k] < skin.JointOfSkinIndex.size() && std::isfinite(weights[k]) && weights[k] > 0.0f;
					vertex.Joints[k] = usable ? static_cast<uint8_t>(skin.JointOfSkinIndex[joints[k]]) : 0;
					vertex.Weights[k] = usable ? weights[k] : 0.0f;
					total += vertex.Weights[k];
				}
				vertex.Weights = total > 1e-6f ? vertex.Weights / total : glm::vec4(1.0f, 0.0f, 0.0f, 0.0f);
			}
		}

		// What an import left out of a rigged model, told once each in the log so rigging mistakes show up
		// at import rather than as a model that silently doesn't move.
		struct ImportNotes
		{
			std::vector<std::string> MorphedMeshes;		// Meshes with shape keys (morph targets)
			std::vector<std::string> ExtraInfluences;	// Meshes with a second set of joints and weights
			std::vector<std::string> OtherSkinMeshes;	// Meshes bound to a skin other than the skeleton's
			std::vector<std::string> AttachedMeshes;	// Unskinned meshes under a bone, now following it
			std::vector<std::string> NonJointTargets;	// Nodes animations move that aren't the skeleton's bones
			std::vector<std::string> DroppedUVMeshes;	// Meshes with more UV maps than Bellows reads
			bool MorphWeightAnimations = false;

			static void Add(std::vector<std::string>& names, const char* name, const char* fallback)
			{
				const std::string text = name && name[0] ? name : fallback;
				if (std::find(names.begin(), names.end(), text) == names.end())
					names.push_back(text);
			}
		};

		std::string JoinNames(const std::vector<std::string>& names)
		{
			constexpr size_t shown = 8;
			std::string joined;
			for (size_t i = 0; i < names.size() && i < shown; i++)
				joined += (i ? ", " : "") + ("'" + names[i] + "'");
			if (names.size() > shown)
				joined += " and " + std::to_string(names.size() - shown) + " more";
			return joined;
		}

		// The animations that move the skin's joints, as clips with unique names.
		std::vector<Ref<AnimationClip>> ImportClips(const cgltf_data& data, const ImportedSkin& skin, ImportNotes& notes)
		{
			std::vector<Ref<AnimationClip>> clips;
			for (cgltf_size a = 0; a < data.animations_count && clips.size() < AnimationClip::MaxClips; a++)
			{
				const cgltf_animation& animation = data.animations[a];
				std::vector<AnimationTrack> tracks;
				for (cgltf_size c = 0; c < animation.channels_count; c++)
				{
					const cgltf_animation_channel& channel = animation.channels[c];
					const cgltf_animation_sampler* sampler = channel.sampler;
					const auto joint = skin.JointOfNode.find(channel.target_node);
					if (channel.target_path == cgltf_animation_path_type_weights)
					{
						notes.MorphWeightAnimations = true;
						continue;
					}
					if (!sampler || !sampler->input || !sampler->output)
						continue;
					if (joint == skin.JointOfNode.end())
					{
						if (channel.target_node)
							ImportNotes::Add(notes.NonJointTargets, channel.target_node->name, "an unnamed node");
						continue;
					}
					AnimationTrack track;
					track.Joint = joint->second;
					switch (channel.target_path)
					{
						case cgltf_animation_path_type_translation:	track.Path = AnimationPath::Translation; break;
						case cgltf_animation_path_type_rotation:	track.Path = AnimationPath::Rotation; break;
						case cgltf_animation_path_type_scale:		track.Path = AnimationPath::Scale; break;
						default: continue;	// Morph target weights aren't supported
					}
					switch (sampler->interpolation)
					{
						case cgltf_interpolation_type_step:			track.Interpolation = AnimationInterpolation::Step; break;
						case cgltf_interpolation_type_cubic_spline:	track.Interpolation = AnimationInterpolation::CubicSpline; break;
						default:									track.Interpolation = AnimationInterpolation::Linear; break;
					}
					const size_t keys = sampler->input->count;
					const size_t valuesPerKey = track.Interpolation == AnimationInterpolation::CubicSpline ? 3 : 1;
					const size_t components = track.Path == AnimationPath::Rotation ? 4 : 3;
					if (keys == 0 || sampler->output->count != keys * valuesPerKey || cgltf_num_components(sampler->output->type) != components)
						continue;

					track.Times.resize(keys);
					bool ordered = true;
					for (size_t k = 0; k < keys && ordered; k++)
					{
						cgltf_accessor_read_float(sampler->input, k, &track.Times[k], 1);
						ordered = std::isfinite(track.Times[k]) && track.Times[k] >= 0.0f && (k == 0 || track.Times[k] >= track.Times[k - 1]);
					}
					track.Values.resize(keys * valuesPerKey, glm::vec4(0.0f));
					for (size_t k = 0; k < track.Values.size() && ordered; k++)
					{
						cgltf_accessor_read_float(sampler->output, k, glm::value_ptr(track.Values[k]), components);
						ordered = glm::all(glm::lessThan(glm::abs(track.Values[k]), glm::vec4(std::numeric_limits<float>::max())));
					}
					if (!ordered)
					{
						ImportWarn("glTF: a track of animation '{}' has times out of order or values that aren't numbers, so it is left out",
							animation.name ? animation.name : "");
						continue;
					}
					tracks.push_back(std::move(track));
				}
				if (tracks.empty())
					continue;

				std::string name = animation.name && animation.name[0] ? animation.name : "Animation " + std::to_string(a + 1);
				const std::optional<bool> loop = ClipLoopMark(animation, name);
				const std::string base = name;
				for (int copy = 2; std::any_of(clips.begin(), clips.end(), [&name](const Ref<AnimationClip>& clip) { return clip->GetName() == name; }); copy++)
					name = base + " " + std::to_string(copy);
				clips.push_back(CreateRef<AnimationClip>(std::move(name), std::move(tracks)));
				clips.back()->SetLoop(loop);
			}
			return clips;
		}

		// A model's UV maps after the first, for every vertex (Vertex::TexCoord holds the first). A primitive
		// without a map the model has takes its first map there, as the shaders do for a missing map.
		struct ImportedUVMaps
		{
			using ExtraMaps = std::array<glm::vec2, Mesh::MaxUVMaps - 1>;
			std::vector<ExtraMaps> Extra;
			uint32_t Count = 1;							// Maps the model has: the highest used, plus one
			std::vector<std::string> DroppedMaps;		// Attribute names past the last map Bellows reads
			size_t DroppedAttributes = 0;				// How many attributes those names cover
			std::vector<glm::vec4> Colors;				// COLOR_0 vertex by vertex, white where a primitive has none
			bool HasColors = false;						// Some primitive has COLOR_0
		};

		bool ImportPrimitive(const cgltf_primitive& primitive, std::vector<Vertex>& vertices, std::vector<uint32_t>& indices, Submesh& submesh,
			ImportedUVMaps& uvMaps)
		{
			if (primitive.type != cgltf_primitive_type_triangles)
				return false;

			const cgltf_accessor* positions = nullptr;
			const cgltf_accessor* normals = nullptr;
			const cgltf_accessor* tangents = nullptr;
			const cgltf_accessor* colors = nullptr;
			std::array<const cgltf_accessor*, Mesh::MaxUVMaps> texCoordSets {};
			for (cgltf_size i = 0; i < primitive.attributes_count; i++)
			{
				const cgltf_attribute& attribute = primitive.attributes[i];
				switch (attribute.type)
				{
					case cgltf_attribute_type_position:	positions = attribute.data; break;
					case cgltf_attribute_type_normal:	normals = attribute.data; break;
					case cgltf_attribute_type_tangent:	tangents = attribute.data; break;
					case cgltf_attribute_type_color:
						if (attribute.index == 0)
							colors = attribute.data;
						break;
					case cgltf_attribute_type_texcoord:
						if (attribute.index >= 0 && attribute.index < static_cast<cgltf_int>(Mesh::MaxUVMaps))
							texCoordSets[static_cast<size_t>(attribute.index)] = attribute.data;
						else
						{
							const std::string name = attribute.name ? attribute.name : "TEXCOORD";
							uvMaps.DroppedAttributes++;
							if (std::find(uvMaps.DroppedMaps.begin(), uvMaps.DroppedMaps.end(), name) == uvMaps.DroppedMaps.end())
								uvMaps.DroppedMaps.push_back(name);
						}
						break;
					default: break;
				}
			}
			const cgltf_accessor* texCoords = texCoordSets[0];
			if (!positions || positions->count == 0)
				return false;
			const size_t indexCount = primitive.indices ? primitive.indices->count : positions->count;
			if (positions->count > c_MaxModelVertices - std::min(vertices.size(), c_MaxModelVertices)
				|| indexCount > c_MaxModelIndices - std::min(indices.size(), c_MaxModelIndices))
			{
				BW_CORE_ERROR("glTF: a mesh has {} vertices and {} indices; a model can have up to {} and {}", positions->count, indexCount,
					c_MaxModelVertices, c_MaxModelIndices);
				return false;
			}

			const size_t vertexCount = positions->count;
			std::vector<Vertex> primitiveVertices(vertexCount);
			std::vector<ImportedUVMaps::ExtraMaps> primitiveExtraMaps(vertexCount);
			// glTF's point colors multiply the material's base color: RGB (alpha 1) or RGBA, linear.
			std::vector<glm::vec4> primitiveColors(vertexCount, glm::vec4(1.0f));
			if (colors && (colors->type == cgltf_type_vec3 || colors->type == cgltf_type_vec4))
			{
				const cgltf_size components = colors->type == cgltf_type_vec4 ? 4 : 3;
				for (size_t i = 0; i < vertexCount; i++)
					cgltf_accessor_read_float(colors, i, glm::value_ptr(primitiveColors[i]), components);
				uvMaps.HasColors = true;
			}
			uint32_t primitiveMapCount = 1;
			for (uint32_t map = 1; map < Mesh::MaxUVMaps; map++)
			{
				if (texCoordSets[map])
					primitiveMapCount = map + 1;
			}
			for (size_t i = 0; i < vertexCount; i++)
			{
				Vertex& vertex = primitiveVertices[i];
				cgltf_accessor_read_float(positions, i, glm::value_ptr(vertex.Position), 3);
				if (normals)
					cgltf_accessor_read_float(normals, i, glm::value_ptr(vertex.Normal), 3);
				if (tangents)
					cgltf_accessor_read_float(tangents, i, glm::value_ptr(vertex.Tangent), 4);
				if (texCoords)
					cgltf_accessor_read_float(texCoords, i, glm::value_ptr(vertex.TexCoord), 2);
				for (uint32_t map = 1; map < primitiveMapCount; map++)
				{
					glm::vec2& uv = primitiveExtraMaps[i][map - 1];
					uv = vertex.TexCoord;
					if (texCoordSets[map])
						cgltf_accessor_read_float(texCoordSets[map], i, glm::value_ptr(uv), 2);
				}
				for (uint32_t map = primitiveMapCount; map < Mesh::MaxUVMaps; map++)
					primitiveExtraMaps[i][map - 1] = vertex.TexCoord;
			}

			std::vector<uint32_t> primitiveIndices;
			if (primitive.indices)
			{
				primitiveIndices.resize(primitive.indices->count);
				for (size_t i = 0; i < primitiveIndices.size(); i++)
					primitiveIndices[i] = static_cast<uint32_t>(cgltf_accessor_read_index(primitive.indices, i));
			}
			else
			{
				primitiveIndices.resize(vertexCount);
				for (size_t i = 0; i < vertexCount; i++)
					primitiveIndices[i] = static_cast<uint32_t>(i);
			}

			// Drop incomplete triangles and out-of-range indices.
			primitiveIndices.resize(primitiveIndices.size() - primitiveIndices.size() % 3);
			for (uint32_t& index : primitiveIndices)
			{
				if (index >= vertexCount)
					index = 0;
			}

			if (!normals)
			{
				for (Vertex& vertex : primitiveVertices)
					vertex.Normal = glm::vec3(0.0f);
				for (size_t i = 0; i + 2 < primitiveIndices.size(); i += 3)
				{
					Vertex& a = primitiveVertices[primitiveIndices[i]];
					Vertex& b = primitiveVertices[primitiveIndices[i + 1]];
					Vertex& c = primitiveVertices[primitiveIndices[i + 2]];
					const glm::vec3 faceNormal = glm::cross(b.Position - a.Position, c.Position - a.Position);
					a.Normal += faceNormal;
					b.Normal += faceNormal;
					c.Normal += faceNormal;
				}
				for (Vertex& vertex : primitiveVertices)
				{
					const float length = glm::length(vertex.Normal);
					vertex.Normal = length > 1e-12f ? vertex.Normal / length : glm::vec3(0.0f, 1.0f, 0.0f);
				}
			}
			else
			{
				for (Vertex& vertex : primitiveVertices)
				{
					const float length = glm::length(vertex.Normal);
					vertex.Normal = length > 1e-12f ? vertex.Normal / length : glm::vec3(0.0f, 1.0f, 0.0f);
				}
			}

			// Without tangents in the file, they follow the UV map the normal map reads (glTF ties a
			// primitive's tangents to its normal texture).
			const int normalMap = primitive.material && primitive.material->normal_texture.texture ? TextureUVMap(primitive.material->normal_texture) : 0;
			const uint32_t tangentMap = normalMap > 0 && normalMap < static_cast<int>(Mesh::MaxUVMaps) && texCoordSets[normalMap] ? static_cast<uint32_t>(normalMap) : 0;
			if (!tangents && texCoordSets[tangentMap])
			{
				if (tangentMap == 0)
					Mesh::GenerateTangents(primitiveVertices, primitiveIndices);
				else
				{
					for (size_t i = 0; i < vertexCount; i++)
						std::swap(primitiveVertices[i].TexCoord, primitiveExtraMaps[i][tangentMap - 1]);
					Mesh::GenerateTangents(primitiveVertices, primitiveIndices);
					for (size_t i = 0; i < vertexCount; i++)
						std::swap(primitiveVertices[i].TexCoord, primitiveExtraMaps[i][tangentMap - 1]);
				}
			}

			submesh.BaseVertex = static_cast<uint32_t>(vertices.size());
			submesh.BaseIndex = static_cast<uint32_t>(indices.size());
			submesh.VertexCount = static_cast<uint32_t>(primitiveVertices.size());
			submesh.IndexCount = static_cast<uint32_t>(primitiveIndices.size());
			// A primitive with no whole triangle adds nothing: vertices of no part would leave the model's
			// list longer than its skin's.
			if (submesh.IndexCount == 0)
				return false;

			vertices.insert(vertices.end(), primitiveVertices.begin(), primitiveVertices.end());
			indices.insert(indices.end(), primitiveIndices.begin(), primitiveIndices.end());
			uvMaps.Extra.insert(uvMaps.Extra.end(), primitiveExtraMaps.begin(), primitiveExtraMaps.end());
			uvMaps.Colors.insert(uvMaps.Colors.end(), primitiveColors.begin(), primitiveColors.end());
			uvMaps.Count = std::max(uvMaps.Count, primitiveMapCount);
			return true;
		}

	}

	const char* ModelFrontToString(ModelFront front)
	{
		return front == ModelFront::PositiveZ ? "+Z" : "-Z";
	}

	std::optional<ModelFront> ModelFrontFromString(std::string_view text)
	{
		if (text == "-Z")
			return ModelFront::NegativeZ;
		if (text == "+Z")
			return ModelFront::PositiveZ;
		return std::nullopt;
	}

	namespace {

		// A float's time written as the 7 digits it holds (0.2474227, not 0.24742268025875092 as the
		// double it widens to), without going through text, whose decimal point depends on the locale.
		double ReadableSeconds(float seconds)
		{
			const double value = seconds;
			if (value == 0.0 || !std::isfinite(value))
				return value;
			const double scale = std::pow(10.0, 7.0 - std::ceil(std::log10(std::abs(value))));
			return std::round(value * scale) / scale;
		}

	}

	std::filesystem::path MeshImportSettings::GetFilePath(const std::filesystem::path& modelPath)
	{
		std::filesystem::path path = modelPath;
		path += ".bimport";
		return path;
	}

	std::optional<MeshImportSettings> MeshImportSettings::Load(const std::filesystem::path& modelPath)
	{
		const std::filesystem::path file = GetFilePath(modelPath);
		if (!FileSystem::Exists(file) || FileSystem::IsDirectory(file))
			return std::nullopt;
		const std::optional<std::string> text = FileSystem::ReadTextFile(file);
		const Json json = text ? ParseJson(*text) : Json();
		if (!json.is_object())
		{
			BW_CORE_WARN("Import settings '{}' could not be read; using the project's defaults", file.string());
			return std::nullopt;
		}
		MeshImportSettings settings;
		std::string front = ModelFrontToString(settings.Front);
		JsonRead(json, "FrontFaces", front);
		if (const std::optional<ModelFront> parsed = ModelFrontFromString(front))
			settings.Front = *parsed;
		else
			BW_CORE_WARN("Import settings '{}': FrontFaces is \"{}\"; it must be \"-Z\" or \"+Z\"", file.string(), front);
		// "Clips": { "Walk": { "Events": [ { "Time": 0.25, "Name": "footstep" } ] } }; anything else is skipped.
		if (const auto clips = json.find("Clips"); clips != json.end() && clips->is_object())
		{
			for (const auto& [name, clip] : clips->items())
			{
				if (settings.Clips.size() >= MaxClips || name.empty() || !clip.is_object())
					continue;
				ClipImportSettings& clipSettings = settings.Clips[name];
				const auto events = clip.find("Events");
				if (events == clip.end() || !events->is_array())
					continue;
				for (const Json& event : *events)
				{
					if (clipSettings.Events.size() >= AnimationEvent::MaxEvents || !event.is_object())
						continue;
					AnimationEvent read;
					JsonRead(event, "Time", read.Time);
					JsonRead(event, "Name", read.Name);
					if (!read.Name.empty() && std::isfinite(read.Time))
						clipSettings.Events.push_back(std::move(read));
				}
			}
		}
		return settings;
	}

	bool MeshImportSettings::Save(const std::filesystem::path& modelPath) const
	{
		// Into the model's .bimport, keeping what else is there (its asset ID).
		return AssetDatabase::EditSidecar(modelPath, [this](Json& json)
		{
			json["Version"] = 1;
			json["FrontFaces"] = ModelFrontToString(Front);
			json.erase("Clips");
			for (const auto& [name, clip] : Clips)
			{
				if (clip.Events.empty())
					continue;
				Json events = Json::array();
				for (const AnimationEvent& event : clip.Events)
					events.push_back({ { "Time", ReadableSeconds(event.Time) }, { "Name", event.Name } });
				json["Clips"][name]["Events"] = std::move(events);
			}
		});
	}

	// The import itself, from the file. With a record, it notes where each material's textures came from.
	static Ref<Mesh> ImportFile(const std::filesystem::path& path, const MeshImportSettings& settings, ModelCache::Record* record)
	{
		const std::string pathString = path.string();
		cgltf_options options {};
		// Every file cgltf reads (the model, its buffers) comes through FileSystem, so a packed game's do too.
		options.file.read = [](const cgltf_memory_options*, const cgltf_file_options*, const char* file, cgltf_size* size, void** outData)
		{
			const Buffer bytes = FileSystem::ReadBinaryFile(std::filesystem::path(reinterpret_cast<const char8_t*>(file)));
			if (!bytes)
				return cgltf_result_file_not_found;
			void* copy = std::malloc(static_cast<size_t>(bytes.Size()));
			if (!copy)
				return cgltf_result_out_of_memory;
			std::memcpy(copy, bytes.Data(), static_cast<size_t>(bytes.Size()));
			*size = static_cast<cgltf_size>(bytes.Size());
			*outData = copy;
			return cgltf_result_success;
		};
		options.file.release = [](const cgltf_memory_options*, const cgltf_file_options*, void* fileData) { std::free(fileData); };
		cgltf_data* data = nullptr;

		const std::string pathUtf8 = std::string(reinterpret_cast<const char*>(path.u8string().c_str()));
		cgltf_result result = cgltf_parse_file(&options, pathUtf8.c_str(), &data);
		if (result != cgltf_result_success)
		{
			BW_CORE_ERROR("glTF: failed to parse '{}' (error {})", pathString, static_cast<int>(result));
			return nullptr;
		}

		std::unique_ptr<cgltf_data, decltype(&cgltf_free)> dataGuard(data, &cgltf_free);

		// A file that needs an extension Bellows doesn't read would come out wrong (compressed geometry
		// missing, say), so it's refused with the reason. Extensions a file only uses are fine to skip.
		for (cgltf_size i = 0; i < data->extensions_required_count; i++)
		{
			const std::string_view name = data->extensions_required[i] ? data->extensions_required[i] : "";
			if (std::find(std::begin(c_SupportedRequiredExtensions), std::end(c_SupportedRequiredExtensions), name) == std::end(c_SupportedRequiredExtensions))
			{
				BW_CORE_ERROR("glTF: '{}' needs the extension '{}', which Bellows can't read. Export it without that extension "
					"(in Blender: without Draco or meshopt compression)", pathString, name);
				return nullptr;
			}
		}

		std::string error;
		if (!CheckBufferSizes(*data, path.parent_path(), error))
		{
			BW_CORE_ERROR("glTF: '{}' can't be loaded: {}", pathString, error);
			return nullptr;
		}
		result = cgltf_load_buffers(&options, data, pathUtf8.c_str());
		if (result != cgltf_result_success)
		{
			BW_CORE_ERROR("glTF: failed to load buffers of '{}' (error {})", pathString, static_cast<int>(result));
			return nullptr;
		}
		if (!CheckAccessorAlignment(*data, error))
		{
			BW_CORE_ERROR("glTF: '{}' can't be loaded: {}", pathString, error);
			return nullptr;
		}
		if (cgltf_validate(data) != cgltf_result_success)
		{
			BW_CORE_ERROR("glTF: '{}' failed validation", pathString);
			return nullptr;
		}

		GLTFImportContext context;
		context.SourceFile = path;
		context.BaseDirectory = path.parent_path();
		context.Data = data;
		ImportImages(context);

		std::vector<Ref<Material>> materials;
		materials.reserve(data->materials_count + 1);
		for (cgltf_size i = 0; i < data->materials_count; i++)
			materials.push_back(ImportMaterial(context, data->materials[i], i));
		const uint32_t defaultMaterialIndex = static_cast<uint32_t>(materials.size());
		materials.push_back(CreateRef<Material>("Default"));

		std::vector<Vertex> vertices;
		std::vector<uint32_t> indices;
		std::vector<Submesh> submeshes;
		ImportedUVMaps uvMaps;
		// A +Z-front model turns half a turn about +Y, around its own origin: x and z change sign.
		const glm::mat4 turn = settings.Front == ModelFront::PositiveZ
			? glm::mat4(glm::vec4(-1.0f, 0.0f, 0.0f, 0.0f), glm::vec4(0.0f, 1.0f, 0.0f, 0.0f), glm::vec4(0.0f, 0.0f, -1.0f, 0.0f), glm::vec4(0.0f, 0.0f, 0.0f, 1.0f))
			: glm::mat4(1.0f);

		// The first skin a mesh node uses becomes the model's skeleton; nodes with another skin are
		// imported in their rest pose.
		std::optional<ImportedSkin> skin;
		std::vector<SkinVertex> skinVertices;
		for (cgltf_size i = 0; i < data->nodes_count && !skin; i++)
		{
			if (data->nodes[i].mesh && data->nodes[i].skin)
				skin = ImportSkin(*data->nodes[i].skin);
		}
		// Animations that move nodes outside the skeleton (or with no skin at all) add those nodes to it.
		const bool movingParts = !skin;
		{
			ImportedSkin withParts = skin ? *skin : ImportedSkin();
			if (AddMovingParts(withParts, *data, path.filename().string()))
				skin = std::move(withParts);
		}

		ImportNotes notes;
		// The skeleton's rest pose in the file's space, for parts that follow a bone without a skin.
		std::vector<glm::mat4> restModel;
		if (skin)
			skin->Rig->ComputeModelMatrices(skin->Rig->GetRestPose(), restModel);

		auto importNode = [&](const cgltf_node* node)
		{
			if (!node->mesh)
				return;
			glm::mat4 worldTransform(1.0f);
			cgltf_node_transform_world(node, glm::value_ptr(worldTransform));
			const bool skinned = skin && node->skin && node->skin == skin->Source;
			if (skin && node->skin && !skinned)
				ImportNotes::Add(notes.OtherSkinMeshes, node->name, "an unnamed mesh");

			// An unskinned part under a bone (a hat on the head, a sword in the hand) follows that bone:
			// it's skinned to it whole, its vertices moved from where the file puts them into the bone's
			// bind space. A moving part follows its own node's joint, or the nearest one above it.
			int32_t attachedJoint = -1;
			if (skin && !node->skin)
			{
				for (const cgltf_node* up = node; up && attachedJoint < 0; up = up->parent)
				{
					if (const auto found = skin->JointOfNode.find(up); found != skin->JointOfNode.end())
						attachedJoint = static_cast<int32_t>(found->second);
				}
				if (attachedJoint >= 0 && !movingParts && !skin->JointOfNode.contains(node))
					ImportNotes::Add(notes.AttachedMeshes, node->name, "an unnamed mesh");
			}

			for (cgltf_size p = 0; p < node->mesh->primitives_count; p++)
			{
				const cgltf_primitive& primitive = node->mesh->primitives[p];
				Submesh submesh;
				const size_t droppedMaps = uvMaps.DroppedAttributes;
				if (!ImportPrimitive(primitive, vertices, indices, submesh, uvMaps))
					continue;
				if (uvMaps.DroppedAttributes > droppedMaps)
					ImportNotes::Add(notes.DroppedUVMeshes, node->name ? node->name : node->mesh->name, "an unnamed mesh");
				if (primitive.targets_count > 0)
					ImportNotes::Add(notes.MorphedMeshes, node->name ? node->name : node->mesh->name, "an unnamed mesh");
				for (cgltf_size a = 0; a < primitive.attributes_count && skinned; a++)
				{
					if (primitive.attributes[a].type == cgltf_attribute_type_joints && primitive.attributes[a].index > 0)
						ImportNotes::Add(notes.ExtraInfluences, node->name ? node->name : node->mesh->name, "an unnamed mesh");
				}
				if (skin)
				{
					// Weights line up with the vertices: this primitive's come last.
					skinVertices.resize(vertices.size() - submesh.VertexCount);
					if (skinned)
						ImportSkinVertices(primitive, *skin, submesh.VertexCount, skinVertices);
					else
						skinVertices.resize(vertices.size());
				}
				if (attachedJoint >= 0)
				{
					const size_t joint = static_cast<size_t>(attachedJoint);
					const glm::mat4 toBind = glm::inverse(restModel[joint] * skin->Rig->GetJoints()[joint].InverseBind) * worldTransform;
					const glm::mat3 normalMatrix = glm::transpose(glm::inverse(glm::mat3(toBind)));
					for (size_t v = submesh.BaseVertex; v < vertices.size(); v++)
					{
						Vertex& vertex = vertices[v];
						vertex.Position = glm::vec3(toBind * glm::vec4(vertex.Position, 1.0f));
						const glm::vec3 normal = normalMatrix * vertex.Normal;
						vertex.Normal = glm::length(normal) > 1e-12f ? glm::normalize(normal) : glm::vec3(0.0f, 1.0f, 0.0f);
						const glm::vec3 tangent = glm::mat3(toBind) * glm::vec3(vertex.Tangent);
						if (glm::length(tangent) > 1e-12f)
							vertex.Tangent = glm::vec4(glm::normalize(tangent), vertex.Tangent.w * (glm::determinant(glm::mat3(toBind)) < 0.0f ? -1.0f : 1.0f));
						SkinVertex& skinVertex = skinVertices[v];
						skinVertex.Joints = glm::u8vec4(static_cast<uint8_t>(attachedJoint), 0, 0, 0);
						skinVertex.Weights = glm::vec4(1.0f, 0.0f, 0.0f, 0.0f);
					}
				}
				// A skinned primitive is placed by its joints (glTF ignores its node's transform); the skeleton
				// stays in the file's space, so the model's turn is applied after skinning.
				submesh.Skinned = skinned || attachedJoint >= 0;
				submesh.Transform = submesh.Skinned ? turn : turn * worldTransform;
				submesh.MaterialIndex = primitive.material
					? static_cast<uint32_t>(cgltf_material_index(data, primitive.material)) : defaultMaterialIndex;
				submesh.Name = node->name ? node->name : (node->mesh->name ? node->mesh->name : "Submesh");
				submeshes.push_back(submesh);
			}
		};

		const cgltf_scene* scene = data->scene ? data->scene : (data->scenes_count > 0 ? &data->scenes[0] : nullptr);
		if (scene)
		{
			std::function<void(const cgltf_node*)> visit = [&](const cgltf_node* node)
			{
				importNode(node);
				for (cgltf_size i = 0; i < node->children_count; i++)
					visit(node->children[i]);
			};
			for (cgltf_size i = 0; i < scene->nodes_count; i++)
				visit(scene->nodes[i]);
		}
		else
		{
			for (cgltf_size i = 0; i < data->nodes_count; i++)
				importNode(&data->nodes[i]);
		}

		if (submeshes.empty())
		{
			BW_CORE_ERROR("glTF: '{}' contains no triangle meshes", pathString);
			return nullptr;
		}

		// Simpler versions of each part, drawn far away.
		MeshLods::Generate(vertices, indices, submeshes);
		ImportInfo("Imported '{}': {} submeshes, {} vertices, {} materials", path.filename().string(), submeshes.size(), vertices.size(), materials.size() - 1);
		const size_t vertexCount = vertices.size();
		Ref<Mesh> mesh = CreateRef<Mesh>(path.stem().string(), std::move(vertices), std::move(indices), std::move(submeshes), std::move(materials));
		if (uvMaps.Count > 1)
		{
			std::vector<glm::vec2> extraMaps;
			extraMaps.reserve(vertexCount * (uvMaps.Count - 1));
			for (const ImportedUVMaps::ExtraMaps& vertexMaps : uvMaps.Extra)
				extraMaps.insert(extraMaps.end(), vertexMaps.begin(), vertexMaps.begin() + (uvMaps.Count - 1));
			mesh->SetUVMaps(uvMaps.Count, std::move(extraMaps));
			ImportInfo("'{}' has {} UV maps", path.filename().string(), uvMaps.Count);
		}
		if (uvMaps.HasColors)
		{
			mesh->SetColors(std::move(uvMaps.Colors));
			ImportInfo("'{}' has point colors", path.filename().string());
		}
		if (skin && std::any_of(mesh->GetSubmeshes().begin(), mesh->GetSubmeshes().end(), [](const Submesh& submesh) { return submesh.Skinned; }))
		{
			MeshSkin meshSkin;
			meshSkin.Rig = skin->Rig;
			meshSkin.Vertices = std::move(skinVertices);
			meshSkin.Clips = ImportClips(*data, *skin, notes);
			if (movingParts)
				ImportInfo("'{}' has moving parts: {} parts move, {} animations", path.filename().string(), meshSkin.Rig->GetJointCount(), meshSkin.Clips.size());
			else
				ImportInfo("'{}' is skinned: {} joints, {} animations", path.filename().string(), meshSkin.Rig->GetJointCount(), meshSkin.Clips.size());
			mesh->SetSkin(std::move(meshSkin));
		}

		const std::string file = path.filename().string();
		if (!notes.DroppedUVMeshes.empty())
			ImportWarn("'{}': {} have more than {} UV maps ({}); Bellows reads TEXCOORD_0 to TEXCOORD_{}, so the rest are left out",
				file, JoinNames(notes.DroppedUVMeshes), Mesh::MaxUVMaps, JoinNames(uvMaps.DroppedMaps), Mesh::MaxUVMaps - 1);
		if (!notes.AttachedMeshes.empty())
			ImportInfo("'{}': {} follow the bone they're under (they have no skin of their own)", file, JoinNames(notes.AttachedMeshes));
		if (!notes.MorphedMeshes.empty() || notes.MorphWeightAnimations)
			ImportWarn("'{}' has shape keys (morph targets){}{}, which Bellows doesn't play: drive faces and shapes with bones", file,
				notes.MorphedMeshes.empty() ? "" : " on ", JoinNames(notes.MorphedMeshes));
		if (!notes.ExtraInfluences.empty())
			ImportWarn("'{}': {} have more than 4 bone influences on some vertices; only the first 4 (JOINTS_0) are used, so limit "
				"influences to 4 when exporting", file, JoinNames(notes.ExtraInfluences));
		if (!notes.OtherSkinMeshes.empty())
			ImportWarn("'{}': {} are bound to another armature than the skeleton's and won't move; bind every deforming mesh to one armature",
				file, JoinNames(notes.OtherSkinMeshes));
		if (!notes.NonJointTargets.empty())
			ImportWarn("'{}': animations move {}, which aren't bones of the skeleton; those keys are left out (animate bones only)",
				file, JoinNames(notes.NonJointTargets));

		if (record)
		{
			// Each texture the import made came from one of the file's images, for one use.
			std::unordered_map<const Texture2D*, ModelCache::TextureSource> sources;
			for (const auto& [key, texture] : context.TextureCache)
			{
				if (texture)
					sources[texture.get()] = { static_cast<int32_t>(key.first - data->images), ImageName(key.first) };
			}
			for (const Ref<Material>& material : mesh->GetMaterials())
			{
				ModelCache::MaterialTextureSources& textures = record->MaterialTextures.emplace_back();
				for (size_t t = 0; t < ModelCache::c_MaterialTextures.size(); t++)
				{
					const Ref<Texture2D>& map = GetMaterialMap(*material, ModelCache::c_MaterialTextures[t]);
					if (const auto source = map ? sources.find(map.get()) : sources.end(); source != sources.end())
						textures[t] = source->second;
				}
			}
		}
		return mesh;
	}

	std::string MeshImporter::GetCacheDetails(const MeshImportSettings& settings)
	{
		return std::string("front ") + ModelFrontToString(settings.Front);
	}

	Ref<Mesh> MeshImporter::ImportGLTF(const std::filesystem::path& path, const MeshImportSettings& settings)
	{
		const std::filesystem::path cachePath = ImportCache::GetPath(path, "model", ModelCache::c_Version, GetCacheDetails(settings), ".bmodel");
		const std::string file = path.filename().string();
		if (const Buffer bytes = ImportCache::Read(cachePath))
		{
			std::string reason;
			if (std::optional<ModelCache::CachedModel> cached = ModelCache::Load(std::span<const uint8_t>(bytes.Data(), static_cast<size_t>(bytes.Size())), reason))
			{
				const std::vector<ModelCache::Message> messages = cached->Messages;
				if (Ref<Mesh> mesh = ModelCache::CreateMesh(std::move(*cached), path))
				{
					for (const ModelCache::Message& message : messages)
					{
						if (message.Level >= LogLevel::Warn)
							BW_CORE_WARN("{}", message.Text);
						else
							BW_CORE_INFO("{}", message.Text);
					}
					ApplyClipSettings(*mesh, settings);
					return mesh;
				}
			}
			else
			{
				BW_CORE_WARN("The imported copy of '{}' {}, so it's imported again", file, reason);
			}
		}

		ModelCache::Record record;
		std::vector<ModelCache::Message>* outerMessages = std::exchange(t_Messages, &record.Messages);
		Ref<Mesh> mesh = ImportFile(path, settings, cachePath.empty() ? nullptr : &record);
		t_Messages = outerMessages;
		if (!mesh)
			return nullptr;
		if (!cachePath.empty())
		{
			const std::vector<uint8_t> bytes = ModelCache::Save(*mesh, record);
			ImportCache::Write(cachePath, bytes, file);
		}
		ApplyClipSettings(*mesh, settings);
		return mesh;
	}

}
