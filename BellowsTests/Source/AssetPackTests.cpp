#include <doctest/doctest.h>

#include "TestUtilities.h"

#include "Bellows/Asset/AssetPack.h"
#include "Bellows/Asset/ImportCache.h"
#include "Bellows/Core/FileSystem.h"

#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

using namespace Bellows;

namespace {

	std::vector<uint8_t> Bytes(const std::string& text)
	{
		return std::vector<uint8_t>(text.begin(), text.end());
	}

	std::string Text(const Buffer& buffer)
	{
		return buffer ? std::string(reinterpret_cast<const char*>(buffer.Data()), static_cast<size_t>(buffer.Size())) : std::string();
	}

	std::filesystem::path NewFolder(const char* name)
	{
		const std::filesystem::path folder = BellowsTests::GetTestOutputDirectory() / name;
		std::filesystem::remove_all(folder);
		std::filesystem::create_directories(folder);
		return folder;
	}

	std::vector<uint8_t> ReadAll(const std::filesystem::path& file)
	{
		const Buffer bytes = FileSystem::ReadBinaryFile(file);
		REQUIRE(bytes);
		return std::vector<uint8_t>(bytes.Data(), bytes.Data() + bytes.Size());
	}

	// Unmounts whatever a test mounted, also when it fails.
	struct MountGuard
	{
		~MountGuard() { FileSystem::UnmountPacks(); }
	};

}

TEST_CASE("Asset packs keep every file whole, in order and aligned")
{
	const std::filesystem::path folder = NewFolder("AssetPackWrite");
	REQUIRE(FileSystem::WriteTextFile(folder / "Source.txt", "from a file on disk"));

	AssetPackWriter writer;
	CHECK(writer.AddBytes("Scenes/Main.bscene", Bytes("{ \"Scene\": \"Main\" }")));
	CHECK(writer.AddFile("Scripts/Player.forge", folder / "Source.txt"));
	CHECK(writer.AddBytes("Empty.txt", {}));
	CHECK(writer.AddBytes("Data/Level.json", Bytes("[1, 2, 3]")));
	// Names that can't be a game file's.
	CHECK_FALSE(writer.AddBytes("Scenes/Main.bscene", Bytes("twice")));
	CHECK_FALSE(writer.AddBytes("", {}));
	CHECK_FALSE(writer.AddBytes("/Absolute.txt", {}));
	CHECK_FALSE(writer.AddBytes("C:/Drive.txt", {}));
	CHECK_FALSE(writer.AddBytes("Up/../Out.txt", {}));
	CHECK_FALSE(writer.AddBytes("./Here.txt", {}));
	CHECK_FALSE(writer.AddBytes("Back\\Slash.txt", {}));
	CHECK_FALSE(writer.AddBytes("Double//Slash.txt", {}));
	CHECK(writer.GetFileCount() == 4);

	const std::filesystem::path packFile = folder / "Assets.bpak";
	std::string error;
	uint64_t total = 0;
	REQUIRE(writer.Finish(packFile, error, &total));
	CHECK(error.empty());
	CHECK(total == std::filesystem::file_size(packFile));
	CHECK_FALSE(FileSystem::Exists(packFile.string() + ".writing"));

	const Scope<AssetPackReader> pack = AssetPackReader::Open(packFile, error);
	REQUIRE(pack);
	REQUIRE(pack->GetEntries().size() == 4);
	// Sorted by path, each starting on 16 bytes.
	CHECK(pack->GetEntries()[0].Path == "Data/Level.json");
	CHECK(pack->GetEntries()[1].Path == "Empty.txt");
	CHECK(pack->GetEntries()[2].Path == "Scenes/Main.bscene");
	CHECK(pack->GetEntries()[3].Path == "Scripts/Player.forge");
	for (const AssetPackEntry& entry : pack->GetEntries())
		CHECK(entry.Offset % AssetPackReader::c_Alignment == 0);

	const AssetPackEntry* script = pack->Find("Scripts/Player.forge");
	REQUIRE(script);
	CHECK(Text(pack->Read(*script)) == "from a file on disk");
	CHECK(Text(pack->Read(*pack->Find("Scenes/Main.bscene"))) == "{ \"Scene\": \"Main\" }");
	CHECK(pack->Find("Empty.txt")->Size == 0);
	CHECK_FALSE(pack->Find("Scripts/Missing.forge"));
	// Found in other case too, as Windows finds files on disk.
	CHECK(pack->Find("scripts/player.FORGE") == script);
	CHECK(pack->HasFolder("Scripts"));
	CHECK(pack->HasFolder("scenes"));
	CHECK_FALSE(pack->HasFolder("Script"));
	CHECK_FALSE(pack->HasFolder("Scripts/Player.forge"));

	char part[4] = {};
	CHECK(pack->ReadRange(*script, 5, part, 4));
	CHECK(std::string(part, 4) == "a fi");
	CHECK_FALSE(pack->ReadRange(*script, script->Size - 2, part, 4));
	CHECK_FALSE(pack->ReadRange(*script, script->Size + 1, part, 0));
}

