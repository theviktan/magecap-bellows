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

		// Editing linked copies -------------------------------------------------------------------------
		// A copy's root keeps where it was placed: its name, position, rotation and group are its own,
		// never listed as overrides, never reverted and never applied to the prefab.

		// The linked copy an entity is in: itself when it's a copy's root, or the nearest copy's root above
		// it. Null when it's in none.
		Entity FindCopy(Entity entity);

		struct Override
		{
			enum class Kind { Changed, Added, Removed, Kept };
			Kind Type = Kind::Changed;
			std::string Entity;			// The entity's name, as the copy has it (a removed part's, as the prefab has it)
			std::string What;			// "PointLight > Intensity", "added BoxCollider", "Name"...
			UUID Target = 0;			// The entity in the scene, when it's there
			size_t Index = 0;			// Where it is in its list, for RevertOverride
		};
		// What the copy changes from its prefab, in the order the copy has its entities.
		std::vector<Override> ListOverrides(Entity root);
		// The copy without one of its changes, made again in its place (same IDs, same place among its
		// siblings). Returns its new root, or null when it can't be done.
		Entity RevertOverride(Entity root, const Override& change);
		// The copy as its prefab has it, keeping where it was placed.
		Entity RevertAll(Entity root);

		// Writes the copy as its prefab (or, for a copy of a variant, as the variant), keeping the prefab's
		// own IDs, then makes the copy again from it: 'root' becomes the new root, entities it added are the
		// prefab's parts now, and references elsewhere in the scene follow them. False with the reason in
		// 'error' when it can't be.
		bool ApplyToPrefab(Entity& root, std::string& error);

		// Links a plain copy (from an older scene, or an entity just saved as a prefab) to the prefab:
		// its entities are matched with the prefab's by ID, or else by name in the same place, and what
		// differs becomes overrides. References elsewhere in the scene follow the parts to their new IDs.
		// Returns the copy's new root, or null with the reason in 'error'.
		Entity Link(Entity root, const std::string& prefabPath, std::string& error);
		// Turns a linked copy into a plain one, as it looks now. Copies inside it stay linked to their own prefabs.
		void Unlink(Entity root);

		// Writes a new variant of a prefab: its base and no changes yet.
		bool CreateVariant(const std::string& basePath, const std::string& variantPath, std::string& error);

	}

}
