#include "bwpch.h"
#include "Bellows/Scene/PrefabInstances.h"

#include "Bellows/Asset/AssetDatabase.h"
#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Core/FileSystem.h"
#include "Bellows/Scene/Components.h"
#include "Bellows/Scene/Scene.h"
#include "Bellows/Scene/SceneSerializer.h"

#include <algorithm>
#include <functional>
#include <map>
#include <set>
#include <mutex>
#include <unordered_set>

namespace Bellows::PrefabInstances {

	namespace {

		using PathMap = std::unordered_map<uint64_t, std::vector<uint64_t>>;
		using IDMap = std::unordered_map<uint64_t, uint64_t>;

		// Expanded prefabs kept between loads (a script placing the same prefab every frame), each with
		// the files it was made from.
		struct CachedPrefab
		{
			std::filesystem::path AssetDirectory;
			Context::FileList Files;			// Its own file first
			std::shared_ptr<const PrefabBase> Base;
		};
		std::mutex s_CacheMutex;
		std::unordered_map<std::string, CachedPrefab> s_Cache;

		size_t HashText(const std::string& text)
		{
			return std::hash<std::string>()(text);
		}

		bool StillCurrent(const CachedPrefab& cached, size_t ownHash)
		{
			if (cached.AssetDirectory != AssetManager::GetAssetDirectory() || cached.Files.empty() || cached.Files[0].second != ownHash)
				return false;
			for (size_t i = 1; i < cached.Files.size(); i++)
			{
				const std::optional<std::string> text = FileSystem::ReadTextFile(AssetManager::GetAbsolutePath(cached.Files[i].first));
				if (!text || HashText(*text) != cached.Files[i].second)
					return false;
			}
			return true;
		}

		uint64_t Mix(uint64_t a, uint64_t b)
		{
			// SplitMix64's finalizer over both values; never 0, which means "no entity".
			uint64_t x = a ^ (b + 0x9E3779B97F4A7C15ull + (a << 6) + (a >> 2));
			x ^= x >> 30;
			x *= 0xBF58476D1CE4E5B9ull;
			x ^= x >> 27;
			x *= 0x94D049BB133111EBull;
			x ^= x >> 31;
			return x != 0 ? x : 1;
		}

		uint64_t ReadID(const Json& entity, const char* key)
		{
			uint64_t id = 0;
			if (entity.is_object())
				JsonRead(entity, key, id);
			return id;
		}

		std::optional<std::vector<uint64_t>> ReadPath(const Json& json)
		{
			if (!json.is_array())
				return std::nullopt;
			std::vector<uint64_t> path;
			path.reserve(json.size());
			for (const Json& step : json)
			{
				if (!step.is_number_unsigned())
					return std::nullopt;
				path.push_back(step.get<uint64_t>());
			}
			return path;
		}

		std::string StemOf(const std::string& assetPath)
		{
			return std::filesystem::path(assetPath).stem().string();
		}

		// Reorders the list depth-first from the root, keeping sibling order; entities not under the root
		// go last as they were.
		void SortTree(Json& entities, uint64_t rootID)
		{
			std::unordered_map<uint64_t, std::vector<size_t>> children;
			std::unordered_set<uint64_t> ids;
			for (size_t i = 0; i < entities.size(); i++)
			{
				ids.insert(ReadID(entities[i], "ID"));
				children[ReadID(entities[i], "Parent")].push_back(i);
			}
			Json sorted = Json::array();
			std::vector<bool> placed(entities.size(), false);
			std::function<void(size_t)> place = [&](size_t index)
			{
				if (placed[index])
					return;
				placed[index] = true;
				sorted.push_back(std::move(entities[index]));
				const uint64_t id = ReadID(sorted.back(), "ID");
				if (auto it = children.find(id); it != children.end())
				{
					for (size_t child : it->second)
						place(child);
				}
			};
			for (size_t i = 0; i < entities.size(); i++)
			{
				if (ReadID(entities[i], "ID") == rootID)
				{
					place(i);
					break;
				}
			}
			for (size_t i = 0; i < entities.size(); i++)
			{
				if (!placed[i])
				{
					placed[i] = true;
					sorted.push_back(std::move(entities[i]));
				}
			}
			entities = std::move(sorted);
		}

		// True for an entity whose components can hold references to other entities: the ones
		// SceneSerializer::RemapEntityReferences changes.
		bool HoldsReferences(const Json& entity)
		{
			for (const char* key : { "Beam", "Camera2D", "Animator", "Joint", "PathFollower", "Script" })
			{
				if (entity.contains(key))
					return true;
			}
			return false;
		}

		// The entities with their IDs, parents and every reference to them (beam targets, script fields
		// holding entities...) changed through 'map'; IDs it doesn't have stay. An entity that can hold
		// references is read into a scene of its own and written out again, so whatever names an entity is
		// found the way loading finds it; the rest only have their ID and parent changed. With 'canonical',
		// every entity is read and written again, so it has every key a save writes. A top-level entity's
		// group is kept as it was.
		Json RemapEntities(Json entities, const IDMap& map, bool canonical = false)
		{
			auto mapped = [&](uint64_t id) { auto it = map.find(id); return it != map.end() ? it->second : id; };
			Json result = Json::array();
			std::vector<size_t> slots;
			std::vector<const Json*> sources;
			for (Json& source : entities)
			{
				if (!source.is_object())
					continue;
				if (canonical || HoldsReferences(source))
				{
					slots.push_back(result.size());
					sources.push_back(&source);
					result.push_back(Json());
					continue;
				}
				const uint64_t id = mapped(ReadID(source, "ID"));
				const uint64_t parent = mapped(ReadID(source, "Parent"));
				Json entity = std::move(source);
				entity["ID"] = id;
				entity["Parent"] = parent;
				result.push_back(std::move(entity));
			}
			if (sources.empty())
				return result;

			Scene scratch("Prefab");
			std::vector<Entity> created;
			created.reserve(sources.size());
			std::vector<size_t> kept;
			for (size_t i = 0; i < sources.size(); i++)
			{
				const Json& source = *sources[i];
				const uint64_t id = mapped(ReadID(source, "ID"));
				if (id == 0 || scratch.TryGetEntityByUUID(UUID(id)))
					continue;
				std::string name = "Entity";
				JsonRead(source, "Name", name);
				Entity entity = scratch.CreateEntityWithUUID(UUID(id), name);
				SceneSerializer::DeserializeEntity(entity, source);
				created.push_back(entity);
				kept.push_back(i);
			}
			SceneSerializer::RemapEntityReferences(created, [&](uint64_t id) -> std::optional<UUID>
			{
				if (auto it = map.find(id); it != map.end())
					return UUID(it->second);
				return std::nullopt;
			});

			std::vector<bool> filled(slots.size(), false);
			for (size_t i = 0; i < created.size(); i++)
			{
				const Json& source = *sources[kept[i]];
				Json entity = SceneSerializer::SerializeEntity(created[i]);
				entity["Parent"] = mapped(ReadID(source, "Parent"));
				if (auto group = source.find("Group"); group != source.end())
					entity["Group"] = *group;
				else
					entity.erase("Group");
				result[slots[kept[i]]] = std::move(entity);
				filled[kept[i]] = true;
			}
			// Entities left out (no ID, or one already used) leave no gap.
			Json packed = Json::array();
			std::unordered_set<size_t> empty;
			for (size_t i = 0; i < slots.size(); i++)
			{
				if (!filled[i])
					empty.insert(slots[i]);
			}
			for (size_t i = 0; i < result.size(); i++)
			{
				if (!empty.contains(i))
					packed.push_back(std::move(result[i]));
			}
			return packed;
		}

