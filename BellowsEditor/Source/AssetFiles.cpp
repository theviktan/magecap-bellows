#include "AssetFiles.h"

#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Asset/MeshImporter.h"
#include "Bellows/Core/FileSystem.h"
#include "Bellows/Core/Platform.h"

#include <algorithm>
#include <cctype>
#include <system_error>

namespace Bellows::AssetFiles {

	namespace {

		// Each companion file of 'asset' and where it goes when 'asset' goes to 'target': its .bimport, and
		// a scene's baked navmesh and GI (named after it) with theirs.
		std::vector<std::pair<std::filesystem::path, std::filesystem::path>> CompanionMoves(const std::filesystem::path& asset, const std::filesystem::path& target)
		{
			std::vector<std::pair<std::filesystem::path, std::filesystem::path>> moves;
			std::error_code error;
			if (!std::filesystem::is_regular_file(asset, error))
				return moves;
			auto add = [&](const std::filesystem::path& from, const std::filesystem::path& to)
			{
				if (std::filesystem::is_regular_file(from, error))
					moves.emplace_back(from, to);
			};
			add(MeshImportSettings::GetFilePath(asset), MeshImportSettings::GetFilePath(target));
			if (asset.extension() == ".bscene")
			{
				for (const char* baked : { ".bnav", ".bgi" })
				{
					std::filesystem::path from = asset, to = target;
					from.replace_extension(baked);
					to.replace_extension(baked);
					add(from, to);
					add(MeshImportSettings::GetFilePath(from), MeshImportSettings::GetFilePath(to));
				}
			}
			return moves;
		}

		// 'path' is the asset folder or something in it, after resolving "..", "." and links.
		bool IsInsideAssets(const std::filesystem::path& path)
		{
			std::error_code error;
			const std::filesystem::path root = std::filesystem::weakly_canonical(AssetManager::GetAssetDirectory(), error);
			if (error || root.empty())
				return false;
			const std::filesystem::path resolved = std::filesystem::weakly_canonical(path, error);
			if (error)
				return false;
			return std::mismatch(root.begin(), root.end(), resolved.begin(), resolved.end()).first == root.end();
		}

		// Moves 'asset' to 'target' with its companion files, or changes nothing.
		bool MoveWithCompanions(const std::filesystem::path& asset, const std::filesystem::path& target, std::string& outError)
		{
			std::error_code error;
			if (!std::filesystem::exists(asset, error))
			{
				outError = "'" + asset.filename().string() + "' doesn't exist";
				return false;
			}
			if (!IsInsideAssets(asset) || !IsInsideAssets(target))
			{
				outError = "assets stay in the project's asset folder";
				return false;
			}
			std::vector<std::pair<std::filesystem::path, std::filesystem::path>> moves = { { asset, target } };
			for (const auto& move : CompanionMoves(asset, target))
				moves.push_back(move);
			for (const auto& [from, to] : moves)
			{
				// The same file under other capitals (Windows) is a rename, not a clash.
				if (std::filesystem::exists(to, error) && !std::filesystem::equivalent(from, to, error))
				{
					outError = "'" + to.filename().string() + "' already exists";
					return false;
				}
			}

			for (size_t i = 0; i < moves.size(); i++)
			{
				std::filesystem::rename(moves[i].first, moves[i].second, error);
				if (error)
				{
					outError = error.message();
					// Put back what moved, so the asset and its settings stay together.
					for (size_t undo = i; undo-- > 0;)
					{
						std::error_code ignored;
						std::filesystem::rename(moves[undo].second, moves[undo].first, ignored);
					}
					return false;
				}
			}
			return true;
		}

	}

	std::vector<std::filesystem::path> GetCompanionFiles(const std::filesystem::path& asset)
	{
		std::vector<std::filesystem::path> companions;
		for (const auto& move : CompanionMoves(asset, asset))
			companions.push_back(move.first);
		return companions;
	}

	bool IsCompanionFile(const std::filesystem::path& path)
	{
		return path.extension() == ".bimport";
	}

	std::optional<std::string> CheckNewName(const std::string& name)
	{
		if (name.empty() || name == "." || name == "..")
			return "a name can't be empty, '.' or '..'";
		// No folders (either slash) and nothing Windows can't have in a file name, so a project stays
		// usable on both systems.
		if (name.find_first_of("/\\:*?\"<>|") != std::string::npos)
			return "a name can't have / \\ : * ? \" < > or | in it";
		if (std::any_of(name.begin(), name.end(), [](char c) { return static_cast<unsigned char>(c) < 32; }))
			return "a name can't have control characters in it";
		if (name.back() == ' ' || name.back() == '.')
			return "a name can't end with a space or a dot";
		if (FileSystem::IsWindowsDeviceName(name))
			return "'" + name.substr(0, name.find('.')) + "' is a device name on Windows, so it can't be a file name";
		return std::nullopt;
	}

