#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Bellows {

	// What the Content panel does to asset files: rename, move and delete. Each keeps the asset's
	// companion files with it (its .bimport, with its ID and import settings, and a scene's baked
	// navmesh and GI), keeps every file inside the
	// project's asset folder, and deletes to the Recycle Bin or Trash. UI-free, so it is unit tested.
	namespace AssetFiles {

		// Files that belong to an asset and go wherever it goes: its .bimport, and a scene's .bnav and .bgi
		// (with theirs).
		std::vector<std::filesystem::path> GetCompanionFiles(const std::filesystem::path& asset);
		// True for files the Content panel doesn't list because they travel with another asset.
		bool IsCompanionFile(const std::filesystem::path& path);

		// Why a new name for an asset can't be used, or nothing when it can. A name has no folder in it:
		// renaming never moves an asset to another folder (or out of the project).
		std::optional<std::string> CheckNewName(const std::string& name);
		// The same for each folder and file name of a new file's path inside the assets
		// ("Scripts/Enemies/Bat.forge"), with either slash between them.
		std::optional<std::string> CheckNewPath(std::string_view relativePath);

		// The file type an asset keeps when it is renamed: its extension (".bmat"), or nothing for a folder
		// or a file without one. The Content panel shows it fixed beside the name box.
		std::string GetKeptFileType(const std::filesystem::path& asset);
		// What the name box starts with: the name without its kept file type ("Wood" for Wood.bmat).
		std::string GetEditableName(const std::filesystem::path& asset);
		// Turns a typed name into the asset's whole new file name, with its file type kept ("Wood" and
		// "Wood.bmat" both give "Wood.bmat"), or says why it can't be used: among other reasons, a typed
		// name ending in another file type ("Wood.png" for a material) is refused rather than changing it.
		std::optional<std::string> MakeNewName(const std::filesystem::path& asset, const std::string& typedName, std::string& outName);

		// Each returns false and sets 'outError' to why when it changes nothing.
		bool Rename(const std::filesystem::path& asset, const std::string& newName, std::string& outError);
		// Moves an asset (a file or a folder) into another folder of the project's assets.
		bool Move(const std::filesystem::path& asset, const std::filesystem::path& folder, std::string& outError);
		// Moves an asset and its companion files to the Recycle Bin or Trash. When the asset went but a
		// companion file couldn't, it returns true with 'outError' saying which stayed.
		bool Delete(const std::filesystem::path& asset, std::string& outError);

	}

}
