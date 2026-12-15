#pragma once

#include "Bellows/Scene/Entity.h"
#include "Bellows/Serialization/JsonUtils.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace Bellows {

	// A prefab file expanded: the prefabs nested in it and, for a variant, its base worked in, in the
	// prefab's own entity IDs. Each entity has a path: the IDs that lead to it from the prefab's root
	// (empty for the root, [id] for an entity of the file, [nested entry's ID, path inside that
	// prefab...] for a part of a nested prefab). Overrides name entities by their paths.
	struct PrefabBase
	{
		struct NestedRoot
		{
			std::vector<uint64_t> Path;
			std::shared_ptr<const PrefabBase> Base;
		};

		std::string Path;
		Json Entities = Json::array();		// Depth-first, root first, parents before children
		uint64_t RootID = 0;
		std::unordered_map<uint64_t, std::vector<uint64_t>> Paths;	// Entity ID -> its path
		std::vector<NestedRoot> Nested;		// The linked copies inside it, by path
	};

	// Linked prefab copies: how an "Instance" entry in a scene or prefab file becomes entities, and how a
	// copy becomes an entry again when it's saved. A part of a copy gets its ID from the copy's ID and
	// the part's path (PartID), so it's the same on every load and saved references to it hold.
	namespace PrefabInstances {

		// The most entities one load may expand prefabs into (a file nesting prefabs ten deep, ten wide,
		// would otherwise ask for billions).
		constexpr size_t MaxExpandedEntities = 1000000;

		// The ID of the part at 'path' in the copy whose root has 'rootID' (the root's own for an empty path).
		uint64_t PartID(uint64_t rootID, const std::vector<uint64_t>& path);

		struct Expansion
		{
			struct Root
			{
				uint64_t ID = 0;
				std::shared_ptr<const PrefabBase> Base;	// Null when the prefab couldn't be expanded
			};
			struct Part
			{
				uint64_t RootID = 0;			// The outermost copy it's a part of
				std::vector<uint64_t> Path;		// Its path in that copy
			};

			Json Entities = Json::array();
			std::vector<Root> Roots;			// Every linked copy's root in Entities, nested ones too
			std::unordered_map<uint64_t, Part> Parts;
		};

		// Remembers prefabs already expanded during one load, and the files being expanded (a loop).
		struct Context
		{
			using FileList = std::vector<std::pair<std::string, size_t>>;	// Asset path, hash of its text

			std::unordered_map<std::string, std::pair<std::shared_ptr<const PrefabBase>, FileList>> Cache;
			std::vector<std::string> Visiting;
			FileList Read;						// Every prefab file read so far, with its text's hash
			std::string Loop;					// The first loop found, "A → B → A"
			size_t ExpandedEntities = 0;
		};

		// True when the entity list holds an "Instance" entry.
		bool HasInstances(const Json& entities);
		// The list with every "Instance" entry replaced by its prefab's entities, with the overrides worked
		// in. A copy whose prefab can't be expanded becomes one empty entity keeping the whole entry.
		Expansion Expand(const Json& entities, Context& context);
		// The prefab file expanded, or null with the reason logged. Expanded prefabs are kept between
		// loads, and used again while neither the file nor any prefab in it has changed.
		std::shared_ptr<const PrefabBase> LoadPrefab(const std::string& assetPath, Context& context);
		// Forgets the expanded prefabs kept between loads.
		void ClearCache();

		// True for the root of a linked copy.
		bool IsLinkedRoot(Entity entity);
		// The copy's "Instance" entry: the prefab and what differs from it. Nothing when its prefab can't be
		// read now; the copy is then saved whole.
		std::optional<Json> Collapse(Entity root);
		// A variant file's contents (without "Prefab" and "Version") made from a linked copy: its base and
		// what the copy changes. Nothing when the copy isn't linked or its prefab can't be read.
		std::optional<Json> CollapseAsVariant(Entity root);

		// Expanding these entities as part of the prefab at 'assetPath' would reach that prefab again:
		// the loop, "A → B → A"; or nothing.
		std::optional<std::string> FindLoop(const Json& entities, const std::string& assetPath);

	}

}