		// Works a copy's (or variant's) Removed list and Overrides into its prefab's entities, in the
		// prefab's IDs. Overrides whose part or component is gone go to 'kept'.
		void ApplyChanges(Json& entities, uint64_t rootID, const PathMap& paths, const Json& changes, Json& kept, const std::string& owner)
		{
			std::map<std::vector<uint64_t>, uint64_t> byPath;
			for (const auto& [id, path] : paths)
				byPath[path] = id;

			if (auto removed = changes.find("Removed"); removed != changes.end() && removed->is_array())
			{
				std::unordered_set<uint64_t> gone;
				for (const Json& entry : *removed)
				{
					const std::optional<std::vector<uint64_t>> path = ReadPath(entry);
					if (!path || path->empty())
						continue;
					if (auto it = byPath.find(*path); it != byPath.end())
						gone.insert(it->second);
				}
				if (!gone.empty())
				{
					// Parents come before their children, so one pass takes whole branches.
					Json left = Json::array();
					for (Json& entity : entities)
					{
						const uint64_t id = ReadID(entity, "ID");
						if (gone.contains(id) || gone.contains(ReadID(entity, "Parent")))
							gone.insert(id);
						else
							left.push_back(std::move(entity));
					}
					entities = std::move(left);
				}
			}

			auto overrides = changes.find("Overrides");
			if (overrides == changes.end() || !overrides->is_array())
				return;
			std::unordered_map<uint64_t, size_t> index;
			for (size_t i = 0; i < entities.size(); i++)
				index[ReadID(entities[i], "ID")] = i;
			bool reparented = false;
			for (const Json& change : *overrides)
			{
				const std::optional<std::vector<uint64_t>> path = change.is_object() && change.contains("Target") ? ReadPath(change["Target"]) : std::nullopt;
				if (!path)
				{
					BW_CORE_WARN("{}: an override without a valid \"Target\" was left out", owner);
					continue;
				}
				auto target = byPath.find(*path);
				auto at = target != byPath.end() ? index.find(target->second) : index.end();
				if (at == index.end())
				{
					kept.push_back(change);
					continue;
				}
				Json& entity = entities[at->second];
				const Json* value = change.contains("Value") ? &change["Value"] : nullptr;
				if (auto add = change.find("AddComponent"); add != change.end() && add->is_string())
				{
					if (value && value->is_object())
						entity[add->get<std::string>()] = *value;
				}
				else if (auto remove = change.find("RemoveComponent"); remove != change.end() && remove->is_string())
				{
					entity.erase(remove->get<std::string>());
				}
				else if (auto key = change.find("Key"); key != change.end() && key->is_string())
				{
					const std::string name = key->get<std::string>();
					if (auto component = change.find("Component"); component != change.end() && component->is_string())
					{
						auto object = entity.find(component->get<std::string>());
						if (object == entity.end() || !object->is_object())
						{
							kept.push_back(change);
							continue;
						}
						if (!value || value->is_null())
							object->erase(name);
						else
							(*object)[name] = *value;
					}
					else if (name != "ID")
					{
						if (!value || value->is_null())
							entity.erase(name);
						else
							entity[name] = *value;
						reparented |= name == "Parent";
					}
				}
				else
				{
					BW_CORE_WARN("{}: an override that changes nothing was left out", owner);
				}
			}
			if (reparented)
				SortTree(entities, rootID);
		}

		Expansion ExpandList(const Json& entities, Context& context);

