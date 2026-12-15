#pragma once

#include "Bellows/Core/Buffer.h"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace Bellows {

	class AssetPackReader;
	struct AssetPackEntry;

	class FileSystem
	{
	public:
		static std::optional<std::string> ReadTextFile(const std::filesystem::path& path);
		static Buffer ReadBinaryFile(const std::filesystem::path& path);

		// Writes atomically: data goes to a temporary file that then replaces the target.
		static bool WriteTextFile(const std::filesystem::path& path, std::string_view text);
		static bool WriteBinaryFile(const std::filesystem::path& path, const void* data, uint64_t size);

		static bool Exists(const std::filesystem::path& path);
		static bool CreateDirectories(const std::filesystem::path& path);

		// Returns 'path' relative to 'base' using forward slashes, or an empty string if 'path' is not inside 'base'.
		static std::string MakeRelativeGenericPath(const std::filesystem::path& path, const std::filesystem::path& base);

		// True for the names Windows keeps for devices (CON, PRN, AUX, NUL, COM1 to COM9, LPT1 to LPT9), in
		// any case and with any extension ("nul.forge"). Windows 10, Explorer, zip tools and some Git
		// setups can't open, run or delete such files, so projects never use them, on any system.
		static bool IsWindowsDeviceName(std::string_view fileName);

		// Copies a directory tree. Existing files are overwritten.
		static bool CopyDirectory(const std::filesystem::path& source, const std::filesystem::path& destination);

		// A pack (Asset/AssetPack.h) laid over a folder, as an exported game's Assets.bpak over its Assets
		// folder: ReadTextFile, ReadBinaryFile, Exists, IsDirectory and GetFileSize of a path inside the
		// folder answer from the pack's file of the same relative path, so the game reads what was exported.
		// A path the pack lacks is looked for on disk, so files a game saves there later (a material
		// script-saved into its assets) are found. Packs are mounted before anything loads and stay until
		// UnmountPacks.
		static bool MountPack(const std::filesystem::path& packFile, const std::filesystem::path& folder, std::string& error);
		static void UnmountPacks();
		static bool HasMountedPacks();
		struct PackedFile
		{
			const AssetPackReader* Pack = nullptr;
			const AssetPackEntry* Entry = nullptr;
			std::filesystem::path Folder;	// The folder the pack is mounted over
			std::string Path;				// The path's place in the pack, with /, in UTF-8 (empty for the folder)
		};
		// Whether a path is inside a mounted pack's folder, and its file there (Entry is null when the pack
		// has no such file).
		static bool IsInPackFolder(const std::filesystem::path& path, PackedFile* file = nullptr);
		static bool IsDirectory(const std::filesystem::path& path);
		static std::optional<uint64_t> GetFileSize(const std::filesystem::path& path);
	};

}
