#pragma once

#include "Bellows/Core/Base.h"
#include "Bellows/Scene/Entity.h"
#include "Bellows/Scene/Scene.h"
#include "Bellows/Serialization/JsonUtils.h"

#include <filesystem>
#include <functional>
#include <optional>

namespace Bellows {

	// Reads and writes scenes (.bscene) and prefabs (.bprefab) as human-readable JSON.
	//
	// Both formats store a flat, depth-first list of entities; each entity records its parent's UUID,
	// so the hierarchy and the order of siblings are preserved exactly. A linked prefab copy is one
	// "Instance" entry naming its prefab and what differs from it (format 2; see PrefabInstances.h).
	class SceneSerializer
	{
	public:
		static constexpr int SceneFormatVersion = 2;	// 2: linked prefab copies

		static bool Serialize(Scene& scene, const std::filesystem::path& path);
		static bool Deserialize(Scene& scene, const std::filesystem::path& path);

		// A scene file's JSON, or nothing (with the reason logged) when it can't be read or parsed.
		static std::optional<Json> ReadSceneFile(const std::filesystem::path& path);

		static Json SerializeToJson(Scene& scene);
		// With skipExistingTrees, an entity whose ID is already in the scene is left out with its children
		// in the file, wherever it is there (at the top or under another entity): the scene's own entity
		// wins (Scene::ChangeScene's kept entities).
		static bool DeserializeFromJson(Scene& scene, const Json& json, bool skipExistingTrees = false);

		// One entity's components (without children), as they are: a linked copy's root too.
		static Json SerializeEntity(Entity entity);
		// Reads an entity's components from its JSON, into an entity already made.
		static void DeserializeEntity(Entity entity, const Json& json);
		// An entity and all of its descendants, parents first; a linked prefab copy as its "Instance" entry.
		static Json SerializeEntityTree(Entity root);
		// Recreates an entity tree, expanding linked prefab copies. With generateNewUUIDs the copies get
		// fresh IDs (paste, duplicate), and so do the parts of linked copies. Returns the root entity.
		static Entity DeserializeEntityTree(Scene& scene, const Json& entities, bool generateNewUUIDs, Entity parent = {});
		// Points every reference the entities hold to another entity (a beam's target, a 2D camera's
		// follow, IK targets and poles, joints, script fields holding entities) at the ID 'lookup' gives;
		// references it gives nothing for stay.
		static void RemapEntityReferences(const std::vector<Entity>& entities, const std::function<std::optional<UUID>(uint64_t)>& lookup);

		// Saves an entity and its children as a prefab. The root is saved whole, even when it's a linked
		// copy; linked copies under it are saved as nested prefabs. Refused (false, with the reason
		// logged) when the prefab would contain itself.
		static bool SavePrefab(Entity root, const std::filesystem::path& path);
		// Saves a linked copy as a variant of its prefab: the base and what the copy changes.
		static bool SavePrefabVariant(Entity root, const std::filesystem::path& path);
		// Places a linked copy of a prefab asset (project-relative path). The root receives a
		// PrefabComponent. Null (with the reason logged) when the prefab can't be read.
		static Entity InstantiatePrefab(Scene& scene, const std::string& prefabAssetPath, Entity parent = {});

		static Json SerializeSettings(const SceneSettings& settings);
		static void DeserializeSettings(const Json& json, SceneSettings& settings);
	};

}
