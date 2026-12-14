#pragma once

#include "Bellows/Core/UUID.h"
#include "Bellows/Serialization/JsonUtils.h"

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace Bellows {

	// Stable IDs for a project's assets, and which files name which. An asset's ID is kept in the .bimport
	// file beside it (with its import settings, if it has any), made once and never changed, so it goes
	// wherever the file goes. Files that name assets (scenes, prefabs, materials and Bellows' other data
	// files) keep, when saved, the ID of each asset they name ("AssetIDs"); that's when an asset gets its
	// ID, so only assets something names have one. An asset moved or renamed outside the editor is then
	// still found when they load, and renames in the editor rewrite the names in those files right away.
	// Paths are asset paths, relative to the asset folder with '/'.
	class AssetDatabase
	{
	public:
		// The .bimport file beside an asset: '<asset file>.bimport'.
		static std::filesystem::path GetSidecarPath(const std::filesystem::path& asset);
		// The asset's ID from its .bimport, or nothing when it has none (or it can't be read).
		static std::optional<UUID> ReadID(const std::filesystem::path& asset);
		// Its ID, made and written into its .bimport (keeping everything else there) when it has none, or
		// when another asset has the same one (it was copied with that one's .bimport). Nothing when the
		// file can't be written.
		static std::optional<UUID> EnsureID(const std::filesystem::path& asset);
		// Changes an asset's .bimport (made when it has none), keeping every key 'edit' leaves alone. A
		// damaged .bimport is started again, keeping nothing. False when it can't be written.
		static bool EditSidecar(const std::filesystem::path& asset, const std::function<void(Json&)>& edit);

		// Bellows' own files that name assets: their asset paths are read, kept with IDs and rewritten.
		static bool IsDataFile(const std::filesystem::path& path);
		// Script files, whose text may name assets too: listed on renames and deletes, never rewritten.
		static bool IsScriptFile(const std::filesystem::path& path);

		// Reads every asset's ID, writing nothing. FindPath and AddAssetIDs do it the first time they
		// need it; where IDs clash (a .bimport copied by hand), the first asset by path has it.
		static void Scan();
		// Forgets what Scan found (another project opened, or files changed outside Bellows).
		static void Clear();

		// Where the asset with this ID is now, or nothing.
		static std::optional<std::string> FindPath(UUID id);

		// The data files that name 'assetPath', or anything inside it when it's a folder, read now.
		static std::vector<std::string> FindUsers(const std::string& assetPath);
		// The scripts whose text names 'assetPath' (or anything inside it) in quotes, read now.
		static std::vector<std::string> FindScriptMentions(const std::string& assetPath);

		// Before a data file is written: sets its "AssetIDs" to the ID of every asset path it names.
		static void AddAssetIDs(Json& root);
		// After a data file is read: each path in its "AssetIDs" that no longer exists is replaced, all
		// through the document, by where its ID is now. Returns how many moved; 'owner' names the file in
		// what's logged.
		static size_t ResolveMovedAssets(Json& root, const std::string& owner);

		// Replaces 'oldPath' (a file, or a folder and everything in it) with 'newPath' in every string of
		// the document, its "AssetIDs" included. True when anything changed.
		static bool RewritePaths(Json& root, const std::string& oldPath, const std::string& newPath);
		// After 'oldPath' was renamed or moved to 'newPath': rewrites it in every data file that names it.
		// Returns the files changed; 'errors' gets the ones that couldn't be read or written.
		static std::vector<std::string> RewriteReferences(const std::string& oldPath, const std::string& newPath, std::vector<std::string>& errors);
	};

}
