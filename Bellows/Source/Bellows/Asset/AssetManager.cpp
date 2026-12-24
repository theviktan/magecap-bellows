#include "bwpch.h"
#include "Bellows/Asset/AssetManager.h"

#include "Bellows/Asset/AssetDatabase.h"
#include "Bellows/Asset/MeshImporter.h"
#include "Bellows/Asset/RuntimeMeshes.h"
#include "Bellows/Asset/RuntimeTextures.h"
#include "Bellows/Asset/TextureImport.h"
#include "Bellows/Core/FileSystem.h"
#include "Bellows/Core/JobSystem.h"
#include "Bellows/Core/Platform.h"
#include "Bellows/Renderer/DeferredGpuWork.h"
#include "Bellows/Renderer/Renderer.h"
#include "Bellows/Serialization/JsonUtils.h"

namespace Bellows {

	namespace {

		struct AssetCache
		{
			std::filesystem::path AssetDirectory;
			std::unordered_map<std::string, Ref<Mesh>> Meshes;
			std::unordered_map<std::string, Ref<Material>> Materials;
			std::unordered_map<std::string, Ref<Texture2D>> Textures;
			std::unordered_map<std::string, Ref<Environment>> Environments;
			std::unordered_map<std::string, Ref<Font>> Fonts;
			std::unordered_map<std::string, Ref<const UITheme>> Themes;
			std::unordered_map<std::string, Ref<TileSet>> TileSets;
			std::unordered_map<std::string, Ref<TerrainData>> Terrains;
			std::unordered_map<std::string, Ref<VoxelData>> Voxels;
			std::unordered_map<std::string, Ref<SpriteFrames>> SpriteFrameSets;
			std::unordered_map<std::string, Ref<Timeline>> Timelines;
			std::unordered_map<std::string, Ref<Effect>> Effects;
			std::unordered_map<std::string, Ref<CustomShader>> Shaders;
			std::unordered_set<std::string> ReportedMissing;
			// Mesh paths and texture keys Preload couldn't load: Get reports them without trying again.
			std::unordered_set<std::string> FailedPreloads;
			ModelFront DefaultModelFront = ModelFront::NegativeZ;
		};

		AssetCache& GetCache()
		{
			static AssetCache s_Cache;
			return s_Cache;
		}

		constexpr std::string_view c_BuiltinPrefix = "Builtin/";

		std::string ToLower(std::string text)
		{
			std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
			return text;
		}

		// A data file's JSON as it's written: with the IDs of the assets it names (AssetDatabase.h).
		Json WithAssetIDs(Json json)
		{
			AssetDatabase::AddAssetIDs(json);
			return json;
		}

		// A material's custom shader in its file: "Shader" (the .bshader's path), "ShaderValues" (numbers by
		// setting name: one number, true or false, or a list of 2 to 4) and "ShaderTextures" (paths by name).
		void WriteMaterialShader(const Material& material, Json& json)
		{
			if (material.ShaderPath.empty())
				return;
			json["Shader"] = material.ShaderPath;
			const ShaderDescription* description = material.GetShader() ? &material.GetShader()->GetDescription() : nullptr;
			Json values = Json::object();
			for (const auto& [name, value] : material.GetShaderValues())
			{
				// A name the shader hasn't got (or a shader that can't be read) keeps all four numbers.
				const ShaderSetting* setting = description ? description->FindSetting(name) : nullptr;
				const uint32_t components = setting ? setting->GetComponentCount() : 4;
				if (setting && setting->Type == ShaderSettingType::Bool)
					values[name] = value.x != 0.0f;
				else if (components == 1)
					values[name] = value.x;
				else
				{
					Json list = Json::array();
					for (uint32_t component = 0; component < components; component++)
						list.push_back(value[static_cast<glm::length_t>(component)]);
					values[name] = std::move(list);
				}
			}
			if (!values.empty())
				json["ShaderValues"] = std::move(values);
			Json textures = Json::object();
			for (const auto& [name, texture] : material.GetShaderTextures())
				textures[name] = texture.Path;
			if (!textures.empty())
				json["ShaderTextures"] = std::move(textures);
		}

		// The use a custom shader's texture is loaded for: a color (sRGB), a normal map or data.
		MaterialTextureUse GetShaderTextureUse(const Material& material, const std::string& name)
		{
			const ShaderSetting* setting = material.GetShader() ? material.GetShader()->GetDescription().FindSetting(name) : nullptr;
			if (setting && setting->Hint == ShaderSettingHint::Color)
				return MaterialTextureUse::Color;
			if (setting && setting->TextureDefault == ShaderTextureDefault::Normal)
				return MaterialTextureUse::Normal;
			return MaterialTextureUse::Data;
		}

		void ReadMaterialShader(const Json& json, Material& material)
		{
			JsonRead(json, "Shader", material.ShaderPath);
			if (material.ShaderPath.empty())
				return;
			material.SetShader(AssetManager::GetShader(material.ShaderPath));
			if (const auto values = json.find("ShaderValues"); values != json.end() && values->is_object())
			{
				for (auto it = values->begin(); it != values->end(); ++it)
				{
					glm::vec4 value(0.0f);
					bool good = true;
					if (it->is_boolean())
						value.x = it->get<bool>() ? 1.0f : 0.0f;
					else if (it->is_number())
						value.x = it->get<float>();
					else if (it->is_array() && it->size() >= 1 && it->size() <= 4)
					{
						for (size_t component = 0; component < it->size() && good; component++)
						{
							good = (*it)[component].is_number();
							if (good)
								value[static_cast<glm::length_t>(component)] = (*it)[component].get<float>();
						}
					}
					else
						good = false;
					if (good && std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z) && std::isfinite(value.w))
						material.SetShaderValue(it.key(), value);
					else
						BW_CORE_WARN("Material '{}': the shader setting '{}' isn't a number, true or false, or a list of 2 to 4 numbers; it reads its default",
							material.GetName(), it.key());
				}
			}
			if (const auto textures = json.find("ShaderTextures"); textures != json.end() && textures->is_object())
			{
				for (auto it = textures->begin(); it != textures->end(); ++it)
				{
					if (!it->is_string() || it->get_ref<const std::string&>().empty())
						continue;
					const std::string& path = it->get_ref<const std::string&>();
					material.SetShaderTexture(it.key(), path, AssetManager::GetMaterialTexture(path, GetShaderTextureUse(material, it.key())));
				}
			}
		}