		Expansion ExpandInstance(const Json& entry, Context& context)
		{
			Expansion result;
			uint64_t rootID = ReadID(entry, "ID");
			if (rootID == 0)
				rootID = UUID();
			const uint64_t parentID = ReadID(entry, "Parent");
			const Json& spec = entry["Instance"];
			std::string prefabPath;
			if (spec.is_object())
				JsonRead(spec, "Prefab", prefabPath);

			std::shared_ptr<const PrefabBase> base;
			if (prefabPath.empty())
				BW_CORE_ERROR("A prefab copy names no prefab");
			else
				base = LoadPrefab(prefabPath, context);
			if (base && context.ExpandedEntities + base->Entities.size() > MaxExpandedEntities)
			{
				BW_CORE_ERROR("Prefab '{}' was left unexpanded: the prefabs would make more than {} entities", prefabPath, MaxExpandedEntities);
				base.reset();
			}

			if (!base)
			{
				// One empty entity in its place, keeping its name and transform; the whole entry is saved back.
				Json root = Json::object();
				root["ID"] = rootID;
				std::string name = prefabPath.empty() ? std::string("Prefab") : StemOf(prefabPath);
				JsonRead(entry, "Name", name);
				root["Name"] = name;
				root["Parent"] = 0;
				root["Transform"] = Json::object();
				Json entities = Json::array({ root });
				Json ignored = Json::array();
				if (spec.is_object())
					ApplyChanges(entities, rootID, PathMap{ { rootID, {} } }, spec, ignored, "Prefab '" + prefabPath + "'");
				Json& placeholder = entities[0];
				placeholder["ID"] = rootID;
				placeholder["Parent"] = parentID;
				placeholder["Prefab"] = Json{ { "Prefab", prefabPath }, { "Linked", true }, { "Unexpanded", spec.is_object() ? spec : Json::object() } };
				result.Entities.push_back(std::move(placeholder));
				result.Roots.push_back({ rootID, nullptr });
				context.ExpandedEntities++;
				return result;
			}

			Json work = base->Entities;
			Json kept = Json::array();
			ApplyChanges(work, base->RootID, base->Paths, spec, kept, "A copy of prefab '" + prefabPath + "'");

			IDMap toScene;
			for (const auto& [id, path] : base->Paths)
				toScene[id] = PartID(rootID, path);
			work = RemapEntities(std::move(work), toScene);
			if (work.empty())
			{
				BW_CORE_ERROR("Prefab '{}' has no entities", prefabPath);
				return result;
			}
			Json& root = work[0];
			root["Parent"] = parentID;
			Json marker = { { "Prefab", prefabPath }, { "Linked", true } };
			if (!kept.empty())
				marker["Kept"] = std::move(kept);
			root["Prefab"] = std::move(marker);

			std::unordered_set<uint64_t> present;
			for (const Json& entity : work)
				present.insert(ReadID(entity, "ID"));
			result.Roots.push_back({ rootID, base });
			for (const PrefabBase::NestedRoot& nested : base->Nested)
			{
				const uint64_t id = PartID(rootID, nested.Path);
				if (present.contains(id))
					result.Roots.push_back({ id, nested.Base });
			}
			for (const auto& [id, path] : base->Paths)
			{
				if (const uint64_t sceneID = PartID(rootID, path); present.contains(sceneID))
					result.Parts[sceneID] = { rootID, path };
			}
			context.ExpandedEntities += work.size();

			if (auto added = spec.find("Added"); added != spec.end() && added->is_array() && !added->empty())
			{
				Expansion extra = ExpandList(*added, context);
				for (Json& entity : extra.Entities)
					work.push_back(std::move(entity));
				for (Expansion::Root& extraRoot : extra.Roots)
					result.Roots.push_back(std::move(extraRoot));
				for (auto& [id, part] : extra.Parts)
					result.Parts.emplace(id, std::move(part));
				SortTree(work, rootID);
			}
			result.Entities = std::move(work);
			return result;
		}

		Expansion ExpandList(const Json& entities, Context& context)
		{
			Expansion result;
			if (!entities.is_array())
				return result;
			for (const Json& entry : entities)
			{
				// Anything but an object can't be an entity (a damaged file).
				if (!entry.is_object())
					continue;
				if (entry.contains("Instance"))
				{
					Expansion copy = ExpandInstance(entry, context);
					for (Json& entity : copy.Entities)
						result.Entities.push_back(std::move(entity));
					for (Expansion::Root& root : copy.Roots)
						result.Roots.push_back(std::move(root));
					for (auto& [id, part] : copy.Parts)
						result.Parts.emplace(id, std::move(part));
				}
				else
				{
					result.Entities.push_back(entry);
					context.ExpandedEntities++;
				}
			}
			return result;
		}

		// Paths, in a prefab of the entities an expanded list adds to it: a part of a copy goes under the
		// copy's entry ([entry ID, path in the copy]), unless the copy is the prefab's root; anything else
		// is [its ID].
		void AddPaths(const Expansion& expansion, uint64_t prefabRootID, PrefabBase& base)
		{
			for (const Json& entity : expansion.Entities)
			{
				const uint64_t id = ReadID(entity, "ID");
				std::vector<uint64_t> path;
				if (auto part = expansion.Parts.find(id); part != expansion.Parts.end())
				{
					if (part->second.RootID != prefabRootID)
						path.push_back(part->second.RootID);
					path.insert(path.end(), part->second.Path.begin(), part->second.Path.end());
				}
				else if (id != prefabRootID)
				{
					path.push_back(id);
				}
				base.Paths[id] = std::move(path);
			}
			for (const Expansion::Root& root : expansion.Roots)
			{
				auto path = base.Paths.find(root.ID);
				if (root.Base && path != base.Paths.end() && !path->second.empty())
					base.Nested.push_back({ path->second, root.Base });
			}
		}

	}

	uint64_t PartID(uint64_t rootID, const std::vector<uint64_t>& path)
	{
		uint64_t id = rootID;
		for (uint64_t step : path)
			id = Mix(id, step);
		return id;
	}

	bool HasInstances(const Json& entities)
	{
		if (!entities.is_array())
			return false;
		return std::any_of(entities.begin(), entities.end(), [](const Json& entity) { return entity.is_object() && entity.contains("Instance"); });
	}

	Expansion Expand(const Json& entities, Context& context)
	{
		return ExpandList(entities, context);
	}

	void ClearCache()
	{
		std::lock_guard lock(s_CacheMutex);
		s_Cache.clear();
	}

