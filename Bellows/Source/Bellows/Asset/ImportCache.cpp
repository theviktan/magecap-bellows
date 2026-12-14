#include "bwpch.h"
#include "Bellows/Asset/ImportCache.h"

#include "Bellows/Core/FileSystem.h"
#include "Bellows/Core/Sha256.h"

#include <mutex>
#include <system_error>

namespace Bellows {

	namespace {

		std::filesystem::path& Directory()
		{
			static std::filesystem::path s_Directory;
			return s_Directory;
		}

		std::mutex& WriteMutex()
		{
			static std::mutex s_Mutex;
			return s_Mutex;
		}

	}

	namespace ImportCache {

		void SetDirectory(const std::filesystem::path& directory)
		{
			Directory() = directory;
		}

		const std::filesystem::path& GetDirectory()
		{
			return Directory();
		}

		bool IsEnabled()
		{
			return !Directory().empty();
		}

		std::filesystem::path GetPath(const std::filesystem::path& source, std::string_view kind, uint32_t version,
			std::string_view details, std::string_view extension)
		{
			std::error_code error;
			if (!IsEnabled() || !std::filesystem::is_regular_file(source, error))
				return {};
			const uint64_t size = std::filesystem::file_size(source, error);
			const auto written = std::filesystem::last_write_time(source, error).time_since_epoch().count();
			std::string key = std::string(kind) + "|" + std::to_string(version) + "|" + std::filesystem::absolute(source, error).generic_string()
				+ "|" + std::to_string(size) + "|" + std::to_string(written);
			if (!details.empty())
				key += "|" + std::string(details);
			const std::string hash = Sha256::Hex(key);
			return Directory() / hash.substr(0, 2) / (hash.substr(2, 30) + std::string(extension));
		}

		Buffer Read(const std::filesystem::path& file)
		{
			if (file.empty() || !FileSystem::Exists(file))
				return {};
			return FileSystem::ReadBinaryFile(file);
		}

		bool Write(const std::filesystem::path& file, std::span<const uint8_t> bytes, std::string_view what)
		{
			std::lock_guard lock(WriteMutex());
			if (FileSystem::WriteBinaryFile(file, bytes.data(), bytes.size()))
				return true;
			BW_CORE_WARN("The imported copy of '{}' couldn't be kept in '{}'; it's imported again next time", what, file.parent_path().string());
			return false;
		}

	}

}