		void ReportMissing(const std::string& assetPath, const char* kind)
		{
			if (GetCache().ReportedMissing.insert(assetPath).second)
				BW_CORE_ERROR("{} asset '{}' could not be loaded", kind, assetPath);
		}

	}

	const char* AssetTypeToString(AssetType type)
	{
		switch (type)
		{
			case AssetType::None:			return "None";
			case AssetType::Scene:			return "Scene";
			case AssetType::Prefab:			return "Prefab";
			case AssetType::Mesh:			return "Mesh";
			case AssetType::Material:		return "Material";
			case AssetType::Texture:		return "Texture";
			case AssetType::Environment:	return "Environment";
			case AssetType::Audio:			return "Audio";
			case AssetType::Script:			return "Script";
			case AssetType::Font:			return "Font";
			case AssetType::Theme:			return "Theme";
			case AssetType::TileSet:		return "TileSet";
			case AssetType::SpriteFrames:	return "SpriteFrames";
			case AssetType::Timeline:		return "Timeline";
			case AssetType::Terrain:		return "Terrain";
			case AssetType::Effect:			return "Effect";
			case AssetType::Voxels:			return "Voxel Terrain";
			case AssetType::Shader:			return "Shader";
		}
		return "None";
	}

	void AssetManager::SetAssetDirectory(const std::filesystem::path& directory)
	{
		AssetCache& cache = GetCache();
		std::error_code error;
		const std::filesystem::path absolute = std::filesystem::absolute(directory, error);
		if (cache.AssetDirectory != absolute)
		{
			ClearCache();
			cache.AssetDirectory = absolute;
		}
	}

	const std::filesystem::path& AssetManager::GetAssetDirectory()
	{
		return GetCache().AssetDirectory;
	}

	std::filesystem::path AssetManager::GetAbsolutePath(const std::string& assetPath)
	{
		const std::filesystem::path path(reinterpret_cast<const char8_t*>(assetPath.c_str()));
		if (path.is_absolute())
			return path;
		return GetCache().AssetDirectory / path;
	}

	std::string AssetManager::GetAssetPath(const std::filesystem::path& absolutePath)
	{
		return FileSystem::MakeRelativeGenericPath(absolutePath, GetCache().AssetDirectory);
	}

	bool AssetManager::Exists(const std::string& assetPath)
	{
		if (IsBuiltinPath(assetPath))
		{
			const auto& builtins = GetBuiltinMeshPaths();
			return std::find(builtins.begin(), builtins.end(), assetPath) != builtins.end() || assetPath == "Builtin/DefaultMaterial"
				|| GetBuiltinUITheme(assetPath)
				|| std::find(GetBuiltinFontFaces().begin(), GetBuiltinFontFaces().end(), assetPath) != GetBuiltinFontFaces().end();
		}
		return !assetPath.empty() && FileSystem::Exists(GetAbsolutePath(assetPath));
	}

	AssetType AssetManager::GetAssetType(const std::filesystem::path& path)
	{
		const std::string extension = ToLower(path.extension().string());
		if (extension == ".bscene") return AssetType::Scene;
		if (extension == ".bprefab") return AssetType::Prefab;
		if (extension == ".gltf" || extension == ".glb") return AssetType::Mesh;
		if (extension == ".bmat") return AssetType::Material;
		if (extension == ".png" || extension == ".jpg" || extension == ".jpeg" || extension == ".tga" || extension == ".bmp" || extension == ".exr")
			return AssetType::Texture;
		if (extension == ".hdr") return AssetType::Environment;
		if (extension == ".wav" || extension == ".mp3" || extension == ".flac" || extension == ".ogg") return AssetType::Audio;
		if (extension == ".forge" || extension == ".py") return AssetType::Script;
		if (extension == ".ttf" || extension == ".otf") return AssetType::Font;
		if (extension == ".btheme") return AssetType::Theme;
		if (extension == ".btileset") return AssetType::TileSet;
		if (extension == ".bspriteframes") return AssetType::SpriteFrames;
		if (extension == ".btimeline") return AssetType::Timeline;
		if (extension == ".bterrain") return AssetType::Terrain;
		if (extension == ".beffect") return AssetType::Effect;
		if (extension == ".bvoxel") return AssetType::Voxels;
		if (extension == ".bshader") return AssetType::Shader;
		return AssetType::None;
	}

	bool AssetManager::CanUseAs(const std::filesystem::path& path, AssetType type)
	{
		const AssetType own = GetAssetType(path);
		if (own == type)
			return true;
		const std::string extension = ToLower(path.extension().string());
		if (type == AssetType::Environment)
			return extension == ".exr";
		if (type == AssetType::Texture)
			return extension == ".hdr";
		return false;
	}

	bool AssetManager::IsBuiltinPath(std::string_view assetPath)
	{
		return assetPath.rfind(c_BuiltinPrefix, 0) == 0;
	}

	const std::vector<std::string>& AssetManager::GetBuiltinMeshPaths()
	{
		static const std::vector<std::string> s_Paths = {
			"Builtin/Cube", "Builtin/Sphere", "Builtin/Plane", "Builtin/Capsule", "Builtin/Cylinder", "Builtin/Cone", "Builtin/Quad",
		};
		return s_Paths;
	}

	Ref<Mesh> AssetManager::GetMesh(const std::string& assetPath)
	{
		if (assetPath.empty())
			return nullptr;

		AssetCache& cache = GetCache();
		if (RuntimeMeshes::IsPath(assetPath))
		{
			if (const Ref<RuntimeMesh> runtime = RuntimeMeshes::Find(assetPath))
				return runtime->GetMesh();
			if (cache.ReportedMissing.insert(assetPath).second)
				BW_CORE_ERROR("No script has made the mesh '{}' (Mesh(\"{}\") makes it), or it was removed",
					assetPath, assetPath.substr(RuntimeMeshes::PathPrefix.size(), assetPath.size() - RuntimeMeshes::PathPrefix.size() - 4));
			return nullptr;
		}
		auto it = cache.Meshes.find(assetPath);
		if (it != cache.Meshes.end())
			return it->second;

		Ref<Mesh> mesh;
		// A file Preload couldn't load was tried already, and the log says why.
		const bool failedPreload = cache.FailedPreloads.erase(assetPath) > 0;
		if (!failedPreload && IsBuiltinPath(assetPath))
		{
			const std::string_view name = std::string_view(assetPath).substr(c_BuiltinPrefix.size());
			for (uint8_t i = 0; i <= static_cast<uint8_t>(PrimitiveMesh::Quad); i++)
			{
				const PrimitiveMesh primitive = static_cast<PrimitiveMesh>(i);
				if (name == PrimitiveMeshToString(primitive))
					mesh = Renderer::GetPrimitiveMesh(primitive);
			}
		}
		else if (!failedPreload && GetAssetType(assetPath) == AssetType::Mesh)
		{
			mesh = MeshImporter::ImportGLTF(GetAbsolutePath(assetPath), GetMeshImportSettings(assetPath));
		}

		if (!mesh)
		{
			ReportMissing(assetPath, "Mesh");
			return nullptr;
		}
		cache.Meshes[assetPath] = mesh;
		return mesh;
	}

	namespace {

		std::string TextureKey(const std::string& assetPath, TextureColorSpace colorSpace)
		{
			return assetPath + (colorSpace == TextureColorSpace::SRGB ? "|srgb" : "|linear");
		}

		// A material texture is kept apart from the same file loaded as a picture: it may be compressed.
		std::string MaterialTextureKey(const std::string& assetPath, MaterialTextureUse use)
		{
			switch (use)
			{
				case MaterialTextureUse::Color:		return assetPath + "|material color";
				case MaterialTextureUse::Normal:	return assetPath + "|material normal";
				default:							return assetPath + "|material data";
			}
		}

		constexpr std::pair<const char*, MaterialTextureUse> c_MaterialMaps[] = {
			{ "AlbedoMap", MaterialTextureUse::Color }, { "NormalMap", MaterialTextureUse::Normal },
			{ "MetallicRoughnessMap", MaterialTextureUse::Data }, { "OcclusionMap", MaterialTextureUse::Data },
			{ "EmissiveMap", MaterialTextureUse::Color }, { "RoughnessMap", MaterialTextureUse::Data },
			{ "MetallicMap", MaterialTextureUse::Data },
		};

	}

	void AssetManager::AddMaterialFileTextures(const std::filesystem::path& absolutePath, std::vector<std::pair<std::string, MaterialTextureUse>>& textures,
		const std::filesystem::path& assetDirectory)
	{
		const std::optional<std::string> text = FileSystem::ReadTextFile(absolutePath);
		if (!text)
			return;
		const Json json = ParseJson(*text);
		if (json.is_discarded() || !json.is_object())
			return;
		for (const auto& [key, use] : c_MaterialMaps)
		{
			std::string path;
			JsonRead(json, key, path);
			if (!path.empty())
				textures.emplace_back(std::move(path), use);
		}

		// The custom shader's textures, used as its settings say (the shader is only read, not compiled).
		const auto shaderTextures = json.find("ShaderTextures");
		if (shaderTextures == json.end() || !shaderTextures->is_object() || shaderTextures->empty())
			return;
		std::string shaderPath;
		JsonRead(json, "Shader", shaderPath);
		ShaderDescription description;
		if (!shaderPath.empty())
		{
			const std::filesystem::path shaderFile = assetDirectory.empty() ? GetAbsolutePath(shaderPath) : assetDirectory / std::filesystem::path(reinterpret_cast<const char8_t*>(shaderPath.c_str()));
			if (const std::optional<std::string> shaderText = FileSystem::ReadTextFile(shaderFile))
				description = CustomShaders::Parse(*shaderText);
		}
		for (auto it = shaderTextures->begin(); it != shaderTextures->end(); ++it)
		{
			if (!it->is_string() || it->get_ref<const std::string&>().empty())
				continue;
			const ShaderSetting* setting = description.FindSetting(it.key());
			MaterialTextureUse use = MaterialTextureUse::Data;
			if (setting && setting->Hint == ShaderSettingHint::Color)
				use = MaterialTextureUse::Color;
			else if (setting && setting->TextureDefault == ShaderTextureDefault::Normal)
				use = MaterialTextureUse::Normal;
			textures.emplace_back(it->get<std::string>(), use);
		}
	}

	void AssetManager::Preload(const AssetPreloadList& assets)
	{
		if (!Renderer::IsInitialized())
			return;
		AssetCache& cache = GetCache();

		// One job per file not loaded yet; paths, settings and cache lookups stay on this thread.
		struct Job
		{
			std::string Key;
			std::filesystem::path File;
			bool IsMesh = false;
			MeshImportSettings Settings;
			TextureColorSpace ColorSpace = TextureColorSpace::SRGB;
			std::optional<MaterialTextureUse> MaterialUse;	// A material's texture: imported (TextureImport.h)
			Ref<Mesh> Model;
			Ref<Texture2D> Image;
			DeferredGpuWork GpuWork;
		};
		std::vector<Job> jobs;
		std::unordered_set<std::string> queued;
		for (const std::string& path : assets.Meshes)
		{
			if (path.empty() || IsBuiltinPath(path) || RuntimeMeshes::IsPath(path) || cache.Meshes.contains(path) || cache.FailedPreloads.contains(path)
				|| GetAssetType(path) != AssetType::Mesh || !queued.insert(path).second)
				continue;
			Job& job = jobs.emplace_back();
			job.Key = path;
			job.File = GetAbsolutePath(path);
			job.IsMesh = true;
			job.Settings = GetMeshImportSettings(path);
		}
		const std::vector<std::pair<std::string, TextureColorSpace>>& textures = assets.Textures;
		std::vector<std::pair<std::string, MaterialTextureUse>> materialTextures;
		for (const std::string& path : assets.Materials)
		{
			if (!path.empty() && !IsBuiltinPath(path) && path != "Builtin/DefaultMaterial" && !cache.Materials.contains(path))
				AddMaterialFileTextures(GetAbsolutePath(path), materialTextures);
		}
		for (const auto& [path, use] : materialTextures)
		{
			const std::string key = MaterialTextureKey(path, use);
			// A script's texture has no file; it's made in memory when asked for.
			if (path.empty() || RuntimeTextures::IsPath(path) || cache.Textures.contains(key) || cache.FailedPreloads.contains(key)
				|| !queued.insert(key).second)
				continue;
			Job& job = jobs.emplace_back();
			job.Key = key;
			job.File = GetAbsolutePath(path);
			job.MaterialUse = use;
		}
		for (const auto& [path, colorSpace] : textures)
		{
			const std::string key = TextureKey(path, colorSpace);
			// A script's texture has no file; it's made in memory when asked for.
			if (path.empty() || RuntimeTextures::IsPath(path) || cache.Textures.contains(key) || cache.FailedPreloads.contains(key)
				|| !queued.insert(key).second)
				continue;
			Job& job = jobs.emplace_back();
			job.Key = key;
			job.File = GetAbsolutePath(path);
			job.ColorSpace = colorSpace;
		}
		// A single file loads as fast on this thread when it's asked for.
		if (jobs.size() < 2)
			return;

		// A few files per thread at a time: each holds its decoded images until its GPU work runs, so a
		// scene of many large files never has them all in memory at once.
		const size_t batchSize = 2 * (static_cast<size_t>(JobSystem::GetWorkerCount()) + 1);
		for (size_t first = 0; first < jobs.size(); first += batchSize)
		{
			const size_t count = std::min(batchSize, jobs.size() - first);
			JobSystem::ParallelFor(count, 1, [&jobs, first](size_t begin, size_t end)
			{
				for (size_t i = first + begin; i < first + end; i++)
				{
					Job& job = jobs[i];
					DeferredGpuWork::Scope scope(job.GpuWork);
					try
					{
						if (job.IsMesh)
							job.Model = MeshImporter::ImportGLTF(job.File, job.Settings);
						else if (job.MaterialUse)
							job.Image = TextureImport::LoadMaterialTexture(job.File, *job.MaterialUse);
						else
							job.Image = Texture2D::LoadFromFile(job.File, job.ColorSpace);
					}
					catch (const std::exception& error)
					{
						BW_CORE_ERROR("Failed to load '{}': {}", job.File.string(), error.what());
						job.Model = nullptr;
						job.Image = nullptr;
						// What the failed load recorded points at the objects it made, which are gone with it.
						job.GpuWork.Clear();
					}
				}
			});

			// Buffers and textures are made here, file by file, in the order each file asked for them.
			for (size_t i = first; i < first + count; i++)
			{
				Job& job = jobs[i];
				job.GpuWork.Run();
				if (job.IsMesh && job.Model)
					cache.Meshes[job.Key] = std::move(job.Model);
				else if (!job.IsMesh && job.Image && job.Image->GetHandle())
					cache.Textures[job.Key] = std::move(job.Image);
				else
					cache.FailedPreloads.insert(job.Key);
			}
		}
	}

	MeshImportSettings AssetManager::GetMeshImportSettings(const std::string& assetPath)
	{
		if (std::optional<MeshImportSettings> settings = MeshImportSettings::Load(GetAbsolutePath(assetPath)))
			return *settings;
		MeshImportSettings defaults;
		defaults.Front = GetCache().DefaultModelFront;
		return defaults;
	}

	void AssetManager::SetDefaultModelFront(ModelFront front)
	{
		AssetCache& cache = GetCache();
		if (cache.DefaultModelFront == front)
			return;
		// Models already loaded were turned by the old default.
		cache.DefaultModelFront = front;
		cache.Meshes.clear();
	}

	ModelFront AssetManager::GetDefaultModelFront()
	{
		return GetCache().DefaultModelFront;
	}

	Ref<Material> AssetManager::GetMaterial(const std::string& assetPath)
	{
		if (assetPath.empty())
			return nullptr;

		AssetCache& cache = GetCache();
		auto it = cache.Materials.find(assetPath);
		if (it != cache.Materials.end())
			return it->second;

		Ref<Material> material;
		if (assetPath == "Builtin/DefaultMaterial")
			material = CreateRef<Material>("Default");
		else
			material = LoadMaterialFile(GetAbsolutePath(assetPath));

		if (!material)
		{
			ReportMissing(assetPath, "Material");
			return nullptr;
		}
		cache.Materials[assetPath] = material;
		return material;
	}

	Ref<CustomShader> AssetManager::GetShader(const std::string& assetPath)
	{
		if (assetPath.empty())
			return nullptr;
		AssetCache& cache = GetCache();
		if (auto it = cache.Shaders.find(assetPath); it != cache.Shaders.end())
			return it->second;
		Ref<CustomShader> shader = CustomShader::Load(assetPath);
		if (!shader->IsReady() && cache.ReportedMissing.insert(assetPath).second)
		{
			for (const std::string& error : shader->GetErrors())
				BW_CORE_ERROR("{}", error);
		}
		cache.Shaders[assetPath] = shader;
		return shader;
	}

	Ref<CustomShader> AssetManager::ReloadShader(const std::string& assetPath)
	{
		if (assetPath.empty())
			return nullptr;
		AssetCache& cache = GetCache();
		Ref<CustomShader> shader = CustomShader::Load(assetPath);
		for (const std::string& error : shader->GetErrors())
			BW_CORE_ERROR("{}", error);
		// The loaded shader takes on the new code in place, reaching materials scripts made and copies too.
		if (const auto loaded = cache.Shaders.find(assetPath); loaded != cache.Shaders.end() && loaded->second)
		{
			loaded->second->TakeFrom(*shader);
			shader = loaded->second;
		}
		cache.Shaders[assetPath] = shader;
		cache.ReportedMissing.erase(assetPath);
		for (const auto& [path, material] : cache.Materials)
		{
			if (!material || material->ShaderPath != assetPath)
				continue;
			material->SetShader(shader);
			const std::map<std::string, Material::ShaderTexture> textures = material->GetShaderTextures();
			for (const auto& [name, texture] : textures)
				material->SetShaderTexture(name, texture.Path, GetMaterialTexture(texture.Path, GetShaderTextureUse(*material, name)));
		}
		return shader;
	}

	Ref<Texture2D> AssetManager::GetRuntimeTexture(const std::string& assetPath, TextureColorSpace colorSpace)
	{
		const Ref<RuntimeTexture> runtime = RuntimeTextures::Find(assetPath);
		if (!runtime)
		{
			if (GetCache().ReportedMissing.insert(assetPath).second)
				BW_CORE_ERROR("No script has made the texture '{}' (Texture(\"{}\", width, height) makes it), or it was removed",
					assetPath, assetPath.substr(RuntimeTextures::PathPrefix.size(), assetPath.size() - RuntimeTextures::PathPrefix.size() - 4));
			return nullptr;
		}
		return runtime->GetTexture(colorSpace);
	}

	Ref<Texture2D> AssetManager::GetTexture(const std::string& assetPath, TextureColorSpace colorSpace)
	{
		if (assetPath.empty())
			return nullptr;
		if (RuntimeTextures::IsPath(assetPath))
			return GetRuntimeTexture(assetPath, colorSpace);

		AssetCache& cache = GetCache();
		const std::string key = TextureKey(assetPath, colorSpace);
		auto it = cache.Textures.find(key);
		if (it != cache.Textures.end())
			return it->second;

		Ref<Texture2D> texture = cache.FailedPreloads.erase(key) ? nullptr : Texture2D::LoadFromFile(GetAbsolutePath(assetPath), colorSpace);
		if (!texture)
		{
			ReportMissing(assetPath, "Texture");
			return nullptr;
		}
		cache.Textures[key] = texture;
		return texture;
	}

	Ref<Texture2D> AssetManager::GetMaterialTexture(const std::string& assetPath, MaterialTextureUse use)
	{
		if (assetPath.empty())
			return nullptr;
		// A script's texture changes as the game runs, so it's never imported: it's used as it is.
		if (RuntimeTextures::IsPath(assetPath))
			return GetRuntimeTexture(assetPath, TextureImport::GetColorSpace(use));
		AssetCache& cache = GetCache();
		const std::string key = MaterialTextureKey(assetPath, use);
		if (auto it = cache.Textures.find(key); it != cache.Textures.end())
			return it->second;
		Ref<Texture2D> texture = cache.FailedPreloads.erase(key) ? nullptr : TextureImport::LoadMaterialTexture(GetAbsolutePath(assetPath), use);
		if (!texture)
		{
			ReportMissing(assetPath, "Texture");
			return nullptr;
		}
		cache.Textures[key] = texture;
		return texture;
	}

	Ref<Environment> AssetManager::GetEnvironment(const std::string& assetPath)
	{
		if (assetPath.empty())
			return nullptr;

		AssetCache& cache = GetCache();
		auto it = cache.Environments.find(assetPath);
		if (it != cache.Environments.end())
			return it->second;

		Ref<Environment> environment = Environment::LoadFromFile(GetAbsolutePath(assetPath));
		if (!environment)
		{
			ReportMissing(assetPath, "Environment");
			return nullptr;
		}
		cache.Environments[assetPath] = environment;
		return environment;
	}

	void AssetManager::RegisterMaterial(const std::string& assetPath, const Ref<Material>& material)
	{
		GetCache().Materials[assetPath] = material;
	}

	bool AssetManager::HasMaterial(const std::string& assetPath)
	{
		return GetCache().Materials.contains(assetPath);
	}

	bool AssetManager::IsScriptMaterialPath(std::string_view assetPath)
	{
		return assetPath.starts_with("Runtime/");
	}

	bool AssetManager::SaveMaterial(const Ref<Material>& material, const std::string& assetPath)
	{
		if (!material || assetPath.empty() || IsBuiltinPath(assetPath))
			return false;

		const MaterialProperties& properties = material->GetProperties();
		Json json;
		json["Name"] = material->GetName();
		json["AlbedoColor"] = properties.AlbedoColor;
		json["Metallic"] = properties.Metallic;
		json["Roughness"] = properties.Roughness;
		json["EmissiveColor"] = properties.EmissiveColor;
		json["EmissiveIntensity"] = properties.EmissiveIntensity;
		json["NormalStrength"] = properties.NormalStrength;
		json["AlphaMode"] = AlphaModeToString(properties.Mode);
		json["AlphaCutoff"] = properties.AlphaCutoff;
		json["DoubleSided"] = properties.DoubleSided;
		json["Unlit"] = properties.Unlit;
		json["CullMargin"] = properties.CullMargin;
		json["TextureFilter"] = TextureFilterToString(properties.Filter);
		json["WrapU"] = TextureWrapToString(properties.WrapU);
		json["WrapV"] = TextureWrapToString(properties.WrapV);
		json["UVTiling"] = properties.UVTiling;
		json["UVOffset"] = properties.UVOffset;
		// The UV map each texture uses, written only for textures off the first map.
		Json uvMaps = Json::object();
		for (size_t texture = 0; texture < c_MaterialTextureCount; texture++)
		{
			if (properties.UVMaps[texture] != 0)
				uvMaps[MaterialTextureToString(static_cast<MaterialTexture>(texture))] = properties.UVMaps[texture];
		}
		if (!uvMaps.empty())
			json["UVMaps"] = uvMaps;
		json["AlbedoMap"] = material->AlbedoMapPath;
		json["NormalMap"] = material->NormalMapPath;
		json["MetallicRoughnessMap"] = material->MetallicRoughnessMapPath;
		json["OcclusionMap"] = material->OcclusionMapPath;
		json["RoughnessMap"] = material->RoughnessMapPath;
		json["MetallicMap"] = material->MetallicMapPath;
		json["EmissiveMap"] = material->EmissiveMapPath;
		WriteMaterialShader(*material, json);
		AssetDatabase::AddAssetIDs(json);

		if (!FileSystem::WriteTextFile(GetAbsolutePath(assetPath), json.dump(1, '\t')))
		{
			BW_CORE_ERROR("Failed to save material '{}'", assetPath);
			return false;
		}
		GetCache().Materials[assetPath] = material;
		GetCache().ReportedMissing.erase(assetPath);
		return true;
	}

	Ref<Material> AssetManager::LoadMaterialFile(const std::filesystem::path& absolutePath)
	{
		const std::optional<std::string> text = FileSystem::ReadTextFile(absolutePath);
		if (!text)
			return nullptr;

		Json json = ParseJson(*text);
		if (json.is_discarded() || !json.is_object())
		{
			BW_CORE_ERROR("Material file '{}' is not valid JSON", absolutePath.string());
			return nullptr;
		}
		AssetDatabase::ResolveMovedAssets(json, absolutePath.filename().string());

		Ref<Material> material = CreateRef<Material>(absolutePath.stem().string());
		std::string name = material->GetName();
		JsonRead(json, "Name", name);
		material->SetName(name);

		MaterialProperties properties;
		JsonRead(json, "AlbedoColor", properties.AlbedoColor);
		JsonRead(json, "Metallic", properties.Metallic);
		JsonRead(json, "Roughness", properties.Roughness);
		JsonRead(json, "EmissiveColor", properties.EmissiveColor);
		JsonRead(json, "EmissiveIntensity", properties.EmissiveIntensity);
		JsonRead(json, "NormalStrength", properties.NormalStrength);
		JsonRead(json, "AlphaCutoff", properties.AlphaCutoff);
		JsonRead(json, "DoubleSided", properties.DoubleSided);
		JsonRead(json, "Unlit", properties.Unlit);
		JsonRead(json, "CullMargin", properties.CullMargin);
		if (!std::isfinite(properties.CullMargin) || properties.CullMargin < 0.0f || properties.CullMargin > Material::MaxCullMargin)
		{
			BW_CORE_WARN("Material '{}': its CullMargin is held to 0 to {} meters", material->GetName(), Material::MaxCullMargin);
			properties.CullMargin = std::isfinite(properties.CullMargin) ? std::clamp(properties.CullMargin, 0.0f, Material::MaxCullMargin) : 1.0f;
		}
		JsonRead(json, "UVTiling", properties.UVTiling);
		JsonRead(json, "UVOffset", properties.UVOffset);
		if (const auto uvMaps = json.find("UVMaps"); uvMaps != json.end() && uvMaps->is_object())
		{
			for (size_t texture = 0; texture < c_MaterialTextureCount; texture++)
			{
				int map = 0;
				JsonRead(*uvMaps, MaterialTextureToString(static_cast<MaterialTexture>(texture)), map);
				properties.UVMaps[texture] = static_cast<uint8_t>(std::clamp(map, 0, static_cast<int>(Mesh::MaxUVMaps) - 1));
			}
		}
		std::string alphaMode = "Opaque";
		JsonRead(json, "AlphaMode", alphaMode);
		properties.Mode = AlphaModeFromString(alphaMode);
		// A value this version doesn't know keeps the default, with a word in the log.
		auto readName = [&](const char* key, auto parse, auto& value)
		{
			const auto it = json.find(key);
			if (it == json.end() || !it->is_string())
				return;
			const std::string valueText = it->template get<std::string>();
			if (const auto parsed = parse(valueText))
				value = *parsed;
			else
				BW_CORE_WARN("Material '{}': unknown {} '{}', using the default", material->GetName(), key, valueText);
		};
		readName("TextureFilter", TextureFilterFromString, properties.Filter);
		readName("WrapU", TextureWrapFromString, properties.WrapU);
		readName("WrapV", TextureWrapFromString, properties.WrapV);
		material->SetProperties(properties);

		JsonRead(json, "AlbedoMap", material->AlbedoMapPath);
		JsonRead(json, "NormalMap", material->NormalMapPath);
		JsonRead(json, "MetallicRoughnessMap", material->MetallicRoughnessMapPath);
		JsonRead(json, "OcclusionMap", material->OcclusionMapPath);
		JsonRead(json, "EmissiveMap", material->EmissiveMapPath);
		JsonRead(json, "RoughnessMap", material->RoughnessMapPath);
		JsonRead(json, "MetallicMap", material->MetallicMapPath);

		material->SetAlbedoMap(GetMaterialTexture(material->AlbedoMapPath, MaterialTextureUse::Color));
		material->SetNormalMap(GetMaterialTexture(material->NormalMapPath, MaterialTextureUse::Normal));
		material->SetMetallicRoughnessMap(GetMaterialTexture(material->MetallicRoughnessMapPath, MaterialTextureUse::Data));
		material->SetOcclusionMap(GetMaterialTexture(material->OcclusionMapPath, MaterialTextureUse::Data));
		material->SetEmissiveMap(GetMaterialTexture(material->EmissiveMapPath, MaterialTextureUse::Color));
		material->SetRoughnessMap(GetMaterialTexture(material->RoughnessMapPath, MaterialTextureUse::Data));
		material->SetMetallicMap(GetMaterialTexture(material->MetallicMapPath, MaterialTextureUse::Data));
		ReadMaterialShader(json, *material);
		return material;
	}

	std::filesystem::path AssetManager::GetDefaultFontFile()
	{
		return Platform::GetExecutableDirectory() / "Resources" / "Fonts" / "Inter" / "Inter-Regular.ttf";
	}

	const std::vector<std::string>& AssetManager::GetBuiltinFontFaces()
	{
		static const std::vector<std::string> c_Faces { "Builtin/Inter-Bold.ttf", "Builtin/Inter-Italic.ttf", "Builtin/Inter-BoldItalic.ttf" };
		return c_Faces;
	}

	Ref<Font> AssetManager::GetFont(const std::string& assetPath)
	{
		AssetCache& cache = GetCache();
		auto it = cache.Fonts.find(assetPath);
		if (it != cache.Fonts.end())
			return it->second;

		const auto& faces = GetBuiltinFontFaces();
		const bool builtinFace = std::find(faces.begin(), faces.end(), assetPath) != faces.end();
		const std::filesystem::path file = assetPath.empty() ? GetDefaultFontFile()
			: builtinFace ? GetDefaultFontFile().parent_path() / std::filesystem::path(assetPath).filename()
			: GetAbsolutePath(assetPath);
		Ref<Font> font = Font::LoadFromFile(file);
		if (!font)
		{
			ReportMissing(assetPath.empty() ? std::string("(built-in font)") : assetPath, "Font");
			// Fall back to the built-in font, so text stays readable while a font is missing.
			if (!assetPath.empty())
				font = GetFont("");
			if (!font)
				return nullptr;
		}
		cache.Fonts[assetPath] = font;
		return font;
	}

	Ref<const UITheme> AssetManager::GetUITheme(const std::string& assetPath)
	{
		static const Ref<const UITheme> c_Default = CreateRef<const UITheme>(GetDefaultUITheme());
		if (assetPath.empty() || assetPath == c_DefaultUIThemePath)
			return c_Default;
		// The other built-in themes, each made once.
		static const std::map<std::string, Ref<const UITheme>> c_Builtins = []()
		{
			std::map<std::string, Ref<const UITheme>> builtins;
			for (const std::string& path : GetBuiltinUIThemePaths())
				builtins[path] = CreateRef<const UITheme>(*GetBuiltinUITheme(path));
			return builtins;
		}();
		if (auto it = c_Builtins.find(assetPath); it != c_Builtins.end())
			return it->second;

		AssetCache& cache = GetCache();
		if (auto it = cache.Themes.find(assetPath); it != cache.Themes.end())
			return it->second;
		std::string error;
		std::optional<UITheme> theme = LoadUITheme(GetAbsolutePath(assetPath), &error);
		if (!theme)
		{
			BW_CORE_WARN("{}", error);
			ReportMissing(assetPath, "Theme");
		}
		Ref<const UITheme> result = theme ? CreateRef<const UITheme>(std::move(*theme)) : c_Default;
		cache.Themes[assetPath] = result;
		return result;
	}

	Ref<TileSet> AssetManager::GetTileSet(const std::string& assetPath)
	{
		if (assetPath.empty())
			return nullptr;

		AssetCache& cache = GetCache();
		auto it = cache.TileSets.find(assetPath);
		if (it != cache.TileSets.end())
			return it->second;

		Ref<TileSet> tileSet = LoadTileSetFile(GetAbsolutePath(assetPath));
		if (!tileSet)
		{
			ReportMissing(assetPath, "TileSet");
			return nullptr;
		}
		cache.TileSets[assetPath] = tileSet;
		return tileSet;
	}

	Ref<TileSet> AssetManager::FindLoadedTileSet(const std::string& assetPath)
	{
		const AssetCache& cache = GetCache();
		auto it = cache.TileSets.find(assetPath);
		return it != cache.TileSets.end() ? it->second : nullptr;
	}

	bool AssetManager::SaveTileSet(const Ref<TileSet>& tileSet, const std::string& assetPath)
	{
		if (!tileSet || assetPath.empty() || IsBuiltinPath(assetPath))
			return false;
		if (!FileSystem::WriteTextFile(GetAbsolutePath(assetPath), WithAssetIDs(tileSet->ToJson()).dump(1, '\t')))
		{
			BW_CORE_ERROR("Failed to save tileset '{}'", assetPath);
			return false;
		}
		GetCache().TileSets[assetPath] = tileSet;
		GetCache().ReportedMissing.erase(assetPath);
		return true;
	}

	Ref<TileSet> AssetManager::LoadTileSetFile(const std::filesystem::path& absolutePath)
	{
		const std::optional<std::string> text = FileSystem::ReadTextFile(absolutePath);
		if (!text)
			return nullptr;
		Json json = ParseJson(*text);
		if (json.is_discarded() || !json.is_object())
		{
			BW_CORE_ERROR("TileSet file '{}' is not valid JSON", absolutePath.string());
			return nullptr;
		}
		AssetDatabase::ResolveMovedAssets(json, absolutePath.filename().string());
		JsonReadIssues issues;
		Ref<TileSet> tileSet = TileSet::FromJson(json);
		if (!issues.IsEmpty())
		{
			std::string keys;
			for (const JsonReadIssues::Issue& issue : issues.GetIssues())
				keys += (keys.empty() ? "" : ", ") + issue.Key;
			BW_CORE_WARN("TileSet '{}': unusable values for {}; they keep their defaults", absolutePath.filename().string(), keys);
		}
		return tileSet;
	}

	Ref<TerrainData> AssetManager::GetTerrain(const std::string& assetPath)
	{
		if (assetPath.empty())
			return nullptr;

		AssetCache& cache = GetCache();
		auto it = cache.Terrains.find(assetPath);
		if (it != cache.Terrains.end())
			return it->second;

		Ref<TerrainData> terrain = LoadTerrainFile(GetAbsolutePath(assetPath));
		if (!terrain)
		{
			ReportMissing(assetPath, "Terrain");
			return nullptr;
		}
		cache.Terrains[assetPath] = terrain;
		return terrain;
	}

	Ref<TerrainData> AssetManager::FindLoadedTerrain(const std::string& assetPath)
	{
		const AssetCache& cache = GetCache();
		auto it = cache.Terrains.find(assetPath);
		return it != cache.Terrains.end() ? it->second : nullptr;
	}

	bool AssetManager::SaveTerrain(const Ref<TerrainData>& terrain, const std::string& assetPath)
	{
		if (!terrain || assetPath.empty() || IsBuiltinPath(assetPath))
			return false;
		const std::vector<uint8_t> bytes = terrain->Serialize();
		if (!FileSystem::WriteBinaryFile(GetAbsolutePath(assetPath), bytes.data(), bytes.size()))
		{
			BW_CORE_ERROR("Failed to save terrain '{}'", assetPath);
			return false;
		}
		GetCache().Terrains[assetPath] = terrain;
		GetCache().ReportedMissing.erase(assetPath);
		return true;
	}

	Ref<TerrainData> AssetManager::LoadTerrainFile(const std::filesystem::path& absolutePath)
	{
		const Buffer file = FileSystem::ReadBinaryFile(absolutePath);
		if (!file)
			return nullptr;
		std::string error;
		Ref<TerrainData> terrain = TerrainData::Deserialize(std::span<const uint8_t>(file.Data(), file.Size()), error);
		if (!terrain)
			BW_CORE_ERROR("Terrain file '{}' can't be loaded: {}", absolutePath.filename().string(), error);
		return terrain;
	}

	Ref<VoxelData> AssetManager::GetVoxels(const std::string& assetPath)
	{
		if (assetPath.empty())
			return nullptr;
		AssetCache& cache = GetCache();
		auto it = cache.Voxels.find(assetPath);
		if (it != cache.Voxels.end())
			return it->second;
		Ref<VoxelData> voxels = LoadVoxelsFile(GetAbsolutePath(assetPath));
		if (!voxels)
		{
			ReportMissing(assetPath, "Voxel terrain");
			return nullptr;
		}
		cache.Voxels[assetPath] = voxels;
		return voxels;
	}

	bool AssetManager::SaveVoxels(const Ref<VoxelData>& voxels, const std::string& assetPath)
	{
		if (!voxels || assetPath.empty() || IsBuiltinPath(assetPath))
			return false;
		const std::vector<uint8_t> bytes = voxels->Serialize();
		if (!FileSystem::WriteBinaryFile(GetAbsolutePath(assetPath), bytes.data(), bytes.size()))
		{
			BW_CORE_ERROR("Failed to save voxel terrain '{}'", assetPath);
			return false;
		}
		GetCache().Voxels[assetPath] = voxels;
		GetCache().ReportedMissing.erase(assetPath);
		return true;
	}

	Ref<VoxelData> AssetManager::LoadVoxelsFile(const std::filesystem::path& absolutePath)
	{
		const Buffer file = FileSystem::ReadBinaryFile(absolutePath);
		if (!file)
			return nullptr;
		std::string error;
		Ref<VoxelData> voxels = VoxelData::Deserialize(std::span<const uint8_t>(file.Data(), file.Size()), error);
		if (!voxels)
			BW_CORE_ERROR("Voxel terrain file '{}' can't be loaded: {}", absolutePath.filename().string(), error);
		return voxels;
	}

	Ref<SpriteFrames> AssetManager::GetSpriteFrames(const std::string& assetPath)
	{
		if (assetPath.empty())
			return nullptr;

		AssetCache& cache = GetCache();
		auto it = cache.SpriteFrameSets.find(assetPath);
		if (it != cache.SpriteFrameSets.end())
			return it->second;

		Ref<SpriteFrames> frames = LoadSpriteFramesFile(GetAbsolutePath(assetPath));
		if (!frames)
		{
			ReportMissing(assetPath, "SpriteFrames");
			return nullptr;
		}
		cache.SpriteFrameSets[assetPath] = frames;
		return frames;
	}

	Ref<SpriteFrames> AssetManager::FindLoadedSpriteFrames(const std::string& assetPath)
	{
		const AssetCache& cache = GetCache();
		auto it = cache.SpriteFrameSets.find(assetPath);
		return it != cache.SpriteFrameSets.end() ? it->second : nullptr;
	}

	bool AssetManager::SaveSpriteFrames(const Ref<SpriteFrames>& frames, const std::string& assetPath)
	{
		if (!frames || assetPath.empty() || IsBuiltinPath(assetPath))
			return false;
		if (!FileSystem::WriteTextFile(GetAbsolutePath(assetPath), WithAssetIDs(frames->ToJson()).dump(1, '\t')))
		{
			BW_CORE_ERROR("Failed to save sprite frames '{}'", assetPath);
			return false;
		}
		GetCache().SpriteFrameSets[assetPath] = frames;
		GetCache().ReportedMissing.erase(assetPath);
		return true;
	}

	Ref<SpriteFrames> AssetManager::LoadSpriteFramesFile(const std::filesystem::path& absolutePath)
	{
		const std::optional<std::string> text = FileSystem::ReadTextFile(absolutePath);
		if (!text)
			return nullptr;
		Json json = ParseJson(*text);
		if (json.is_discarded() || !json.is_object())
		{
			BW_CORE_ERROR("Sprite frames file '{}' is not valid JSON", absolutePath.string());
			return nullptr;
		}
		AssetDatabase::ResolveMovedAssets(json, absolutePath.filename().string());
		JsonReadIssues issues;
		Ref<SpriteFrames> frames = SpriteFrames::FromJson(json);
		if (!issues.IsEmpty())
		{
			std::string keys;
			for (const JsonReadIssues::Issue& issue : issues.GetIssues())
				keys += (keys.empty() ? "" : ", ") + issue.Key;
			BW_CORE_WARN("Sprite frames '{}': unusable values for {}; they keep their defaults or are left out", absolutePath.filename().string(), keys);
		}
		return frames;
	}

	Ref<Timeline> AssetManager::GetTimeline(const std::string& assetPath)
	{
		if (assetPath.empty())
			return nullptr;

		AssetCache& cache = GetCache();
		auto it = cache.Timelines.find(assetPath);
		if (it != cache.Timelines.end())
			return it->second;

		Ref<Timeline> timeline = LoadTimelineFile(GetAbsolutePath(assetPath));
		if (!timeline)
		{
			ReportMissing(assetPath, "Timeline");
			return nullptr;
		}
		cache.Timelines[assetPath] = timeline;
		return timeline;
	}

	Ref<Timeline> AssetManager::FindLoadedTimeline(const std::string& assetPath)
	{
		const AssetCache& cache = GetCache();
		auto it = cache.Timelines.find(assetPath);
		return it != cache.Timelines.end() ? it->second : nullptr;
	}

	bool AssetManager::SaveTimeline(const Ref<Timeline>& timeline, const std::string& assetPath)
	{
		if (!timeline || assetPath.empty() || IsBuiltinPath(assetPath))
			return false;
		if (!FileSystem::WriteTextFile(GetAbsolutePath(assetPath), WithAssetIDs(timeline->ToJson()).dump(1, '\t')))
		{
			BW_CORE_ERROR("Failed to save timeline '{}'", assetPath);
			return false;
		}
		GetCache().Timelines[assetPath] = timeline;
		GetCache().ReportedMissing.erase(assetPath);
		return true;
	}

	Ref<Timeline> AssetManager::LoadTimelineFile(const std::filesystem::path& absolutePath)
	{
		const std::optional<std::string> text = FileSystem::ReadTextFile(absolutePath);
		if (!text)
			return nullptr;
		Json json = ParseJson(*text);
		if (json.is_discarded() || !json.is_object())
		{
			BW_CORE_ERROR("Timeline file '{}' is not valid JSON", absolutePath.string());
			return nullptr;
		}
		AssetDatabase::ResolveMovedAssets(json, absolutePath.filename().string());
		JsonReadIssues issues;
		Ref<Timeline> timeline = Timeline::FromJson(json);
		if (!issues.IsEmpty())
		{
			std::string keys;
			for (const JsonReadIssues::Issue& issue : issues.GetIssues())
				keys += (keys.empty() ? "" : ", ") + issue.Key;
			BW_CORE_WARN("Timeline '{}': unusable values for {}; they keep their defaults or are left out", absolutePath.filename().string(), keys);
		}
		return timeline;
	}

	Ref<Effect> AssetManager::GetEffect(const std::string& assetPath)
	{
		if (assetPath.empty())
			return nullptr;

		AssetCache& cache = GetCache();
		auto it = cache.Effects.find(assetPath);
		if (it != cache.Effects.end())
			return it->second;

		Ref<Effect> effect = LoadEffectFile(GetAbsolutePath(assetPath));
		if (!effect)
		{
			ReportMissing(assetPath, "Effect");
			return nullptr;
		}
		cache.Effects[assetPath] = effect;
		return effect;
	}

	Ref<Effect> AssetManager::FindLoadedEffect(const std::string& assetPath)
	{
		const AssetCache& cache = GetCache();
		auto it = cache.Effects.find(assetPath);
		return it != cache.Effects.end() ? it->second : nullptr;
	}

	bool AssetManager::SaveEffect(const Ref<Effect>& effect, const std::string& assetPath)
	{
		if (!effect || assetPath.empty() || IsBuiltinPath(assetPath))
			return false;
		if (!FileSystem::WriteTextFile(GetAbsolutePath(assetPath), WithAssetIDs(effect->ToJson()).dump(1, '\t')))
		{
			BW_CORE_ERROR("Failed to save effect '{}'", assetPath);
			return false;
		}
		GetCache().Effects[assetPath] = effect;
		GetCache().ReportedMissing.erase(assetPath);
		return true;
	}

	Ref<Effect> AssetManager::LoadEffectFile(const std::filesystem::path& absolutePath)
	{
		const std::optional<std::string> text = FileSystem::ReadTextFile(absolutePath);
		if (!text)
			return nullptr;
		Json json = ParseJson(*text);
		if (json.is_discarded() || !json.is_object())
		{
			BW_CORE_ERROR("Effect file '{}' is not valid JSON", absolutePath.string());
			return nullptr;
		}
		AssetDatabase::ResolveMovedAssets(json, absolutePath.filename().string());
		JsonReadIssues issues;
		Ref<Effect> effect = Effect::FromJson(json);
		if (!effect)
		{
			BW_CORE_ERROR("Effect file '{}' has no layers list (Entities)", absolutePath.filename().string());
			return nullptr;
		}
		if (!issues.IsEmpty())
			BW_CORE_WARN("Effect '{}': its Length is unusable; it was held to {} to {} seconds", absolutePath.filename().string(), Effect::MinLength, Effect::MaxLength);
		return effect;
	}

	void AssetManager::Invalidate(const std::string& assetPath)
	{
		AssetCache& cache = GetCache();
		cache.TileSets.erase(assetPath);
		cache.Terrains.erase(assetPath);
		cache.Voxels.erase(assetPath);
		cache.SpriteFrameSets.erase(assetPath);
		cache.Timelines.erase(assetPath);
		cache.Effects.erase(assetPath);
		cache.Shaders.erase(assetPath);
		cache.Fonts.erase(assetPath);
		cache.Themes.erase(assetPath);
		cache.Meshes.erase(assetPath);
		cache.Materials.erase(assetPath);
		cache.Environments.erase(assetPath);
		cache.Textures.erase(assetPath + "|srgb");
		cache.Textures.erase(assetPath + "|linear");
		for (MaterialTextureUse use : { MaterialTextureUse::Color, MaterialTextureUse::Data, MaterialTextureUse::Normal })
			cache.Textures.erase(MaterialTextureKey(assetPath, use));
		cache.ReportedMissing.erase(assetPath);
	}

	void AssetManager::ClearCache()
	{
		AssetCache& cache = GetCache();
		cache.Meshes.clear();
		cache.Materials.clear();
		cache.Textures.clear();
		cache.Environments.clear();
		cache.Fonts.clear();
		cache.Themes.clear();
		cache.TileSets.clear();
		cache.Terrains.clear();
		cache.SpriteFrameSets.clear();
		cache.Timelines.clear();
		cache.Effects.clear();
		cache.Shaders.clear();
		cache.ReportedMissing.clear();
		cache.FailedPreloads.clear();
		RuntimeTextures::Clear();
		RuntimeMeshes::Clear();
	}

}