	std::optional<std::string> CheckNewPath(std::string_view relativePath)
	{
		size_t start = 0;
		while (start <= relativePath.size())
		{
			const size_t end = std::min(relativePath.find_first_of("/\\", start), relativePath.size());
			const std::string part(relativePath.substr(start, end - start));
			if (const std::optional<std::string> problem = CheckNewName(part))
				return part.empty() ? *problem : "'" + part + "': " + *problem;
			start = end + 1;
		}
		return std::nullopt;
	}

	namespace {

		bool EndsWithIgnoringCase(const std::string& text, const std::string& ending)
		{
			return text.size() >= ending.size() && std::equal(ending.rbegin(), ending.rend(), text.rbegin(),
				[](char a, char b) { return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b)); });
		}

		// Extensions that mean a kind of file to Bellows, so a name ending in one would read as that file
		// type ("Wood.png") rather than as a name with a dot in it ("Wood.v2").
		bool IsKnownFileType(const std::string& extension)
		{
			std::string lower = extension;
			std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
			if (AssetManager::GetAssetType(std::filesystem::path("name" + lower)) != AssetType::None)
				return true;
			for (const char* known : { ".forge", ".bimport", ".bnav", ".bgi", ".bproject", ".json", ".txt", ".md" })
			{
				if (lower == known)
					return true;
			}
			return false;
		}

	}

	std::string GetKeptFileType(const std::filesystem::path& asset)
	{
		std::error_code error;
		if (std::filesystem::is_directory(asset, error))
			return {};
		return asset.extension().string();
	}

	std::string GetEditableName(const std::filesystem::path& asset)
	{
		const std::string name = asset.filename().string();
		const std::string type = GetKeptFileType(asset);
		return name.substr(0, name.size() - type.size());
	}

	std::optional<std::string> MakeNewName(const std::filesystem::path& asset, const std::string& typedName, std::string& outName)
	{
		const std::string type = GetKeptFileType(asset);
		std::string name = typedName;
		if (!type.empty())
		{
			// The type typed anyway is the same file type, not a second one ("Wood.bmat", not "Wood.bmat.bmat").
			if (EndsWithIgnoringCase(name, type))
				name.resize(name.size() - type.size());
			if (name.empty())
				return "a name can't be empty";
			const std::string typedType = std::filesystem::path(name).extension().string();
			if (!typedType.empty() && IsKnownFileType(typedType))
				return "'" + typedType + "' is another file type; a " + type + " file keeps its type, so leave it off";
			// The name itself follows the rules too, so "Wood." can't become "Wood..bmat".
			if (const std::optional<std::string> problem = CheckNewName(name))
				return problem;
			name += type;
		}
		if (const std::optional<std::string> problem = CheckNewName(name))
			return problem;
		outName = name;
		return std::nullopt;
	}

	bool Rename(const std::filesystem::path& asset, const std::string& newName, std::string& outError)
	{
		if (const std::optional<std::string> problem = CheckNewName(newName))
		{
			outError = *problem;
			return false;
		}
		const std::filesystem::path target = asset.parent_path() / std::filesystem::path(reinterpret_cast<const char8_t*>(newName.c_str()));
		if (target == asset)
			return true;
		return MoveWithCompanions(asset, target, outError);
	}

	bool Move(const std::filesystem::path& asset, const std::filesystem::path& folder, std::string& outError)
	{
		std::error_code error;
		if (!std::filesystem::is_directory(folder, error))
		{
			outError = "'" + folder.filename().string() + "' isn't a folder";
			return false;
		}
		// A folder can't go inside itself.
		const std::filesystem::path resolvedAsset = std::filesystem::weakly_canonical(asset, error);
		const std::filesystem::path resolvedFolder = std::filesystem::weakly_canonical(folder, error);
		if (std::mismatch(resolvedAsset.begin(), resolvedAsset.end(), resolvedFolder.begin(), resolvedFolder.end()).first == resolvedAsset.end())
		{
			outError = "a folder can't go inside itself";
			return false;
		}
		return MoveWithCompanions(asset, folder / asset.filename(), outError);
	}

	bool Delete(const std::filesystem::path& asset, std::string& outError)
	{
		std::error_code error;
		if (!IsInsideAssets(asset) || std::filesystem::equivalent(asset, AssetManager::GetAssetDirectory(), error))
		{
			outError = "only assets in the project's asset folder can be deleted";
			return false;
		}
		const std::vector<std::filesystem::path> companions = GetCompanionFiles(asset);
		if (!Platform::MoveToTrash(asset, outError))
			return false;
		for (const std::filesystem::path& companion : companions)
		{
			std::string companionError;
			if (!Platform::MoveToTrash(companion, companionError))
				outError = "'" + companion.filename().string() + "' stayed: " + companionError;
		}
		return true;
	}

}