	std::shared_ptr<const PrefabBase> LoadPrefab(const std::string& assetPath, Context& context)
	{
		// One kept with a file that's being expanded now in it would hide the loop.
		auto usable = [&](const Context::FileList& files)
		{
			return std::none_of(files.begin(), files.end(), [&](const auto& file)
			{
				return std::find(context.Visiting.begin(), context.Visiting.end(), file.first) != context.Visiting.end();
			});
		};
		if (auto it = context.Cache.find(assetPath); it != context.Cache.end() && usable(it->second.second))
		{
			context.Read.insert(context.Read.end(), it->second.second.begin(), it->second.second.end());
			return it->second.first;
		}
		if (std::find(context.Visiting.begin(), context.Visiting.end(), assetPath) != context.Visiting.end())
		{
			std::string chain;
			for (auto it = std::find(context.Visiting.begin(), context.Visiting.end(), assetPath); it != context.Visiting.end(); ++it)
				chain += *it + " → ";
			chain += assetPath;
			if (context.Loop.empty())
				context.Loop = chain;
			BW_CORE_ERROR("Prefab '{}' contains itself ({}); it isn't expanded there", assetPath, chain);
			return nullptr;
		}

		const std::optional<std::string> text = FileSystem::ReadTextFile(AssetManager::GetAbsolutePath(assetPath));
		if (!text)
		{
			BW_CORE_ERROR("Prefab '{}' could not be read", assetPath);
			return nullptr;
		}
		const size_t hash = HashText(*text);
		{
			std::lock_guard lock(s_CacheMutex);
			if (auto it = s_Cache.find(assetPath); it != s_Cache.end() && usable(it->second.Files) && StillCurrent(it->second, hash))
			{
				context.Cache[assetPath] = { it->second.Base, it->second.Files };
				context.Read.insert(context.Read.end(), it->second.Files.begin(), it->second.Files.end());
				return it->second.Base;
			}
		}
		Json json = ParseJson(*text);
		if (json.is_discarded() || !json.is_object())
		{
			BW_CORE_ERROR("Prefab '{}' is not valid", assetPath);
			return nullptr;
		}
		AssetDatabase::ResolveMovedAssets(json, assetPath);

		const size_t firstRead = context.Read.size();
		const std::string loopBefore = context.Loop;
		context.Read.emplace_back(assetPath, hash);
		context.Visiting.push_back(assetPath);
		auto base = std::make_shared<PrefabBase>();
		base->Path = assetPath;
		bool valid = false;
		if (auto baseName = json.find("Base"); baseName != json.end())
		{
			std::shared_ptr<const PrefabBase> from = baseName->is_string() ? LoadPrefab(baseName->get<std::string>(), context) : nullptr;
			if (!baseName->is_string())
				BW_CORE_ERROR("Prefab variant '{}' names no base prefab", assetPath);
			if (from)
			{
				base->Entities = from->Entities;
				base->RootID = from->RootID;
				Json kept = Json::array();
				ApplyChanges(base->Entities, base->RootID, from->Paths, json, kept, "Prefab variant '" + assetPath + "'");
				if (!kept.empty())
					BW_CORE_WARN("Prefab variant '{}': {} of its changes are to parts or components its base no longer has", assetPath, kept.size());
				base->Paths = from->Paths;
				base->Nested = from->Nested;
				if (auto added = json.find("Added"); added != json.end() && added->is_array())
				{
					Expansion extra = ExpandList(*added, context);
					AddPaths(extra, base->RootID, *base);
					for (Json& entity : extra.Entities)
						base->Entities.push_back(std::move(entity));
					SortTree(base->Entities, base->RootID);
				}
				valid = true;
			}
		}
		else if (auto entities = json.find("Entities"); entities != json.end() && entities->is_array() && !entities->empty())
		{
			Expansion expansion = ExpandList(*entities, context);
			if (!expansion.Entities.empty())
			{
				base->RootID = ReadID(expansion.Entities[0], "ID");
				expansion.Entities[0].erase("Prefab");
				expansion.Entities[0]["Parent"] = 0;
				AddPaths(expansion, base->RootID, *base);
				base->Entities = std::move(expansion.Entities);
				valid = true;
			}
		}
		context.Visiting.pop_back();
		if (!valid)
		{
			if (!json.contains("Base"))
				BW_CORE_ERROR("Prefab '{}' has no entities", assetPath);
			return nullptr;
		}

		// Only entities still there have paths and nested copies.
		std::unordered_set<uint64_t> present;
		for (const Json& entity : base->Entities)
			present.insert(ReadID(entity, "ID"));
		std::erase_if(base->Paths, [&](const auto& entry) { return !present.contains(entry.first); });
		std::erase_if(base->Nested, [&](const PrefabBase::NestedRoot& nested)
		{
			return std::none_of(base->Paths.begin(), base->Paths.end(), [&](const auto& entry) { return entry.second == nested.Path; });
		});
		// Written once in the form saving writes, so comparing a copy with it finds only real changes.
		base->Entities = RemapEntities(std::move(base->Entities), {}, true);

		Context::FileList files(context.Read.begin() + static_cast<std::ptrdiff_t>(firstRead), context.Read.end());
		context.Cache[assetPath] = { base, files };
		// One expanded inside a loop is only right for this load.
		if (context.Loop == loopBefore)
		{
			std::lock_guard lock(s_CacheMutex);
			s_Cache[assetPath] = { AssetManager::GetAssetDirectory(), std::move(files), base };
		}
		return base;
	}

	bool IsLinkedRoot(Entity entity)
	{
		const PrefabComponent* prefab = entity ? entity.TryGetComponent<PrefabComponent>() : nullptr;
		return prefab && prefab->Linked;
	}

	namespace {

		struct Collapsed
		{
			Json Overrides = Json::array();
			Json Added = Json::array();
			Json Removed = Json::array();
			Json Kept = Json::array();
			IDMap ToPrefab;			// Scene ID -> the prefab's ID, for each part
		};

		// A copy root's own: where it was placed (name, position, rotation, group).
		bool IsPlacement(const Json& change)
		{
			auto target = change.find("Target");
			if (target == change.end() || !target->is_array() || !target->empty() || !change.contains("Key") || !change["Key"].is_string())
				return false;
			const std::string key = change["Key"].get<std::string>();
			auto component = change.find("Component");
			if (component == change.end())
				return key == "Name" || key == "Group";
			return *component == "Transform" && (key == "Translation" || key == "RotationEuler");
		}

		// Sets a root's place (name, position, rotation, group) to the one in 'from'.
		void CopyPlacement(Json& root, const Json& from)
		{
			for (const char* key : { "Name", "Group" })
			{
				if (from.contains(key))
					root[key] = from[key];
				else
					root.erase(key);
			}
			if (auto transform = from.find("Transform"); transform != from.end() && transform->is_object())
			{
				for (const char* key : { "Translation", "RotationEuler" })
				{
					if (transform->contains(key))
						root["Transform"][key] = (*transform)[key];
				}
			}
		}

		std::shared_ptr<const PrefabBase> BaseOf(Entity root)
		{
			PrefabComponent& prefab = root.GetComponent<PrefabComponent>();
			if (prefab.RuntimeBase)
				return prefab.RuntimeBase;
			Context context;
			return LoadPrefab(prefab.PrefabPath, context);
		}

		IDMap MapParts(uint64_t rootID, const PrefabBase& base)
		{
			IDMap map;
			for (const auto& [id, path] : base.Paths)
				map[PartID(rootID, path)] = id;
			return map;
		}

