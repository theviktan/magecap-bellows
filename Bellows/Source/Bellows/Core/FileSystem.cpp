#include "bwpch.h"
#include "Bellows/Core/FileSystem.h"

#include "Bellows/Asset/AssetPack.h"

#include <cctype>
#include <shared_mutex>
#include <vector>

namespace Bellows {

	namespace {

		struct MountedPack
		{
			std::string Folder;		// Absolute and normal, with / and a / at the end
			Scope<AssetPackReader> Pack;
		};

		std::shared_mutex& PacksMutex()
		{
			static std::shared_mutex s_Mutex;
			return s_Mutex;
		}

		std::vector<MountedPack>& Packs()
		{
			static std::vector<MountedPack> s_Packs;
			return s_Packs;
		}

		// Absolute and normal, with /, in UTF-8 as packs name their files (generic_string would use
		// Windows' code page, which can't spell every name).
		std::string NormalPath(const std::filesystem::path& path)
		{
			std::error_code error;
			const std::u8string text = std::filesystem::absolute(path, error).lexically_normal().generic_u8string();
			return std::string(text.begin(), text.end());
		}

		std::filesystem::path FromUtf8(const std::string& text)
		{
			return std::filesystem::path(std::u8string(text.begin(), text.end()));
		}

		std::string NormalFolder(const std::filesystem::path& folder)
		{
			std::string text = NormalPath(folder);
			if (text.empty() || text.back() != '/')
				text += '/';
			return text;
		}

	}

	bool FileSystem::MountPack(const std::filesystem::path& packFile, const std::filesystem::path& folder, std::string& error)
	{
		Scope<AssetPackReader> pack = AssetPackReader::Open(packFile, error);
		if (!pack)
			return false;
		std::unique_lock lock(PacksMutex());
		Packs().push_back({ NormalFolder(folder), std::move(pack) });
		return true;
	}

	void FileSystem::UnmountPacks()
	{
		std::unique_lock lock(PacksMutex());
		Packs().clear();
	}

	bool FileSystem::HasMountedPacks()
	{
		std::shared_lock lock(PacksMutex());
		return !Packs().empty();
	}

	bool FileSystem::IsInPackFolder(const std::filesystem::path& path, PackedFile* file)
	{
		std::shared_lock lock(PacksMutex());
		if (Packs().empty() || path.empty())
			return false;
		const std::string text = NormalPath(path);
		for (const MountedPack& mounted : Packs())
		{
			// The folder itself, or a path inside it.
			if (text.size() + 1 == mounted.Folder.size() && mounted.Folder.compare(0, text.size(), text) == 0)
			{
				if (file)
					*file = { mounted.Pack.get(), nullptr, FromUtf8(text), std::string() };
				return true;
			}
			if (text.compare(0, mounted.Folder.size(), mounted.Folder) != 0)
				continue;
			if (file)
			{
				std::string inPack = text.substr(mounted.Folder.size());
				*file = { mounted.Pack.get(), mounted.Pack->Find(inPack), FromUtf8(mounted.Folder.substr(0, mounted.Folder.size() - 1)), std::move(inPack) };
			}
			return true;
		}
		return false;
	}

	bool FileSystem::IsDirectory(const std::filesystem::path& path)
	{
		PackedFile packed;
		if (IsInPackFolder(path, &packed))
		{
			if (packed.Entry)
				return false;
			if (packed.Path.empty() || packed.Pack->HasFolder(packed.Path))
				return true;
		}
		std::error_code error;
		return std::filesystem::is_directory(path, error);
	}

	std::optional<uint64_t> FileSystem::GetFileSize(const std::filesystem::path& path)
	{
		PackedFile packed;
		if (IsInPackFolder(path, &packed) && packed.Entry)
			return packed.Entry->Size;
		std::error_code error;
		const uint64_t size = std::filesystem::file_size(path, error);
		return error ? std::nullopt : std::optional<uint64_t>(size);
	}

	std::optional<std::string> FileSystem::ReadTextFile(const std::filesystem::path& path)
	{
		PackedFile packed;
		if (IsInPackFolder(path, &packed) && packed.Entry)
		{
			std::string text(static_cast<size_t>(packed.Entry->Size), '\0');
			if (!packed.Pack->ReadRange(*packed.Entry, 0, text.data(), text.size()))
				return std::nullopt;
			return text;
		}
		std::ifstream stream(path, std::ios::in | std::ios::binary);
		if (!stream)
			return std::nullopt;

		std::ostringstream contents;
		contents << stream.rdbuf();
		return contents.str();
	}

