#include "bwpch.h"
#include "Bellows/Project/ProjectExporter.h"

#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Asset/AssetPack.h"
#include "Bellows/Asset/ImportCache.h"
#include "Bellows/Asset/MeshImporter.h"
#include "Bellows/Asset/ModelCache.h"
#include "Bellows/Asset/ShaderParameterFiles.h"
#include "Bellows/Asset/TextureImport.h"
#include "Bellows/Core/FileSystem.h"
#include "Bellows/Core/Platform.h"
#include "Bellows/Renderer/CustomShader.h"
#include "Bellows/Scripting/ScriptEngine.h"
#include "Bellows/Serialization/JsonUtils.h"

#include <pybind11/embed.h>

#include <algorithm>
#include <cctype>
#include <functional>
#include <set>
#include <utility>

namespace py = pybind11;

namespace Bellows {

	namespace {

		bool IsEffectComponent(const std::string& name)
		{
			return name == "ParticleEmitter" || name == "Trail" || name == "Beam" || name == "EffectShape" || name == "Decal";
		}

		// The pictures effects draw with, anywhere in a scene's, prefab's or effect's JSON: entities, effect
		// layers and a placed prefab's overrides (a changed Texture, or an added component). Particles, trails,
		// beams, effect shapes and decals import theirs (TextureImport's Effect use), so their imports go in
		// the pack.
		void AddEffectTextures(const Json& json, std::vector<std::string>& textures)
		{
			if (json.is_array())
			{
				for (const Json& item : json)
					AddEffectTextures(item, textures);
				return;
			}
			if (!json.is_object())
				return;
			const auto addTexture = [&textures](const Json& texture)
			{
				if (texture.is_string() && !texture.get<std::string>().empty())
					textures.push_back(texture.get<std::string>());
			};
			// Overrides: { "Component": "Decal", "Key": "Texture", "Value": "..." } and { "AddComponent": "Decal", "Value": {...} }.
			if (auto component = json.find("Component"); component != json.end() && component->is_string() && IsEffectComponent(component->get<std::string>()))
			{
				if (auto key = json.find("Key"); key != json.end() && *key == "Texture")
				{
					if (auto value = json.find("Value"); value != json.end())
						addTexture(*value);
				}
			}
			if (auto component = json.find("AddComponent"); component != json.end() && component->is_string() && IsEffectComponent(component->get<std::string>()))
			{
				if (auto value = json.find("Value"); value != json.end() && value->is_object())
				{
					if (auto texture = value->find("Texture"); texture != value->end())
						addTexture(*texture);
				}
			}
			for (const auto& [key, value] : json.items())
			{
				if (IsEffectComponent(key) && value.is_object())
				{
					if (auto texture = value.find("Texture"); texture != value.end())
						addTexture(*texture);
				}
				AddEffectTextures(value, textures);
			}
		}

		// Plain letters for the accented Latin letters U+00C0 to U+017F ("é" is "e", "ß" is "ss"), so a
		// name keeps its words in a file name every system and tool can handle. "" for × and ÷.
		constexpr const char* c_PlainLatin[] = {
			"A", "A", "A", "A", "A", "A", "AE", "C", "E", "E", "E", "E", "I", "I", "I", "I", "D", "N", "O", "O", "O", "O",
			"O", "", "O", "U", "U", "U", "U", "Y", "Th", "ss", "a", "a", "a", "a", "a", "a", "ae", "c", "e", "e", "e",
			"e", "i", "i", "i", "i", "d", "n", "o", "o", "o", "o", "o", "", "o", "u", "u", "u", "u", "y", "th", "y", "A",
			"a", "A", "a", "A", "a", "C", "c", "C", "c", "C", "c", "C", "c", "D", "d", "D", "d", "E", "e", "E", "e", "E",
			"e", "E", "e", "E", "e", "G", "g", "G", "g", "G", "g", "G", "g", "H", "h", "H", "h", "I", "i", "I", "i", "I",
			"i", "I", "i", "I", "i", "IJ", "ij", "J", "j", "K", "k", "k", "L", "l", "L", "l", "L", "l", "L", "l", "L",
			"l", "N", "n", "N", "n", "N", "n", "n", "N", "n", "O", "o", "O", "o", "O", "o", "OE", "oe", "R", "r", "R",
			"r", "R", "r", "S", "s", "S", "s", "S", "s", "S", "s", "T", "t", "T", "t", "T", "t", "U", "u", "U", "u", "U",
			"u", "U", "u", "U", "u", "U", "u", "W", "w", "Y", "y", "Y", "Z", "z", "Z", "z", "Z", "z", "s"
		};
		constexpr uint32_t c_PlainLatinFirst = 0xC0;

