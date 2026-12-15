#pragma once

#include "Bellows/Core/Buffer.h"

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>

namespace Bellows {

	// The project's import cache (<project>/.bellows/Imported): files made from the project's assets
	// once (compressed textures, imported models) and loaded in their place afterwards. Each one is
	// named by a hash of what it was made from: its source's path, size and time, the kind of import
	// and its version, and anything else that changes the result. A changed source, or a Bellows that
	// imports differently, names a new file, so a cached file is never out of date. The cache is local
	// to one computer: never shared or committed.
	//
	// An exported game's pack carries the imports of its assets (the exporter adds them), under
	// c_PackFolder, named by a hash of the asset's path in the pack and the import's kind, version and
	// details: a pack never changes, so its size and time don't count. For a source in a mounted pack,
	// GetPath names that file, and the cache can't be written (IsReadOnly).
	namespace ImportCache {

		constexpr const char* c_PackFolder = ".bellows-imported";

		// Set by the project (Project::ApplyImportSettings); empty turns the cache off (unit tests,
		// tools, exported games).
		void SetDirectory(const std::filesystem::path& directory);
		const std::filesystem::path& GetDirectory();
		bool IsEnabled();

		// The cache file for an import of 'source', or an empty path when the cache is off or the source
		// isn't a file. 'kind' and 'version' name the import ("texture", 1); 'details' is anything else
		// its result depends on; 'extension' is the cached file's (".btex").
		std::filesystem::path GetPath(const std::filesystem::path& source, std::string_view kind, uint32_t version,
			std::string_view details, std::string_view extension);

		// Where an exported pack keeps the import of the pack's file 'assetPath' (with /): c_PackFolder/xx/<hash><extension>.
		std::string GetPackedPath(const std::string& assetPath, std::string_view kind, uint32_t version, std::string_view details,
			std::string_view extension);
		// Whether a cache file can't be written: it names a file in a mounted pack.
		bool IsReadOnly(const std::filesystem::path& file);

		// The file's bytes, or an empty buffer when it isn't there.
		Buffer Read(const std::filesystem::path& file);
		// Writes a cache file whole (two imports of one source at once write it once). False, with a
		// warning naming 'what', when it can't be written; the import is then simply made again next time.
		bool Write(const std::filesystem::path& file, std::span<const uint8_t> bytes, std::string_view what);

	}

}