TEST_CASE("Damaged asset packs are refused before anything is read")
{
	AssetPackWriter writer;
	REQUIRE(writer.AddBytes("A.txt", Bytes("first")));
	REQUIRE(writer.AddBytes("B.txt", Bytes("second")));
	const std::filesystem::path folder = NewFolder("AssetPackDamaged");
	std::string error;
	REQUIRE(writer.Finish(folder / "Assets.bpak", error));
	const std::vector<uint8_t> bytes = ReadAll(folder / "Assets.bpak");
	REQUIRE(AssetPackReader::OpenBytes(bytes, error));

	auto refused = [](std::vector<uint8_t> damaged)
	{
		std::string why;
		return AssetPackReader::OpenBytes(std::move(damaged), why) ? std::string() : why;
	};
	CHECK(refused({}) == "isn't an asset pack");
	std::vector<uint8_t> wrongMagic = bytes;
	wrongMagic[0] = 'X';
	CHECK(refused(wrongMagic) == "isn't an asset pack");
	std::vector<uint8_t> newer = bytes;
	newer[4] = 9;
	CHECK(refused(newer) == "was made by a newer version of Bellows");
	CHECK(refused(std::vector<uint8_t>(bytes.begin(), bytes.end() - 1)) == "is damaged");
	std::vector<uint8_t> longer = bytes;
	longer.push_back(0);
	CHECK(refused(longer) == "is damaged");

	// The table is at the end: its count, then each path (length and letters), offset and size.
	uint64_t tableOffset = 0;
	std::memcpy(&tableOffset, &bytes[8], sizeof(tableOffset));
	const size_t firstPath = static_cast<size_t>(tableOffset) + 4 + 4;
	std::vector<uint8_t> unsorted = bytes;
	unsorted[firstPath] = 'C';	// "C.txt" before "B.txt"
	CHECK(refused(unsorted) == "is damaged");
	std::vector<uint8_t> badPath = bytes;
	badPath[firstPath] = '/';
	CHECK(refused(badPath) == "is damaged");
	std::vector<uint8_t> pastData = bytes;
	const uint64_t huge = tableOffset;
	std::memcpy(&pastData[firstPath + 5 + 8], &huge, sizeof(huge));	// The first file's size
	CHECK(refused(pastData) == "is damaged");
	std::vector<uint8_t> farAway = bytes;
	const uint64_t far = uint64_t(1) << 47;	// On the alignment, far past the end
	std::memcpy(&farAway[firstPath + 5], &far, sizeof(far));
	CHECK(refused(farAway) == "is damaged");
	std::vector<uint8_t> misaligned = bytes;
	misaligned[firstPath + 5] += 1;	// The first file's offset
	CHECK(refused(misaligned) == "is damaged");
}