		// Reads one UTF-8 character at 'i' and moves past it; U+FFFD for bytes that aren't valid UTF-8.
		uint32_t NextCodePoint(const std::string& text, size_t& i)
		{
			const unsigned char lead = static_cast<unsigned char>(text[i++]);
			if (lead < 0x80)
				return lead;
			const int extra = lead >= 0xF0 && lead < 0xF5 ? 3 : lead >= 0xE0 ? 2 : lead >= 0xC2 && lead < 0xE0 ? 1 : -1;
			if (extra < 0 || lead >= 0xF5)
				return 0xFFFD;
			uint32_t codePoint = lead & (0x3F >> extra);
			for (int k = 0; k < extra; k++)
			{
				if (i >= text.size() || (static_cast<unsigned char>(text[i]) & 0xC0) != 0x80)
					return 0xFFFD;
				codePoint = (codePoint << 6) | (static_cast<unsigned char>(text[i++]) & 0x3F);
			}
			return codePoint;
		}


		// Standard-library folders a game never needs.
		const std::unordered_set<std::string> c_ExcludedPythonFolders = {
			"test", "tests", "idlelib", "tkinter", "turtledemo", "ensurepip", "site-packages", "dist-packages",
			"__pycache__", "lib2to3", "pydoc_data", "venv",
		};

		bool IsExcluded(const std::filesystem::path& relative)
		{
			for (const auto& part : relative)
			{
				const std::string name = part.string();
				if (c_ExcludedPythonFolders.contains(name) || name.rfind("config-", 0) == 0)
					return true;
			}
			const std::string extension = relative.extension().string();
			return extension == ".pyc" || extension == ".a" || extension == ".exe";
		}

		bool CopyFiltered(const std::filesystem::path& source, const std::filesystem::path& destination,
			const std::function<bool(const std::filesystem::path&)>& exclude, uint64_t& totalBytes)
		{
			std::error_code error;
			for (auto it = std::filesystem::recursive_directory_iterator(source, std::filesystem::directory_options::skip_permission_denied, error);
				it != std::filesystem::recursive_directory_iterator(); it.increment(error))
			{
				if (error)
					return false;
				const std::filesystem::path relative = std::filesystem::relative(it->path(), source, error);
				if (exclude(relative))
				{
					if (it->is_directory(error))
						it.disable_recursion_pending();
					continue;
				}

				const std::filesystem::path target = destination / relative;
				if (it->is_directory(error))
				{
					std::filesystem::create_directories(target, error);
				}
				else if (it->is_regular_file(error))
				{
					std::filesystem::create_directories(target.parent_path(), error);
					std::filesystem::copy_file(it->path(), target, std::filesystem::copy_options::overwrite_existing, error);
					if (error)
					{
						BW_CORE_ERROR("Export: could not copy '{}': {}", it->path().string(), error.message());
						return false;
					}
					totalBytes += it->file_size(error);
				}
			}
			return true;
		}

		bool CopyFile(const std::filesystem::path& source, const std::filesystem::path& destination, uint64_t& totalBytes)
		{
			std::error_code error;
			std::filesystem::create_directories(destination.parent_path(), error);
			std::filesystem::copy_file(source, destination, std::filesystem::copy_options::overwrite_existing, error);
			if (error)
			{
				BW_CORE_ERROR("Export: could not copy '{}' to '{}': {}", source.string(), destination.string(), error.message());
				return false;
			}
			totalBytes += std::filesystem::file_size(destination, error);
			return true;
		}