		// The entries with their IDs, parents and references changed through 'map', in order; a linked
		// copy's entry keeps its own changes, and what's added in it is changed the same way.
		Json RemapEntries(Json entries, const IDMap& map)
		{
			auto mapped = [&](uint64_t id) { auto it = map.find(id); return it != map.end() ? it->second : id; };
			Json result = Json::array();
			for (Json& entry : entries)
			{
				if (!entry.is_object())
					continue;
				if (entry.contains("Instance") && entry["Instance"].is_object())
				{
					entry["ID"] = mapped(ReadID(entry, "ID"));
					entry["Parent"] = mapped(ReadID(entry, "Parent"));
					if (auto added = entry["Instance"].find("Added"); added != entry["Instance"].end() && added->is_array())
						*added = RemapEntries(std::move(*added), map);
					result.push_back(std::move(entry));
				}
				else
				{
					for (Json& entity : RemapEntities(Json::array({ std::move(entry) }), map))
						result.push_back(std::move(entity));
				}
			}
			return result;
		}

		// What a copy changes from 'base': each of the copy's entities that 'toPrefab' names is compared with
		// the base's entity it names (or added, when the base hasn't it); the others are added. With
		// 'placement', the root's place is taken from it first, so it never counts as a change.
		Collapsed CollapseParts(Entity root, const PrefabBase& base, IDMap toPrefab, const std::string& keptOverrides, const Json* placement = nullptr)
		{
			Collapsed result;
			result.ToPrefab = std::move(toPrefab);

			// The copy's parts as they are now, and the entities added among them (saved as they're saved
			// anywhere: a linked copy added there as its own entry).
			Json parts = Json::array();
			std::function<void(Entity)> visitPart;
			std::function<void(Entity)> visitAdded = [&](Entity entity)
			{
				// A Path Spawner's copies are made again from its path, never saved.
				if (entity.HasComponent<PathSpawnedComponent>())
					return;
				if (IsLinkedRoot(entity))
				{
					if (std::optional<Json> entry = Collapse(entity))
					{
						result.Added.push_back(std::move(*entry));
						// A stand-in for a prefab that can't be read has no parts: what's under it is saved too.
						if (!entity.GetComponent<PrefabComponent>().Unexpanded.empty())
						{
							for (Entity child : entity.GetChildren())
								visitAdded(child);
						}
						return;
					}
				}
				result.Added.push_back(SceneSerializer::SerializeEntity(entity));
				for (Entity child : entity.GetChildren())
				{
					if (result.ToPrefab.contains(child.GetUUID()))
						visitPart(child);
					else
						visitAdded(child);
				}
			};
			visitPart = [&](Entity entity)
			{
				parts.push_back(SceneSerializer::SerializeEntity(entity));
				for (Entity child : entity.GetChildren())
				{
					if (result.ToPrefab.contains(child.GetUUID()))
						visitPart(child);
					else
						visitAdded(child);
				}
			};
			visitPart(root);
			if (placement && !parts.empty())
				CopyPlacement(parts[0], *placement);

			Json current = RemapEntities(std::move(parts), result.ToPrefab);
			std::unordered_map<uint64_t, const Json*> now;
			for (const Json& entity : current)
				now[ReadID(entity, "ID")] = &entity;
			std::unordered_set<uint64_t> inBase;

			std::unordered_set<uint64_t> removed;
			for (const Json& was : base.Entities)
			{
				const uint64_t id = ReadID(was, "ID");
				inBase.insert(id);
				auto it = now.find(id);
				if (it == now.end())
				{
					if (!removed.contains(ReadID(was, "Parent")))
						result.Removed.push_back(base.Paths.at(id));
					removed.insert(id);
					continue;
				}
				const Json& is = *it->second;
				const bool isRoot = id == base.RootID;
				const Json target = base.Paths.at(id);
				auto skip = [&](const std::string& key) { return key == "ID" || key == "Prefab" || (isRoot && key == "Parent"); };
				for (const auto& [key, value] : is.items())
				{
					if (skip(key))
						continue;
					auto old = was.find(key);
					if (value.is_object())
					{
						if (old == was.end() || !old->is_object())
						{
							result.Overrides.push_back({ { "Target", target }, { "AddComponent", key }, { "Value", value } });
							continue;
						}
						for (const auto& [field, fieldValue] : value.items())
						{
							auto oldField = old->find(field);
							if (oldField == old->end() || *oldField != fieldValue)
								result.Overrides.push_back({ { "Target", target }, { "Component", key }, { "Key", field }, { "Value", fieldValue } });
						}
						for (const auto& [field, fieldValue] : old->items())
						{
							if (!value.contains(field))
								result.Overrides.push_back({ { "Target", target }, { "Component", key }, { "Key", field }, { "Value", nullptr } });
						}
					}
					else if (old == was.end() || *old != value)
					{
						result.Overrides.push_back({ { "Target", target }, { "Key", key }, { "Value", value } });
					}
				}
				for (const auto& [key, value] : was.items())
				{
					if (skip(key) || is.contains(key))
						continue;
					if (value.is_object())
						result.Overrides.push_back({ { "Target", target }, { "RemoveComponent", key } });
					else
						result.Overrides.push_back({ { "Target", target }, { "Key", key }, { "Value", nullptr } });
				}
			}
			// The copy's own entities the base hasn't (a variant's additions, when comparing with its base).
			for (const Json& entity : current)
			{
				if (!inBase.contains(ReadID(entity, "ID")))
					result.Added.push_back(entity);
			}

			if (!keptOverrides.empty())
			{
				const Json kept = ParseJson(keptOverrides);
				if (kept.is_array())
					result.Kept = kept;
			}
			return result;
		}

		void PutChanges(Json& into, Collapsed& collapsed)
		{
			for (Json& change : collapsed.Kept)
				collapsed.Overrides.push_back(std::move(change));
			if (!collapsed.Overrides.empty())
				into["Overrides"] = std::move(collapsed.Overrides);
			if (!collapsed.Added.empty())
				into["Added"] = std::move(collapsed.Added);
			if (!collapsed.Removed.empty())
				into["Removed"] = std::move(collapsed.Removed);
		}