TEST_CASE("A mounted pack stands in for its folder")
{
	MountGuard guard;
	const std::filesystem::path folder = NewFolder("AssetPackMount");
	const std::filesystem::path assets = folder / "Assets";
	// A file on disk where the pack is mounted is found when the pack lacks it (a file the game saved);
	// one the pack has is read from the pack: the game reads what was exported.
	REQUIRE(FileSystem::WriteTextFile(assets / "Saved.txt", "on disk"));
	REQUIRE(FileSystem::WriteTextFile(assets / "Data" / "Level.json", "changed on disk"));
	REQUIRE(FileSystem::WriteTextFile(folder / "Outside.txt", "outside"));

	AssetPackWriter writer;
	REQUIRE(writer.AddBytes("Scripts/Player.forge", Bytes("say \"hi\"")));
	REQUIRE(writer.AddBytes("Data/Level.json", Bytes("{}")));
	std::string error;
	REQUIRE(writer.Finish(folder / "Assets.bpak", error));

	CHECK_FALSE(FileSystem::HasMountedPacks());
	CHECK_FALSE(FileSystem::MountPack(folder / "Missing.bpak", assets, error));
	CHECK(error == "could not be opened");
	REQUIRE(FileSystem::MountPack(folder / "Assets.bpak", assets, error));
	CHECK(FileSystem::HasMountedPacks());

	CHECK(FileSystem::ReadTextFile(assets / "Scripts" / "Player.forge") == "say \"hi\"");
	CHECK(Text(FileSystem::ReadBinaryFile(assets / "Data/Level.json")) == "{}");
	CHECK(FileSystem::ReadTextFile(assets / "Scripts" / ".." / "Data" / "Level.json") == "{}");
	CHECK(FileSystem::Exists(assets / "Scripts" / "Player.forge"));
	CHECK(FileSystem::Exists(assets / "Scripts"));
	CHECK(FileSystem::Exists(assets));
	CHECK(FileSystem::IsDirectory(assets));
	CHECK(FileSystem::IsDirectory(assets / "Data"));
	CHECK_FALSE(FileSystem::IsDirectory(assets / "Data" / "Level.json"));
	CHECK(FileSystem::GetFileSize(assets / "Scripts" / "Player.forge") == 8);
	CHECK(FileSystem::Exists(assets / "Saved.txt"));
	CHECK(FileSystem::ReadTextFile(assets / "Saved.txt") == "on disk");
	CHECK(FileSystem::GetFileSize(assets / "Saved.txt") == 7);
	CHECK_FALSE(FileSystem::Exists(assets / "Missing.txt"));
	CHECK_FALSE(FileSystem::ReadTextFile(assets / "Missing.txt"));
	CHECK(FileSystem::ReadTextFile(folder / "Outside.txt") == "outside");

	FileSystem::PackedFile packed;
	REQUIRE(FileSystem::IsInPackFolder(assets / "Data" / "Level.json", &packed));
	REQUIRE(packed.Entry);
	CHECK(packed.Path == "Data/Level.json");
	CHECK(packed.Folder == std::filesystem::absolute(assets).lexically_normal());
	CHECK_FALSE(FileSystem::IsInPackFolder(folder / "Outside.txt"));
	CHECK_FALSE(FileSystem::IsInPackFolder(folder / "AssetsElsewhere" / "Data" / "Level.json"));

	// Imports in a pack are named by the pack's path and can't be written.
	const std::filesystem::path cached = ImportCache::GetPath(assets / "Data" / "Level.json", "texture", 1, "use 0", ".btex");
	CHECK(cached == packed.Folder / ImportCache::GetPackedPath("Data/Level.json", "texture", 1, "use 0", ".btex"));
	CHECK(ImportCache::IsReadOnly(cached));
	const std::vector<uint8_t> nothing = { 1, 2, 3 };
	CHECK_FALSE(ImportCache::Write(cached, nothing, "Level.json"));
	CHECK(ImportCache::GetPath(assets / "Data" / "Missing.json", "texture", 1, "use 0", ".btex").empty());
	// The same path in other case names the same import.
	CHECK(ImportCache::GetPath(assets / "data" / "level.json", "texture", 1, "use 0", ".btex") == cached);

	FileSystem::UnmountPacks();
	CHECK_FALSE(FileSystem::HasMountedPacks());
	CHECK(FileSystem::ReadTextFile(assets / "Data" / "Level.json") == "changed on disk");
	CHECK_FALSE(FileSystem::Exists(assets / "Scripts" / "Player.forge"));
}