		// A path inside the assets as the engine names it: relative, with /, in UTF-8 (on Windows too).
		std::string AssetPathOf(const std::filesystem::path& relative)
		{
			const std::u8string text = relative.lexically_normal().generic_u8string();
			return std::string(text.begin(), text.end());
		}

		std::filesystem::path FromAssetPath(const std::string& assetPath)
		{
			return std::filesystem::path(std::u8string(assetPath.begin(), assetPath.end()));
		}

		// Adds a cached import to the pack under its packed name; false when the project has none.
		bool AddImport(AssetPackWriter& writer, const std::filesystem::path& cacheFile, const std::string& packedPath)
		{
			const Buffer bytes = ImportCache::Read(cacheFile);
			if (!bytes)
				return false;
			return writer.AddBytes(packedPath, std::vector<uint8_t>(bytes.Data(), bytes.Data() + bytes.Size()));
		}

		// The game's assets as one pack: every file in the asset folder (but the editor's data and Python's
		// caches), and, when the project has an import cache, the imports of its models and material
		// textures, made now if they weren't yet, so the game loads them as the editor does.
		bool PackAssets(const std::filesystem::path& assets, const std::filesystem::path& packFile, ExportResult& result,
			const std::function<void(const std::string&)>& note, std::string& error)
		{
			AssetPackWriter writer;
			std::vector<std::pair<std::string, std::filesystem::path>> files;
			std::error_code iterateError;
			for (auto it = std::filesystem::recursive_directory_iterator(assets, std::filesystem::directory_options::skip_permission_denied, iterateError);
				it != std::filesystem::recursive_directory_iterator(); it.increment(iterateError))
			{
				if (iterateError)
					break;
				std::error_code fileError;
				const std::filesystem::path relative = std::filesystem::relative(it->path(), assets, fileError);
				const std::string first = relative.begin() != relative.end() ? relative.begin()->string() : std::string();
				if (first == ".bellows" || first == ImportCache::c_PackFolder || relative.filename() == "__pycache__")
				{
					if (it->is_directory(fileError))
						it.disable_recursion_pending();
					continue;
				}
				if (!it->is_regular_file(fileError) || relative.extension() == ".pyc")
					continue;
				const std::string assetPath = AssetPathOf(relative);
				if (!writer.AddFile(assetPath, it->path()))
				{
					note("Warning: '" + assetPath + "' was left out: its name can't be a game file's");
					continue;
				}
				files.emplace_back(assetPath, it->path());
			}
			if (iterateError)
			{
				error = "the asset folder could not be read (" + iterateError.message() + ")";
				return false;
			}

			// Custom shaders, compiled: a game has no compiler, so they're packed whether or not the project
			// has an import cache. One that doesn't compile is left out, and its materials draw without it.
			size_t imports = 0;
			for (const auto& [assetPath, file] : files)
			{
				std::string extension = file.extension().string();
				std::transform(extension.begin(), extension.end(), extension.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
				if (extension != ".bshader")
					continue;
				const Ref<CustomShader> shader = CustomShader::Load(assetPath, file);
				if (!shader->IsReady())
				{
					const std::vector<std::string>& errors = shader->GetErrors();
					note("Warning: the shader '" + assetPath + "' was packed without its compiled code, so what uses it draws without it: "
						+ (errors.empty() ? std::string("it didn't compile") : errors.front()));
					continue;
				}
				if (!writer.AddBytes(ImportCache::GetPackedPath(assetPath, "shader", CustomShaders::c_ImportVersion, CustomShader::GetCacheDetails(), ".bshaderc"),
					CustomShader::SaveCompiled(shader->GetKind(), shader->GetSpirv())))
				{
					error = "the compiled shader '" + assetPath + "' could not be added to the pack";
					return false;
				}
				imports++;
			}
			if (ImportCache::IsEnabled())
			{
				std::set<std::pair<std::string, MaterialTextureUse>> materialTextures;
				for (const auto& [assetPath, file] : files)
				{
					std::string extension = file.extension().string();
					std::transform(extension.begin(), extension.end(), extension.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
					if (extension == ".bmat")
					{
						std::vector<std::pair<std::string, MaterialTextureUse>> textures;
						AssetManager::AddMaterialFileTextures(file, textures, assets);
						for (auto& [texture, use] : textures)
							materialTextures.emplace(AssetPathOf(FromAssetPath(texture)), use);
						continue;
					}
					if (extension == ".bscene" || extension == ".bprefab" || extension == ".beffect")
					{
						// Shaders on sprites and other components keep their textures in the file too.
						const std::optional<std::string> text = FileSystem::ReadTextFile(file);
						const Json json = text ? ParseJson(*text) : Json(Json::value_t::discarded);
						if (json.is_discarded())
							continue;
						std::vector<std::pair<std::string, MaterialTextureUse>> textures;
						ShaderParameterFiles::AddNestedFileTextures(json, assets, textures);
						for (auto& [texture, use] : textures)
							materialTextures.emplace(AssetPathOf(FromAssetPath(texture)), use);
						std::vector<std::string> effectTextures;
						AddEffectTextures(json, effectTextures);
						for (const std::string& texture : effectTextures)
							materialTextures.emplace(AssetPathOf(FromAssetPath(texture)), MaterialTextureUse::Effect);
						continue;
					}
					if (extension != ".glb" && extension != ".gltf")
						continue;
					const MeshImportSettings settings = AssetManager::GetMeshImportSettings(assetPath);
					const std::string details = MeshImporter::GetCacheDetails(settings);
					const std::filesystem::path cacheFile = ImportCache::GetPath(file, "model", ModelCache::c_Version, details, ".bmodel");
					if (!FileSystem::Exists(cacheFile))
						MeshImporter::ImportGLTF(file, settings);
					if (!AddImport(writer, cacheFile, ImportCache::GetPackedPath(assetPath, "model", ModelCache::c_Version, details, ".bmodel")))
						continue;
					imports++;
					// The model's textures, which its cached copy names by image and use.
					const Buffer bytes = ImportCache::Read(cacheFile);
					std::string reason;
					const std::optional<ModelCache::CachedModel> model = ModelCache::Load(std::span<const uint8_t>(bytes.Data(), static_cast<size_t>(bytes.Size())), reason);
					if (!model)
						continue;
					std::set<std::pair<int32_t, MaterialTextureUse>> images;
					for (const ModelCache::CachedMaterial& material : model->Materials)
					{
						for (size_t t = 0; t < ModelCache::c_MaterialTextures.size(); t++)
						{
							if (material.Textures[t].Image >= 0)
								images.emplace(material.Textures[t].Image, ModelCache::GetTextureUse(ModelCache::c_MaterialTextures[t]));
						}
					}
					for (const auto& [image, use] : images)
					{
						const std::string imageDetails = TextureImport::GetCacheDetails(static_cast<uint32_t>(image), use);
						if (AddImport(writer, ImportCache::GetPath(file, "texture", TextureImport::c_Version, imageDetails, ".btex"),
							ImportCache::GetPackedPath(assetPath, "texture", TextureImport::c_Version, imageDetails, ".btex")))
							imports++;
					}
				}
				for (const auto& [assetPath, use] : materialTextures)
				{
					const std::filesystem::path file = assets / FromAssetPath(assetPath);
					if (!FileSystem::Exists(file) || !TextureImport::IsCompressionAllowed(file))
						continue;
					const std::string details = TextureImport::GetCacheDetails(std::nullopt, use);
					const std::filesystem::path cacheFile = ImportCache::GetPath(file, "texture", TextureImport::c_Version, details, ".btex");
					if (!FileSystem::Exists(cacheFile))
					{
						const Buffer picture = FileSystem::ReadBinaryFile(file);
						if (picture)
							TextureImport::ImportImage(picture.Data(), static_cast<size_t>(picture.Size()), file, std::nullopt, use, assetPath);
					}
					if (AddImport(writer, cacheFile, ImportCache::GetPackedPath(assetPath, "texture", TextureImport::c_Version, details, ".btex")))
						imports++;
				}
			}

			uint64_t bytes = 0;
			const size_t fileCount = files.size();
			if (!writer.Finish(packFile, error, &bytes))
				return false;
			result.TotalBytes += bytes;
			note("Assets packed: " + std::to_string(fileCount) + " files"
				+ (imports > 0 ? ", with " + std::to_string(imports) + " imported shaders, textures and models" : std::string()));
			return true;
		}

		struct PythonRuntimeInfo
		{
			std::filesystem::path StandardLibrary;
			std::filesystem::path PlatformLibrary;		// Windows: DLLs folder
			std::vector<std::filesystem::path> SharedLibraries;
			std::string Version;
		};

		bool QueryPythonRuntime(PythonRuntimeInfo& info)
		{
			if (!ScriptEngine::IsInitialized())
				return false;
			try
			{
				py::module_ sysconfig = py::module_::import("sysconfig");
				py::module_ sys = py::module_::import("sys");
				info.StandardLibrary = sysconfig.attr("get_paths")()["stdlib"].cast<std::string>();
				info.Version = py::str(sys.attr("version_info").attr("major")).cast<std::string>() + "."
					+ py::str(sys.attr("version_info").attr("minor")).cast<std::string>();
				const std::filesystem::path prefix = sys.attr("base_prefix").cast<std::string>();
#if defined(BW_PLATFORM_WINDOWS)
				info.PlatformLibrary = prefix / "DLLs";
				// The Python and C++ runtime DLLs sit in the Python installation (development builds)
				// or next to the executable (the downloadable editor, whose Python is bundled).
				std::unordered_set<std::string> found;
				for (const std::filesystem::path& directory : { prefix, Platform::GetExecutableDirectory() })
				{
					std::error_code error;
					for (const auto& entry : std::filesystem::directory_iterator(directory, error))
					{
						const std::string name = entry.path().filename().string();
						const bool runtimeLibrary = name.rfind("python3", 0) == 0 || name.rfind("vcruntime", 0) == 0 || name.rfind("msvcp", 0) == 0;
						if (entry.path().extension() == ".dll" && runtimeLibrary && found.insert(name).second)
							info.SharedLibraries.push_back(entry.path());
					}
				}
#else
				py::object libraryDirectory = sysconfig.attr("get_config_var")("LIBDIR");
				py::object libraryName = sysconfig.attr("get_config_var")("INSTSONAME");
				if (libraryName.is_none())
					libraryName = sysconfig.attr("get_config_var")("LDLIBRARY");
				if (!libraryDirectory.is_none() && !libraryName.is_none())
				{
					// LIBDIR is where Python was built to live; a bundled runtime keeps the library in <prefix>/lib.
					std::filesystem::path library = std::filesystem::path(libraryDirectory.cast<std::string>()) / libraryName.cast<std::string>();
					if (!FileSystem::Exists(library))
						library = prefix / "lib" / libraryName.cast<std::string>();
					info.SharedLibraries.push_back(library);
				}
#endif
				return true;
			}
			catch (const std::exception& exception)
			{
				BW_CORE_ERROR("Export: could not inspect the Python runtime: {}", exception.what());
				return false;
			}
		}

	}

	std::string ProjectExporter::SanitizeName(const std::string& name)
	{
		std::string result;
		for (size_t i = 0; i < name.size();)
		{
			const uint32_t c = NextCodePoint(name, i);
			if (c < 0x80)
			{
				if (std::isalnum(static_cast<int>(c)) || c == '-' || c == '_' || c == ' ')
					result += static_cast<char>(c);
			}
			else if (c >= c_PlainLatinFirst && c - c_PlainLatinFirst < std::size(c_PlainLatin))
			{
				result += c_PlainLatin[c - c_PlainLatinFirst];
			}
		}
		while (!result.empty() && result.back() == ' ')
			result.pop_back();
		while (!result.empty() && result.front() == ' ')
			result.erase(result.begin());
		if (result.empty())
			return "Game";
		// "CON" can't be a folder or program name on Windows, but "CON Game" can.
		if (FileSystem::IsWindowsDeviceName(result))
			result += " Game";
		return result;
	}

	ExportResult ProjectExporter::Export(const Project& project, const ExportOptions& options)
	{
		ExportResult result;
		auto fail = [&result](const std::string& message)
		{
			BW_CORE_ERROR("Export failed: {}", message);
			result.Messages.push_back("Error: " + message);
			result.Success = false;
			return result;
		};
		auto note = [&result](const std::string& message)
		{
			BW_CORE_INFO("Export: {}", message);
			result.Messages.push_back(message);
		};

		if (options.OutputDirectory.empty())
			return fail("No output folder was given");

		std::error_code error;
		const std::filesystem::path output = std::filesystem::absolute(options.OutputDirectory, error);
		const std::filesystem::path projectDirectory = std::filesystem::weakly_canonical(project.GetProjectDirectory(), error);
		const std::string relativeToProject = FileSystem::MakeRelativeGenericPath(output, project.GetAssetDirectory());
		if (!relativeToProject.empty() || std::filesystem::weakly_canonical(output, error) == projectDirectory)
			return fail("The export folder must not be the project folder or inside the asset folder");

		const std::filesystem::path startScene = project.GetAssetDirectory() / project.GetConfig().StartScene;
		if (!FileSystem::Exists(startScene))
			return fail("The start scene '" + project.GetConfig().StartScene + "' does not exist");

		const std::filesystem::path engineDirectory = Platform::GetExecutableDirectory();
		const std::filesystem::path runtime = engineDirectory / ("BellowsRuntime" + Platform::GetExecutableExtension());
		if (!FileSystem::Exists(runtime))
			return fail("The runtime executable was not found next to the editor (" + runtime.string() + ")");

		// Start from a clean folder so no stale files ship.
		for (const char* folder : { "Assets", "Resources", "Shaders", "Python", ScriptEngine::BundledRuntimeFolder })
			std::filesystem::remove_all(output / folder, error);
		std::filesystem::remove(output / (std::string("Assets") + AssetPackExtension), error);
		if (!FileSystem::CreateDirectories(output))
			return fail("Could not create '" + output.string() + "'");

		const std::string gameName = SanitizeName(project.GetConfig().Name);
		result.ExecutablePath = output / (gameName + Platform::GetExecutableExtension());
		if (!CopyFile(runtime, result.ExecutablePath, result.TotalBytes))
			return fail("Could not copy the runtime executable");
#if !defined(BW_PLATFORM_WINDOWS)
		std::filesystem::permissions(result.ExecutablePath,
			std::filesystem::perms::owner_exec | std::filesystem::perms::group_exec | std::filesystem::perms::others_exec,
			std::filesystem::perm_options::add, error);
#endif
		note("Runtime: " + result.ExecutablePath.filename().string());

		auto noExclusions = [](const std::filesystem::path& relative)
		{
			return relative.filename() == "__pycache__" || relative.extension() == ".pyc";
		};
		if (!CopyFiltered(engineDirectory / "Shaders", output / "Shaders", noExclusions, result.TotalBytes))
			return fail("Could not copy shaders");
		if (!CopyFiltered(engineDirectory / "Python", output / "Python", noExclusions, result.TotalBytes))
			return fail("Could not copy the bellows Python package");
		// Text components with no font use the built-in one; its license (OFL.txt) is in the same folder.
		const std::filesystem::path builtinFont = std::filesystem::path("Resources") / "Fonts" / "Inter";
		if (!CopyFiltered(engineDirectory / builtinFont, output / builtinFont, noExclusions, result.TotalBytes))
			return fail("Could not copy the built-in font");

		// The game contains the Bellows runtime, so the engine's Apache-2.0 license and notice and the
		// third-party notices travel with every build. The engine files get a "Bellows-" name so
		// players don't mistake them for the game's own license.
		const std::pair<const char*, const char*> licenseFiles[] = {
			{ "ThirdPartyNotices.md", "ThirdPartyNotices.md" },
			{ "LICENSE", "Bellows-LICENSE.txt" },
			{ "NOTICE", "Bellows-NOTICE.txt" }
		};
		for (const auto& [source, target] : licenseFiles)
		{
			const std::filesystem::path sourcePath = engineDirectory / source;
			if (!FileSystem::Exists(sourcePath))
			{
				note(std::string("Warning: ") + source + " is missing from the engine folder");
				continue;
			}
			std::error_code copyError;
			std::filesystem::copy_file(sourcePath, output / target, std::filesystem::copy_options::overwrite_existing, copyError);
			if (copyError)
				note(std::string("Warning: could not copy ") + source + " (" + copyError.message() + ")");
		}

		std::string packError;
		if (!PackAssets(project.GetAssetDirectory(), output / (std::string("Assets") + AssetPackExtension), result, note, packError))
			return fail("Could not pack the game's assets: " + packError);

		// The exported project file always points at the Assets folder, which the pack beside it stands in for.
		{
			const std::optional<std::string> projectText = FileSystem::ReadTextFile(project.GetProjectFilePath());
			Json json = projectText ? ParseJson(*projectText) : Json();
			if (json.is_discarded() || !json.is_object())
				json = Json::object();
			json["Name"] = project.GetConfig().Name;
			json["StartScene"] = project.GetConfig().StartScene;
			json["AssetDirectory"] = "Assets";
			if (!FileSystem::WriteTextFile(output / (gameName + Project::FileExtension), json.dump(1, '\t')))
				return fail("Could not write the project file");
		}

		if (options.IncludePythonRuntime)
		{
			PythonRuntimeInfo python;
			if (!QueryPythonRuntime(python))
				return fail("The Python runtime could not be located");

#if defined(BW_PLATFORM_WINDOWS)
			const std::filesystem::path pythonHome = output / ScriptEngine::BundledRuntimeFolder;
			if (!CopyFiltered(python.StandardLibrary, pythonHome / "Lib", IsExcluded, result.TotalBytes))
				return fail("Could not copy the Python standard library");
			if (FileSystem::Exists(python.PlatformLibrary)
				&& !CopyFiltered(python.PlatformLibrary, pythonHome / "DLLs", IsExcluded, result.TotalBytes))
				return fail("Could not copy Python extension modules");
			for (const std::filesystem::path& library : python.SharedLibraries)
			{
				if (!CopyFile(library, output / library.filename(), result.TotalBytes))
					return fail("Could not copy " + library.filename().string());
			}
#else
			const std::filesystem::path pythonHome = output / ScriptEngine::BundledRuntimeFolder;
			if (!CopyFiltered(python.StandardLibrary, pythonHome / "lib" / ("python" + python.Version), IsExcluded, result.TotalBytes))
				return fail("Could not copy the Python standard library");
			for (const std::filesystem::path& library : python.SharedLibraries)
			{
				if (!FileSystem::Exists(library))
					return fail("Python library '" + library.string() + "' was not found");
				if (!CopyFile(library, pythonHome / "lib" / library.filename(), result.TotalBytes))
					return fail("Could not copy " + library.filename().string());
			}
#endif
			note("Python " + python.Version + " runtime bundled");
		}

		result.Success = true;
		note(fmt::format("Export complete: {:.1f} MB in '{}'", static_cast<double>(result.TotalBytes) / (1024.0 * 1024.0), output.string()));
		return result;
	}

}