		Json MakeEntry(Entity root, const std::string& prefabPath, Collapsed& collapsed)
		{
			Json entry = Json::object();
			entry["ID"] = static_cast<uint64_t>(root.GetUUID());
			entry["Name"] = root.GetName();
			Entity parent = root.GetParent();
			entry["Parent"] = parent ? static_cast<uint64_t>(parent.GetUUID()) : 0;
			Json spec = { { "Prefab", prefabPath } };
			PutChanges(spec, collapsed);
			entry["Instance"] = std::move(spec);
			return entry;
		}

		std::optional<Collapsed> CollapseCopy(Entity root)
		{
			const PrefabComponent& prefab = root.GetComponent<PrefabComponent>();
			std::shared_ptr<const PrefabBase> base = BaseOf(root);
			if (!base)
				return std::nullopt;
			return CollapseParts(root, *base, MapParts(root.GetUUID(), *base), prefab.KeptOverrides);
		}

		size_t SiblingIndex(Entity entity)
		{
			Entity parent = entity.GetParent();
			const std::vector<Entity> siblings = parent ? parent.GetChildren() : entity.GetScene()->GetRootEntities();
			auto it = std::find(siblings.begin(), siblings.end(), entity);
			return it != siblings.end() ? static_cast<size_t>(it - siblings.begin()) : siblings.size();
		}

		// The copy made again from its entry, in the same place among its siblings.
		Entity ReplaceCopy(Entity root, const Json& entry)
		{
			Scene& scene = *root.GetScene();
			Entity parent = root.GetParent();
			const size_t index = SiblingIndex(root);
			scene.DestroyEntity(root);
			Entity made = SceneSerializer::DeserializeEntityTree(scene, Json::array({ entry }), false, parent);
			if (made)
				scene.SetSiblingIndex(made, index);
			return made;
		}

		std::string Describe(const Json& change)
		{
			if (auto add = change.find("AddComponent"); add != change.end() && add->is_string())
				return "added " + add->get<std::string>();
			if (auto remove = change.find("RemoveComponent"); remove != change.end() && remove->is_string())
				return "removed " + remove->get<std::string>();
			const std::string key = change.value("Key", std::string());
			if (auto component = change.find("Component"); component != change.end() && component->is_string())
				return component->get<std::string>() + " > " + key;
			return key;
		}

		bool WritePrefabJson(Json json, const std::string& assetPath, std::string& error)
		{
			AssetDatabase::AddAssetIDs(json);
			if (!FileSystem::WriteTextFile(AssetManager::GetAbsolutePath(assetPath), json.dump(1, '\t')))
			{
				error = "'" + assetPath + "' couldn't be written.";
				return false;
			}
			return true;
		}

	}

	std::optional<Json> Collapse(Entity root)
	{
		if (!IsLinkedRoot(root))
			return std::nullopt;
		PrefabComponent& prefab = root.GetComponent<PrefabComponent>();
		if (!prefab.Unexpanded.empty())
		{
			Json spec = ParseJson(prefab.Unexpanded);
			if (spec.is_object())
			{
				Json entry = Json::object();
				entry["ID"] = static_cast<uint64_t>(root.GetUUID());
				entry["Name"] = root.GetName();
				Entity parent = root.GetParent();
				entry["Parent"] = parent ? static_cast<uint64_t>(parent.GetUUID()) : 0;
				entry["Instance"] = std::move(spec);
				return entry;
			}
		}
		std::optional<Collapsed> collapsed = CollapseCopy(root);
		if (!collapsed)
			return std::nullopt;
		return MakeEntry(root, prefab.PrefabPath, *collapsed);
	}

	std::optional<Json> CollapseAsVariant(Entity root)
	{
		if (!IsLinkedRoot(root) || !root.GetComponent<PrefabComponent>().Unexpanded.empty())
			return std::nullopt;
		std::optional<Collapsed> collapsed = CollapseCopy(root);
		if (!collapsed)
			return std::nullopt;
		// In a variant file, the entities it adds name the parts they're under by the base's IDs.
		collapsed->Added = RemapEntries(std::move(collapsed->Added), collapsed->ToPrefab);
		// A scene's groups mean nothing to a prefab.
		Json overrides = Json::array();
		for (Json& change : collapsed->Overrides)
		{
			if (!IsPlacement(change) || change["Key"] != "Group")
				overrides.push_back(std::move(change));
		}
		collapsed->Overrides = std::move(overrides);
		Json variant = { { "Base", root.GetComponent<PrefabComponent>().PrefabPath } };
		PutChanges(variant, *collapsed);
		return variant;
	}

	Entity FindCopy(Entity entity)
	{
		for (Entity at = entity; at; at = at.GetParent())
		{
			if (IsLinkedRoot(at))
				return at;
		}
		return {};
	}