	Buffer FileSystem::ReadBinaryFile(const std::filesystem::path& path)
	{
		PackedFile packed;
		if (IsInPackFolder(path, &packed) && packed.Entry)
			return packed.Entry->Size > 0 ? packed.Pack->Read(*packed.Entry) : Buffer();
		std::ifstream stream(path, std::ios::in | std::ios::binary | std::ios::ate);
		if (!stream)
			return {};

		const std::streamoff size = stream.tellg();
		if (size <= 0)
			return {};

		Buffer buffer(static_cast<uint64_t>(size));
		stream.seekg(0, std::ios::beg);
		stream.read(reinterpret_cast<char*>(buffer.Data()), size);
		if (!stream)
			return {};
		return buffer;
	}

	bool FileSystem::WriteTextFile(const std::filesystem::path& path, std::string_view text)
	{
		return WriteBinaryFile(path, text.data(), text.size());
	}

	bool FileSystem::WriteBinaryFile(const std::filesystem::path& path, const void* data, uint64_t size)
	{
		std::error_code error;
		if (path.has_parent_path())
			std::filesystem::create_directories(path.parent_path(), error);

		std::filesystem::path temporaryPath = path;
		temporaryPath += ".tmp";
		{
			std::ofstream stream(temporaryPath, std::ios::out | std::ios::binary | std::ios::trunc);
			if (!stream)
				return false;
			if (size > 0)
				stream.write(static_cast<const char*>(data), static_cast<std::streamsize>(size));
			if (!stream)
				return false;
		}

		std::filesystem::rename(temporaryPath, path, error);
		if (error)
		{
			// rename() cannot replace an existing file on some platforms/filesystems.
			std::filesystem::remove(path, error);
			std::filesystem::rename(temporaryPath, path, error);
			if (error)
			{
				std::filesystem::remove(temporaryPath, error);
				return false;
			}
		}
		return true;
	}

	bool FileSystem::Exists(const std::filesystem::path& path)
	{
		PackedFile packed;
		if (IsInPackFolder(path, &packed) && (packed.Entry || IsDirectory(path)))
			return true;
		std::error_code error;
		return std::filesystem::exists(path, error);
	}

	bool FileSystem::CreateDirectories(const std::filesystem::path& path)
	{
		std::error_code error;
		std::filesystem::create_directories(path, error);
		return !error && std::filesystem::is_directory(path, error);
	}

	bool FileSystem::IsWindowsDeviceName(std::string_view fileName)
	{
		// Windows also ignores trailing spaces and dots before the extension ("CON .txt").
		std::string_view stem = fileName.substr(0, fileName.find('.'));
		while (!stem.empty() && stem.back() == ' ')
			stem.remove_suffix(1);
		std::string upper(stem);
		std::transform(upper.begin(), upper.end(), upper.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
		if (upper == "CON" || upper == "PRN" || upper == "AUX" || upper == "NUL")
			return true;
		return upper.size() == 4 && (upper.starts_with("COM") || upper.starts_with("LPT")) && upper[3] >= '1' && upper[3] <= '9';
	}

	std::string FileSystem::MakeRelativeGenericPath(const std::filesystem::path& path, const std::filesystem::path& base)
	{
		std::error_code error;
		const std::filesystem::path absolutePath = std::filesystem::weakly_canonical(path, error);
		const std::filesystem::path absoluteBase = std::filesystem::weakly_canonical(base, error);
		const std::filesystem::path relative = absolutePath.lexically_relative(absoluteBase);
		if (relative.empty())
			return {};

		const std::string generic = relative.generic_string();
		if (generic.rfind("..", 0) == 0)
			return {};
		return generic;
	}

	bool FileSystem::CopyDirectory(const std::filesystem::path& source, const std::filesystem::path& destination)
	{
		std::error_code error;
		std::filesystem::create_directories(destination, error);
		std::filesystem::copy(source, destination,
			std::filesystem::copy_options::recursive | std::filesystem::copy_options::overwrite_existing, error);
		if (error)
			BW_CORE_ERROR("Failed to copy '{}' to '{}': {}", source.string(), destination.string(), error.message());
		return !error;
	}

}
