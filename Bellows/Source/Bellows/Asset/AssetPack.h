#pragma once

#include "Bellows/Core/Base.h"
#include "Bellows/Core/Buffer.h"

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <mutex>
#include <optional>
#include <utility>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Bellows {

	// A .bpak file: a game's assets in one file, as they are (packed, not compressed or scrambled).
	// The header is "BPAK", the format's version and where the table is; then each file's bytes, every
	// one starting on a 16-byte boundary; then the table: for each file its path (relative to the asset
	// folder, with /, as the engine names assets), where its bytes are and how many. The table is sorted
	// by path, which the reader checks, and finds a file in by halving.
	struct AssetPackEntry
	{
		std::string Path;
		uint64_t Offset = 0;
		uint64_t Size = 0;
	};

	// Writes a pack. Files are added by path, from a file on disk or from bytes, and written in Finish,
	// streamed from disk one at a time, so a large game doesn't have to fit in memory.
	class AssetPackWriter
	{
	public:
		// False for a path that's empty, absolute, has . or .. parts or a backslash, or is already in the pack.
		bool AddFile(const std::string& path, const std::filesystem::path& source);
		bool AddBytes(const std::string& path, std::vector<uint8_t> bytes);
		size_t GetFileCount() const { return m_Files.size(); }

		// Writes the pack to 'file'. False, with 'error' saying why, when a source can't be read or the
		// pack can't be written (nothing half-written is left).
		bool Finish(const std::filesystem::path& file, std::string& error, uint64_t* totalBytes = nullptr);
	private:
		struct PendingFile
		{
			std::string Path;
			std::filesystem::path Source;
			std::vector<uint8_t> Bytes;
		};
		bool Add(PendingFile file);
	private:
		std::vector<PendingFile> m_Files;
	};

	// Reads a pack. Open checks the header and the whole table (every path, range and the order), so a
	// damaged pack is refused before anything is read from it. Reads from many threads are fine.
	class AssetPackReader
	{
	public:
		~AssetPackReader();

		static Scope<AssetPackReader> Open(const std::filesystem::path& file, std::string& error);
		// The same from bytes in memory (tests, fuzzing).
		static Scope<AssetPackReader> OpenBytes(std::vector<uint8_t> bytes, std::string& error);

		// The file of that path; failing that, of that path in other case ("textures/a.png" for
		// "Textures/A.png"), as Windows finds files on disk, so a game finds in its pack what the editor did.
		const AssetPackEntry* Find(std::string_view path) const;
		// Whether any file's path starts with 'path' + "/".
		bool HasFolder(std::string_view path) const;
		const std::vector<AssetPackEntry>& GetEntries() const { return m_Entries; }

		// A file's bytes, or an empty buffer when they can't be read.
		Buffer Read(const AssetPackEntry& entry) const;
		// 'size' bytes of a file from 'offset' (inside it) into 'destination'. False past its end.
		bool ReadRange(const AssetPackEntry& entry, uint64_t offset, void* destination, uint64_t size) const;

		static constexpr uint32_t c_Version = 1;
		static constexpr uint64_t c_Alignment = 16;
		static constexpr size_t c_MaxPath = 1024;
	private:
		AssetPackReader() = default;
		static Scope<AssetPackReader> Parse(Scope<AssetPackReader> reader, uint64_t fileSize, std::string& error);
		bool ReadAt(uint64_t offset, void* destination, uint64_t size) const;
	private:
		std::vector<AssetPackEntry> m_Entries;
		std::vector<std::pair<std::string, size_t>> m_Folded;	// Each path in lower case, sorted, and its entry
		std::FILE* m_File = nullptr;
		std::vector<uint8_t> m_Bytes;	// OpenBytes's
		mutable std::mutex m_Mutex;
	};

	// A game's pack sits where its asset folder would be, with this added: Assets.bpak.
	constexpr const char* AssetPackExtension = ".bpak";

	// Whether a path can name a file in a pack: relative, with /, without empty, . or .. parts.
	bool IsValidPackPath(std::string_view path);

}