	std::vector<Override> ListOverrides(Entity root)
	{
		std::vector<Override> list;
		if (!IsLinkedRoot(root) || !root.GetComponent<PrefabComponent>().Unexpanded.empty())
			return list;
		std::shared_ptr<const PrefabBase> base = BaseOf(root);
		if (!base)
			return list;
		Collapsed collapsed = CollapseParts(root, *base, MapParts(root.GetUUID(), *base), root.GetComponent<PrefabComponent>().KeptOverrides);
		Scene& scene = *root.GetScene();
		auto nameAt = [&](const Json& target, UUID& uuid) -> std::string
		{
			const std::optional<std::vector<uint64_t>> path = ReadPath(target);
			if (!path)
				return {};
			Entity entity = scene.TryGetEntityByUUID(UUID(PartID(root.GetUUID(), *path)));
			if (!entity)
				return {};
			uuid = entity.GetUUID();
			return entity.GetName();
		};

		for (size_t i = 0; i < collapsed.Overrides.size(); i++)
		{
			const Json& change = collapsed.Overrides[i];
			if (IsPlacement(change))
				continue;
			Override item;
			item.Type = Override::Kind::Changed;
			item.Index = i;
			item.Entity = nameAt(change["Target"], item.Target);
			item.What = Describe(change);
			list.push_back(std::move(item));
		}
		for (size_t i = 0; i < collapsed.Added.size(); i++)
		{
			const Json& entity = collapsed.Added[i];
			const uint64_t parent = ReadID(entity, "Parent");
			// Only the top of each added branch is listed: what's under it goes with it.
			if (std::none_of(collapsed.Added.begin(), collapsed.Added.end(), [&](const Json& other) { return ReadID(other, "ID") == parent; }))
			{
				Override item;
				item.Type = Override::Kind::Added;
				item.Index = i;
				item.Entity = entity.value("Name", std::string("Entity"));
				item.Target = UUID(ReadID(entity, "ID"));
				item.What = "added";
				list.push_back(std::move(item));
			}
		}
		for (size_t i = 0; i < collapsed.Removed.size(); i++)
		{
			Override item;
			item.Type = Override::Kind::Removed;
			item.Index = i;
			item.What = "removed";
			const std::optional<std::vector<uint64_t>> path = ReadPath(collapsed.Removed[i]);
			for (const Json& entity : base->Entities)
			{
				if (path && base->Paths.at(ReadID(entity, "ID")) == *path)
					item.Entity = entity.value("Name", std::string("Entity"));
			}
			list.push_back(std::move(item));
		}
		for (size_t i = 0; i < collapsed.Kept.size(); i++)
		{
			Override item;
			item.Type = Override::Kind::Kept;
			item.Index = i;
			item.Entity = collapsed.Kept[i].is_object() && collapsed.Kept[i].contains("Target") ? nameAt(collapsed.Kept[i]["Target"], item.Target) : std::string();
			item.What = collapsed.Kept[i].is_object() ? Describe(collapsed.Kept[i]) : std::string();
			list.push_back(std::move(item));
		}
		return list;
	}

	Entity RevertOverride(Entity root, const Override& change)
	{
		if (!IsLinkedRoot(root) || !root.GetComponent<PrefabComponent>().Unexpanded.empty())
			return {};
		std::optional<Collapsed> collapsed = CollapseCopy(root);
		if (!collapsed)
			return {};
		Json* list = nullptr;
		switch (change.Type)
		{
			case Override::Kind::Changed: list = &collapsed->Overrides; break;
			case Override::Kind::Added: list = &collapsed->Added; break;
			case Override::Kind::Removed: list = &collapsed->Removed; break;
			case Override::Kind::Kept: list = &collapsed->Kept; break;
		}
		if (!list || change.Index >= list->size())
			return {};
		if (change.Type == Override::Kind::Added)
		{
			// The added entity goes with everything under it.
			std::unordered_set<uint64_t> gone = { ReadID((*list)[change.Index], "ID") };
			Json left = Json::array();
			for (Json& entity : *list)
			{
				const uint64_t id = ReadID(entity, "ID");
				if (gone.contains(id) || gone.contains(ReadID(entity, "Parent")))
					gone.insert(id);
				else
					left.push_back(std::move(entity));
			}
			*list = std::move(left);
		}
		else
		{
			list->erase(list->begin() + static_cast<std::ptrdiff_t>(change.Index));
		}
		const std::string prefabPath = root.GetComponent<PrefabComponent>().PrefabPath;
		return ReplaceCopy(root, MakeEntry(root, prefabPath, *collapsed));
	}

	Entity RevertAll(Entity root)
	{
		if (!IsLinkedRoot(root) || !root.GetComponent<PrefabComponent>().Unexpanded.empty())
			return {};
		std::optional<Collapsed> collapsed = CollapseCopy(root);
		if (!collapsed)
			return {};
		Json placement = Json::array();
		for (Json& change : collapsed->Overrides)
		{
			if (IsPlacement(change))
				placement.push_back(std::move(change));
		}
		collapsed->Overrides = std::move(placement);
		collapsed->Added = Json::array();
		collapsed->Removed = Json::array();
		collapsed->Kept = Json::array();
		const std::string prefabPath = root.GetComponent<PrefabComponent>().PrefabPath;
		return ReplaceCopy(root, MakeEntry(root, prefabPath, *collapsed));
	}

	bool ApplyToPrefab(Entity& root, std::string& error)
	{
		if (!IsLinkedRoot(root))
		{
			error = "Only a linked prefab copy can be applied to its prefab.";
			return false;
		}
		const PrefabComponent& prefab = root.GetComponent<PrefabComponent>();
		const std::string prefabPath = prefab.PrefabPath;
		std::shared_ptr<const PrefabBase> own = prefab.Unexpanded.empty() ? BaseOf(root) : nullptr;
		const std::optional<std::string> text = FileSystem::ReadTextFile(AssetManager::GetAbsolutePath(prefabPath));
		const Json file = text ? ParseJson(*text) : Json();
		if (!own || !file.is_object())
		{
			error = "'" + prefabPath + "' can't be read.";
			return false;
		}
		const IDMap toPrefab = MapParts(root.GetUUID(), *own);
		const std::string name = file.value("Prefab", StemOf(prefabPath));

		Json json = Json::object();
		json["Prefab"] = name;
		json["Version"] = SceneSerializer::SceneFormatVersion;
		if (auto baseName = file.find("Base"); baseName != file.end())
		{
			// A copy of a variant: the variant is written again as the base plus what the copy has now.
			Context context;
			std::shared_ptr<const PrefabBase> from = baseName->is_string() ? LoadPrefab(baseName->get<std::string>(), context) : nullptr;
			if (!from)
			{
				error = "The base of '" + prefabPath + "' can't be read.";
				return false;
			}
			Collapsed collapsed = CollapseParts(root, *from, toPrefab, {}, &own->Entities[0]);
			collapsed.Added = RemapEntries(std::move(collapsed.Added), toPrefab);
			json["Base"] = *baseName;
			PutChanges(json, collapsed);
			// The loop check expands it as a copy of its base with its changes.
			Json spec = json;
			spec["Prefab"] = *baseName;
			spec.erase("Base");
			const Json probe = Json::array({ Json{ { "ID", 1 }, { "Instance", std::move(spec) } } });
			if (std::optional<std::string> loop = FindLoop(probe, prefabPath))
			{
				error = "'" + prefabPath + "' would contain itself (" + *loop + ").";
				return false;
			}
		}
		else
		{
			// The copy's entities as the prefab's, under the prefab's own IDs, the root back where the
			// prefab has it.
			Json entities = Json::array();
			entities.push_back(SceneSerializer::SerializeEntity(root));
			entities[0].erase("Prefab");
			CopyPlacement(entities[0], own->Entities[0]);
			for (Entity child : root.GetChildren())
			{
				for (Json& entity : SceneSerializer::SerializeEntityTree(child))
					entities.push_back(std::move(entity));
			}
			entities = RemapEntries(std::move(entities), toPrefab);
			entities[0]["Parent"] = 0;
			if (std::optional<std::string> loop = FindLoop(entities, prefabPath))
			{
				error = "'" + prefabPath + "' would contain itself (" + *loop + ").";
				return false;
			}
			json["Entities"] = std::move(entities);
		}
		if (!WritePrefabJson(std::move(json), prefabPath, error))
			return false;

		// The copy, made again from what was just written: only its place and its kept overrides stay.
		Context context;
		std::shared_ptr<const PrefabBase> applied = LoadPrefab(prefabPath, context);
		if (!applied)
		{
			error = "'" + prefabPath + "' was written but can't be read back.";
			return false;
		}
		// What the copy added is the prefab's now, at [its ID, ...]; it gets a part's ID.
		std::set<std::vector<uint64_t>> known;
		for (const auto& [id, path] : own->Paths)
			known.insert(path);
		IDMap renamed;
		const uint64_t rootID = root.GetUUID();
		for (const auto& [id, path] : applied->Paths)
		{
			if (path.empty() || known.contains(path))
				continue;
			const uint64_t was = PartID(path[0], std::vector<uint64_t>(path.begin() + 1, path.end()));
			renamed[was] = PartID(rootID, path);
		}
		Collapsed placed = CollapseParts(root, *own, toPrefab, prefab.KeptOverrides);
		Json keep = Json::array();
		for (Json& change : placed.Overrides)
		{
			if (IsPlacement(change))
				keep.push_back(std::move(change));
		}
		placed.Overrides = std::move(keep);
		placed.Added = Json::array();
		placed.Removed = Json::array();
		Scene& scene = *root.GetScene();
		Entity made = ReplaceCopy(root, MakeEntry(root, prefabPath, placed));
		if (!made)
		{
			error = "The copy couldn't be made again from '" + prefabPath + "'.";
			return false;
		}
		root = made;
		SceneSerializer::RemapEntityReferences(scene.GetAllEntities(), [&](uint64_t id) -> std::optional<UUID>
		{
			if (auto it = renamed.find(id); it != renamed.end())
				return UUID(it->second);
			return std::nullopt;
		});
		return true;
	}

