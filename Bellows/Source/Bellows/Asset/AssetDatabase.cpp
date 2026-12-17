#include "bwpch.h"
#include "Bellows/Asset/AssetDatabase.h"

#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Core/FileSystem.h"

#include <algorithm>
#include <charconv>
#include <set>
#include <unordered_map>

namespace Bellows {

	namespace {

		constexpr const char* c_IDKey = "ID";
		constexpr const char* c_AssetIDsKey = "AssetIDs";

		struct DatabaseState
		{
			std::filesystem::path Directory;		// The asset folder the IDs below were found in
			bool Scanned = false;
			std::unordered_map<uint64_t, std::string> Paths;
		};

		DatabaseState& GetState()
		{
			static DatabaseState s_State;
			// Another project's asset folder: what was found is about the old one.
			if (s_State.Directory != AssetManager::GetAssetDirectory())
			{
				s_State = {};
				s_State.Directory = AssetManager::GetAssetDirectory();
			}
			return s_State;
		}

		std::optional<UUID> ParseID(const Json& value)
		{
			if (!value.is_string())
				return std::nullopt;
			const std::string& text = value.get_ref<const std::string&>();
			uint64_t id = 0;
			const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), id);
			if (error != std::errc() || end != text.data() + text.size() || id == 0)
				return std::nullopt;
			return UUID(id);
		}

		std::string FormatID(UUID id)
		{
			return std::to_string(static_cast<uint64_t>(id));
		}

		// Whether 'value' is 'path', or inside it when it's a folder.
		bool NamesPath(std::string_view value, std::string_view path)
		{
			if (path.empty() || !value.starts_with(path))
				return false;
			return value.size() == path.size() || value[path.size()] == '/';
		}

		// Calls 'visit' on every string in the document but those in its AssetIDs table.
		template<typename JsonType, typename Visit>
		void VisitStrings(JsonType& value, const Visit& visit, bool isRoot = true)
		{
			if (value.is_string())
				visit(value);
			else if (value.is_array())
			{
				for (auto& item : value)
					VisitStrings(item, visit, false);
			}
			else if (value.is_object())
			{
				for (auto it = value.begin(); it != value.end(); ++it)
				{
					if (isRoot && it.key() == c_AssetIDsKey)
						continue;
					VisitStrings(it.value(), visit, false);
				}
			}
		}

		// Strings that could be asset paths: short, one line, with a file type.
		bool LooksLikeAssetPath(const std::string& text)
		{
			return !text.empty() && text.size() < 1024 && text.find('.') != std::string::npos && text.find('\n') == std::string::npos
				&& !AssetManager::IsBuiltinPath(text) && text.front() != '/' && text.find(':') == std::string::npos;
		}

		// Every file under the asset folder (not .bimport files, nor anything hidden), as asset paths, sorted.
		std::vector<std::string> ListAssetFiles(bool (*keep)(const std::filesystem::path&))
		{
			std::vector<std::string> files;
			const std::filesystem::path& root = AssetManager::GetAssetDirectory();
			std::error_code error;
			if (root.empty() || !std::filesystem::is_directory(root, error))
				return files;
			for (auto it = std::filesystem::recursive_directory_iterator(root, std::filesystem::directory_options::skip_permission_denied, error);
				it != std::filesystem::recursive_directory_iterator(); it.increment(error))
			{
				if (error)
					break;
				const std::filesystem::path& path = it->path();
				if (path.filename().string().starts_with('.'))
				{
					if (it->is_directory(error))
						it.disable_recursion_pending();
					continue;
				}
				if (!it->is_regular_file(error) || path.extension() == ".bimport" || (keep && !keep(path)))
					continue;
				files.push_back(AssetManager::GetAssetPath(path));
			}
			std::sort(files.begin(), files.end());
			return files;
		}

		std::optional<Json> ReadJsonFile(const std::filesystem::path& path)
		{
			const std::optional<std::string> read = FileSystem::ReadTextFile(path);
			if (!read)
				return std::nullopt;
			Json json = ParseJson(*read);
			if (json.is_discarded())
				return std::nullopt;
			return json;
		}

	}

	std::filesystem::path AssetDatabase::GetSidecarPath(const std::filesystem::path& asset)
	{
		std::filesystem::path sidecar = asset;
		sidecar += ".bimport";
		return sidecar;
	}

	std::optional<UUID> AssetDatabase::ReadID(const std::filesystem::path& asset)
	{
		const std::filesystem::path sidecar = GetSidecarPath(asset);
		if (!FileSystem::Exists(sidecar))
			return std::nullopt;
		const std::optional<Json> json = ReadJsonFile(sidecar);
		if (!json || !json->is_object() || !json->contains(c_IDKey))
			return std::nullopt;
		return ParseID((*json)[c_IDKey]);
	}

	std::optional<UUID> AssetDatabase::EnsureID(const std::filesystem::path& asset)
	{
		DatabaseState& state = GetState();
		if (!state.Scanned)
			Scan();
		const std::string assetPath = AssetManager::GetAssetPath(asset);
		const std::optional<UUID> existing = ReadID(asset);
		if (existing)
		{
			// Another asset with the same ID, still where it was: this one is a copy made with its .bimport.
			const auto taken = state.Paths.find(*existing);
			if (taken == state.Paths.end() || taken->second == assetPath || !AssetManager::Exists(taken->second))
			{
				state.Paths[*existing] = assetPath;
				return existing;
			}
		}
		const UUID id;
		if (!EditSidecar(asset, [&id](Json& json) { json[c_IDKey] = FormatID(id); }))
			return std::nullopt;
		if (existing)
			BW_CORE_INFO("'{}' had the same asset ID as '{}' (copied with its .bimport), so it has a new one", assetPath, state.Paths[*existing]);
		state.Paths[id] = assetPath;
		return id;
	}

	bool AssetDatabase::EditSidecar(const std::filesystem::path& asset, const std::function<void(Json&)>& edit)
	{
		const std::filesystem::path sidecar = GetSidecarPath(asset);
		Json json = Json::object();
		if (FileSystem::Exists(sidecar))
		{
			std::optional<Json> read = ReadJsonFile(sidecar);
			if (read && read->is_object())
				json = std::move(*read);
			else
				BW_CORE_WARN("'{}' could not be read, so it is written again from the start", sidecar.string());
		}
		edit(json);
		return FileSystem::WriteTextFile(sidecar, json.dump(1, '\t') + "\n");
	}

	bool AssetDatabase::IsDataFile(const std::filesystem::path& path)
	{
		static const std::set<std::string> c_Extensions = { ".bscene", ".bprefab", ".beffect", ".bmat", ".btimeline", ".bspriteframes", ".btileset", ".btheme" };
		return c_Extensions.contains(path.extension().string());
	}

	bool AssetDatabase::IsScriptFile(const std::filesystem::path& path)
	{
		const std::string extension = path.extension().string();
		return extension == ".py" || extension == ".forge";
	}

	void AssetDatabase::Scan()
	{
		DatabaseState& state = GetState();
		state.Paths.clear();
		for (const std::string& assetPath : ListAssetFiles(nullptr))
		{
			if (const std::optional<UUID> id = ReadID(AssetManager::GetAbsolutePath(assetPath)))
				state.Paths.try_emplace(*id, assetPath);
		}
		state.Scanned = true;
	}

	void AssetDatabase::Clear()
	{
		DatabaseState& state = GetState();
		state.Paths.clear();
		state.Scanned = false;
	}

	std::optional<std::string> AssetDatabase::FindPath(UUID id)
	{
		if (!id.IsValid())
			return std::nullopt;
		DatabaseState& state = GetState();
		auto lookUp = [&state, id]() -> std::optional<std::string>
		{
			const auto it = state.Paths.find(id);
			if (it == state.Paths.end() || !AssetManager::Exists(it->second))
				return std::nullopt;
			return it->second;
		};
		if (state.Scanned)
		{
			if (std::optional<std::string> found = lookUp())
				return found;
		}
		// Not found, or not where it was: files have moved since the last look.
		Scan();
		return lookUp();
	}

	std::vector<std::string> AssetDatabase::FindUsers(const std::string& assetPath)
	{
		std::vector<std::string> users;
		if (assetPath.empty())
			return users;
		for (const std::string& file : ListAssetFiles(&IsDataFile))
		{
			if (NamesPath(file, assetPath))
				continue;
			const std::optional<std::string> read = FileSystem::ReadTextFile(AssetManager::GetAbsolutePath(file));
			if (!read || read->find(assetPath) == std::string::npos)
				continue;
			const Json json = ParseJson(*read);
			if (json.is_discarded())
				continue;
			bool names = false;
			VisitStrings(json, [&](const Json& value) { names = names || NamesPath(value.get_ref<const std::string&>(), assetPath); });
			if (names)
				users.push_back(file);
		}

		// A .gltf names its buffers and pictures by where they are beside it.
		for (const std::string& file : ListAssetFiles([](const std::filesystem::path& path) { return path.extension() == ".gltf"; }))
		{
			const std::optional<Json> json = ReadJsonFile(AssetManager::GetAbsolutePath(file));
			if (!json || !json->is_object())
				continue;
			const std::string folder = file.find('/') == std::string::npos ? std::string() : file.substr(0, file.rfind('/') + 1);
			bool names = false;
			for (const char* list : { "buffers", "images" })
			{
				const auto entries = json->find(list);
				if (entries == json->end() || !entries->is_array())
					continue;
				for (const Json& entry : *entries)
				{
					if (!entry.is_object() || !entry.contains("uri") || !entry["uri"].is_string())
						continue;
					const std::string uri = entry["uri"].get<std::string>();
					if (uri.starts_with("data:"))
						continue;
					const std::string named = std::filesystem::path(folder + uri).lexically_normal().generic_string();
					names = names || NamesPath(named, assetPath);
				}
			}
			if (names)
				users.push_back(file);
		}
		std::sort(users.begin(), users.end());
		return users;
	}

	std::vector<std::string> AssetDatabase::FindScriptMentions(const std::string& assetPath)
	{
		std::vector<std::string> scripts;
		if (assetPath.empty())
			return scripts;
		for (const std::string& file : ListAssetFiles(&IsScriptFile))
		{
			const std::optional<std::string> text = FileSystem::ReadTextFile(AssetManager::GetAbsolutePath(file));
			if (!text)
				continue;
			for (const char quote : { '"', '\'' })
			{
				const std::string exact = quote + assetPath + quote;
				const std::string inside = quote + assetPath + "/";
				if (text->find(exact) != std::string::npos || text->find(inside) != std::string::npos)
				{
					scripts.push_back(file);
					break;
				}
			}
		}
		return scripts;
	}

	void AssetDatabase::AddAssetIDs(Json& root)
	{
		if (!root.is_object())
			return;
		std::set<std::string> named;
		VisitStrings(root, [&named](const Json& value)
		{
			const std::string& text = value.get_ref<const std::string&>();
			if (LooksLikeAssetPath(text))
				named.insert(text);
		});
		Json table = Json::object();
		for (const std::string& path : named)
		{
			const std::filesystem::path file = AssetManager::GetAbsolutePath(path);
			std::error_code error;
			if (!std::filesystem::is_regular_file(file, error))
				continue;
			if (const std::optional<UUID> id = EnsureID(file))
				table[path] = FormatID(*id);
		}
		root.erase(c_AssetIDsKey);
		if (!table.empty())
			root[c_AssetIDsKey] = std::move(table);
	}

	size_t AssetDatabase::ResolveMovedAssets(Json& root, const std::string& owner)
	{
		if (!root.is_object())
			return 0;
		const auto table = root.find(c_AssetIDsKey);
		if (table == root.end() || !table->is_object())
			return 0;
		std::vector<std::pair<std::string, UUID>> missing;
		for (auto it = table->begin(); it != table->end(); ++it)
		{
			const std::optional<UUID> id = ParseID(it.value());
			if (id && !it.key().empty() && !AssetManager::Exists(it.key()))
				missing.emplace_back(it.key(), *id);
		}
		size_t moved = 0;
		for (const auto& [path, id] : missing)
		{
			const std::optional<std::string> now = FindPath(id);
			if (!now || *now == path)
				continue;
			RewritePaths(root, path, *now);
			BW_CORE_INFO("'{}': '{}' has moved to '{}', so it's used from there", owner, path, *now);
			moved++;
		}
		return moved;
	}

	bool AssetDatabase::RewritePaths(Json& root, const std::string& oldPath, const std::string& newPath)
	{
		if (oldPath.empty() || oldPath == newPath)
			return false;
		bool changed = false;
		auto renamed = [&](const std::string& value) { return newPath + value.substr(oldPath.size()); };
		VisitStrings(root, [&](Json& value)
		{
			const std::string& text = value.get_ref<const std::string&>();
			if (NamesPath(text, oldPath))
			{
				value = renamed(text);
				changed = true;
			}
		});
		if (root.is_object())
		{
			const auto table = root.find(c_AssetIDsKey);
			if (table != root.end() && table->is_object())
			{
				Json rewritten = Json::object();
				for (auto it = table->begin(); it != table->end(); ++it)
				{
					const bool rename = NamesPath(it.key(), oldPath);
					rewritten[rename ? renamed(it.key()) : it.key()] = it.value();
					changed = changed || rename;
				}
				*table = std::move(rewritten);
			}
		}
		return changed;
	}

	std::vector<std::string> AssetDatabase::RewriteReferences(const std::string& oldPath, const std::string& newPath, std::vector<std::string>& errors)
	{
		std::vector<std::string> changed;
		for (const std::string& file : ListAssetFiles(&IsDataFile))
		{
			const std::filesystem::path absolute = AssetManager::GetAbsolutePath(file);
			const std::optional<std::string> text = FileSystem::ReadTextFile(absolute);
			if (!text)
			{
				errors.push_back(file);
				continue;
			}
			if (text->find(oldPath) == std::string::npos)
				continue;
			Json json = ParseJson(*text);
			if (json.is_discarded())
			{
				errors.push_back(file);
				continue;
			}
			if (!RewritePaths(json, oldPath, newPath))
				continue;
			// Written as Bellows writes it, keeping whether it ended with a new line.
			const std::string ending = !text->empty() && text->back() == '\n' ? "\n" : "";
			if (FileSystem::WriteTextFile(absolute, json.dump(1, '\t') + ending))
				changed.push_back(file);
			else
				errors.push_back(file);
		}
		return changed;
	}

}
