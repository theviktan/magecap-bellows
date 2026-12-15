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
			for (const char* key : { "Beam", "Camera2D", "Animator", "Joint", "Script" })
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
			IDMap ToPrefab;			// Scene ID -> the prefab's ID, for each part
		};

		std::optional<Collapsed> CollapseParts(Entity root, std::shared_ptr<const PrefabBase>& base)
		{
			PrefabComponent& prefab = root.GetComponent<PrefabComponent>();
			base = prefab.RuntimeBase;
			if (!base)
			{
				Context context;
				base = LoadPrefab(prefab.PrefabPath, context);
				if (!base)
					return std::nullopt;
			}

			Collapsed result;
			const uint64_t rootID = root.GetUUID();
			for (const auto& [id, path] : base->Paths)
				result.ToPrefab[PartID(rootID, path)] = id;

			// The copy's parts as they are now, and the entities added among them (saved as they're saved
			// anywhere: a linked copy added there as its own entry).
			Json parts = Json::array();
			std::function<void(Entity)> visitPart;
			std::function<void(Entity)> visitAdded = [&](Entity entity)
			{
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

			Json current = RemapEntities(std::move(parts), result.ToPrefab);
			std::unordered_map<uint64_t, const Json*> now;
			for (const Json& entity : current)
				now[ReadID(entity, "ID")] = &entity;

			std::unordered_set<uint64_t> removed;
			for (const Json& was : base->Entities)
			{
				const uint64_t id = ReadID(was, "ID");
				auto it = now.find(id);
				if (it == now.end())
				{
					if (!removed.contains(ReadID(was, "Parent")))
						result.Removed.push_back(base->Paths.at(id));
					removed.insert(id);
					continue;
				}
				const Json& is = *it->second;
				const bool isRoot = id == base->RootID;
				const Json target = base->Paths.at(id);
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

			if (!prefab.KeptOverrides.empty())
			{
				const Json kept = ParseJson(prefab.KeptOverrides);
				if (kept.is_array())
				{
					for (const Json& change : kept)
						result.Overrides.push_back(change);
				}
			}
			return result;
		}

		void PutChanges(Json& into, Collapsed& collapsed)
		{
			if (!collapsed.Overrides.empty())
				into["Overrides"] = std::move(collapsed.Overrides);
			if (!collapsed.Added.empty())
				into["Added"] = std::move(collapsed.Added);
			if (!collapsed.Removed.empty())
				into["Removed"] = std::move(collapsed.Removed);
		}

	}

	std::optional<Json> Collapse(Entity root)
	{
		if (!IsLinkedRoot(root))
			return std::nullopt;
		PrefabComponent& prefab = root.GetComponent<PrefabComponent>();
		Json entry = Json::object();
		entry["ID"] = static_cast<uint64_t>(root.GetUUID());
		entry["Name"] = root.GetName();
		Entity parent = root.GetParent();
		entry["Parent"] = parent ? static_cast<uint64_t>(parent.GetUUID()) : 0;

		if (!prefab.Unexpanded.empty())
		{
			Json spec = ParseJson(prefab.Unexpanded);
			if (spec.is_object())
			{
				entry["Instance"] = std::move(spec);
				return entry;
			}
		}

		std::shared_ptr<const PrefabBase> base;
		std::optional<Collapsed> collapsed = CollapseParts(root, base);
		if (!collapsed)
			return std::nullopt;
		Json spec = { { "Prefab", prefab.PrefabPath } };
		PutChanges(spec, *collapsed);
		entry["Instance"] = std::move(spec);
		return entry;
	}

	std::optional<Json> CollapseAsVariant(Entity root)
	{
		if (!IsLinkedRoot(root) || !root.GetComponent<PrefabComponent>().Unexpanded.empty())
			return std::nullopt;
		std::shared_ptr<const PrefabBase> base;
		std::optional<Collapsed> collapsed = CollapseParts(root, base);
		if (!collapsed)
			return std::nullopt;

		// In a variant file, the entities it adds name the parts they're under by the base's IDs.
		Json added = Json::array();
		Json plain = Json::array();
		for (Json& entity : collapsed->Added)
		{
			if (entity.contains("Instance"))
			{
				const uint64_t parent = ReadID(entity, "Parent");
				if (auto it = collapsed->ToPrefab.find(parent); it != collapsed->ToPrefab.end())
					entity["Parent"] = it->second;
				added.push_back(std::move(entity));
			}
			else
			{
				plain.push_back(std::move(entity));
			}
		}
		for (Json& entity : RemapEntities(std::move(plain), collapsed->ToPrefab))
			added.push_back(std::move(entity));
		collapsed->Added = std::move(added);

		Json variant = { { "Base", root.GetComponent<PrefabComponent>().PrefabPath } };
		PutChanges(variant, *collapsed);
		return variant;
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