	Entity Link(Entity root, const std::string& prefabPath, std::string& error)
	{
		if (!root)
			return {};
		Context context;
		std::shared_ptr<const PrefabBase> base = LoadPrefab(prefabPath, context);
		if (!base)
		{
			error = "'" + prefabPath + "' can't be read.";
			return {};
		}

		// Each of the prefab's entities finds its own in the copy: the child with its ID, or else the
		// first one with its name, in the same place.
		std::unordered_map<uint64_t, std::vector<const Json*>> children;
		for (const Json& entity : base->Entities)
			children[ReadID(entity, "Parent")].push_back(&entity);
		IDMap toPrefab;
		std::function<void(Entity, uint64_t)> match = [&](Entity entity, uint64_t id)
		{
			toPrefab[entity.GetUUID()] = id;
			auto wanted = children.find(id);
			if (wanted == children.end())
				return;
			std::vector<Entity> left = entity.GetChildren();
			for (const Json* child : wanted->second)
			{
				const uint64_t childID = ReadID(*child, "ID");
				const std::string childName = child->value("Name", std::string());
				auto found = std::find_if(left.begin(), left.end(), [&](Entity candidate) { return static_cast<uint64_t>(candidate.GetUUID()) == childID; });
				if (found == left.end())
					found = std::find_if(left.begin(), left.end(), [&](Entity candidate) { return candidate.GetName() == childName; });
				if (found == left.end())
					continue;
				Entity part = *found;
				left.erase(found);
				match(part, childID);
			}
		};
		match(root, base->RootID);

		// References to the parts follow them to the IDs they get as parts of the copy.
		IDMap renamed;
		for (const auto& [sceneID, id] : toPrefab)
			renamed[sceneID] = PartID(root.GetUUID(), base->Paths.at(id));

		const PrefabComponent* old = root.TryGetComponent<PrefabComponent>();
		Collapsed collapsed = CollapseParts(root, *base, toPrefab, old ? old->KeptOverrides : std::string());
		collapsed.Added = RemapEntries(std::move(collapsed.Added), renamed);
		Scene& scene = *root.GetScene();
		Entity made = ReplaceCopy(root, MakeEntry(root, prefabPath, collapsed));
		if (!made)
		{
			error = "The copy couldn't be made again from '" + prefabPath + "'.";
			return {};
		}
		SceneSerializer::RemapEntityReferences(scene.GetAllEntities(), [&](uint64_t id) -> std::optional<UUID>
		{
			if (auto it = renamed.find(id); it != renamed.end())
				return UUID(it->second);
			return std::nullopt;
		});
		return made;
	}

	void Unlink(Entity root)
	{
		PrefabComponent* prefab = root ? root.TryGetComponent<PrefabComponent>() : nullptr;
		if (!prefab)
			return;
		prefab->Linked = false;
		prefab->KeptOverrides.clear();
		prefab->Unexpanded.clear();
		prefab->RuntimeBase.reset();
	}

	bool CreateVariant(const std::string& basePath, const std::string& variantPath, std::string& error)
	{
		Context context;
		if (!LoadPrefab(basePath, context))
		{
			error = "'" + basePath + "' can't be read.";
			return false;
		}
		if (FileSystem::Exists(AssetManager::GetAbsolutePath(variantPath)))
		{
			error = "'" + variantPath + "' already exists.";
			return false;
		}
		Json json = Json::object();
		json["Prefab"] = StemOf(variantPath);
		json["Version"] = SceneSerializer::SceneFormatVersion;
		json["Base"] = basePath;
		return WritePrefabJson(std::move(json), variantPath, error);
	}

	std::optional<std::string> FindLoop(const Json& entities, const std::string& assetPath)
	{
		Context context;
		context.Visiting.push_back(assetPath);
		ExpandList(entities, context);
		if (context.Loop.empty())
			return std::nullopt;
		return context.Loop;
	}

}
