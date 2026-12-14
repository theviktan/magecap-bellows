#include <doctest/doctest.h>

#include "TestUtilities.h"

#include "AssetFiles.h"

#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Core/FileSystem.h"
#include "Bellows/Core/Platform.h"

#include <filesystem>
#include <string>

using namespace Bellows;

namespace {

	// A project's assets: a model with its import settings, a script, and an empty folder.
	struct TestAssets
	{
		std::filesystem::path Root;
		std::filesystem::path Model, Settings, Script, Folder;
		std::string PreviousDataHome;
		std::filesystem::path Trash;

		explicit TestAssets(const char* name)
		{
			const std::filesystem::path base = BellowsTests::GetTestOutputDirectory() / name;
			std::filesystem::remove_all(base);
			Root = base / "Assets";
			Model = Root / "Models" / "Crate.glb";
			Settings = Root / "Models" / "Crate.glb.bimport";
			Script = Root / "Scripts" / "Player.py";
			Folder = Root / "Props";
			REQUIRE(FileSystem::WriteTextFile(Model, "model"));
			REQUIRE(FileSystem::WriteTextFile(Settings, "{ \"FrontFaces\": \"+Z\" }"));
			REQUIRE(FileSystem::WriteTextFile(Script, "print('hi')"));
			REQUIRE(FileSystem::CreateDirectories(Folder));
			AssetManager::SetAssetDirectory(Root);

			// The Trash goes in the test's own folder (freedesktop.org's $XDG_DATA_HOME/Trash).
			PreviousDataHome = Platform::GetEnvVar("XDG_DATA_HOME");
			REQUIRE(Platform::SetEnvVar("XDG_DATA_HOME", (base / "DataHome").string()));
			Trash = base / "DataHome" / "Trash";
		}

		~TestAssets()
		{
			Platform::SetEnvVar("XDG_DATA_HOME", PreviousDataHome);
			AssetManager::SetAssetDirectory({});
		}
	};

}

TEST_CASE("A model's import settings are its companion and stay out of the Content panel")
{
	TestAssets assets("AssetFilesCompanions");
	REQUIRE(AssetFiles::GetCompanionFiles(assets.Model).size() == 1);
	CHECK(AssetFiles::GetCompanionFiles(assets.Model)[0] == assets.Settings);
	CHECK(AssetFiles::GetCompanionFiles(assets.Script).empty());
	CHECK(AssetFiles::GetCompanionFiles(assets.Folder).empty());
	CHECK(AssetFiles::IsCompanionFile(assets.Settings));
	CHECK_FALSE(AssetFiles::IsCompanionFile(assets.Model));
}

TEST_CASE("Renaming and moving a model takes its import settings with it")
{
	TestAssets assets("AssetFilesMove");
	std::string error;

	REQUIRE(AssetFiles::Rename(assets.Model, "Barrel.glb", error));
	const std::filesystem::path renamed = assets.Root / "Models" / "Barrel.glb";
	CHECK(FileSystem::Exists(renamed));
	CHECK(FileSystem::Exists(assets.Root / "Models" / "Barrel.glb.bimport"));
	CHECK_FALSE(FileSystem::Exists(assets.Model));
	CHECK_FALSE(FileSystem::Exists(assets.Settings));

	REQUIRE(AssetFiles::Move(renamed, assets.Folder, error));
	CHECK(FileSystem::Exists(assets.Folder / "Barrel.glb"));
	CHECK(FileSystem::Exists(assets.Folder / "Barrel.glb.bimport"));
	CHECK(FileSystem::ReadTextFile(assets.Folder / "Barrel.glb.bimport") == "{ \"FrontFaces\": \"+Z\" }");

	// A folder moves with everything in it, but never into itself.
	REQUIRE(AssetFiles::Move(assets.Folder, assets.Root / "Scripts", error));
	CHECK(FileSystem::Exists(assets.Root / "Scripts" / "Props" / "Barrel.glb.bimport"));
	CHECK_FALSE(AssetFiles::Move(assets.Root / "Scripts", assets.Root / "Scripts" / "Props", error));
	CHECK(error.find("inside itself") != std::string::npos);
}

TEST_CASE("Changing only an asset's capitals renames it, with its import settings")
{
	TestAssets assets("AssetFilesCapitals");
	std::string error;
	REQUIRE(AssetFiles::Rename(assets.Model, "crate.glb", error));
	// On a case-insensitive drive (Windows) the name changes in place; elsewhere it is a new name.
	bool found = false, settingsFound = false;
	for (const auto& entry : std::filesystem::directory_iterator(assets.Root / "Models"))
	{
		found = found || entry.path().filename() == "crate.glb";
		settingsFound = settingsFound || entry.path().filename() == "crate.glb.bimport";
	}
	CHECK(found);
	CHECK(settingsFound);
}

TEST_CASE("Renames stay in their folder, and nothing moves out of the assets or over another file")
{
	TestAssets assets("AssetFilesRefused");
	std::string error;
	for (const char* name : { "", ".", "..", "../Crate.glb", "Models/Crate2.glb", "..\\Crate.glb", "C:\\Crate.glb", "/tmp/Crate.glb", "Crate?.glb", "Crate.glb.",
		"CON", "nul.glb", "Com1.glb", "LPT9", "aux.tar.gz" })
	{
		CAPTURE(name);
		CHECK(AssetFiles::CheckNewName(name));
		CHECK_FALSE(AssetFiles::Rename(assets.Model, name, error));
	}
	CHECK_FALSE(AssetFiles::CheckNewName("Crate (old).glb"));
	CHECK_FALSE(AssetFiles::CheckNewName("Console.glb"));
	CHECK_FALSE(AssetFiles::CheckNewName("COM10.glb"));
	CHECK_FALSE(AssetFiles::CheckNewName("COM0"));
	CHECK(FileSystem::Exists(assets.Model));
	CHECK(FileSystem::Exists(assets.Settings));

	// Outside the asset folder: moving there, and moving or deleting from there.
	CHECK_FALSE(AssetFiles::Move(assets.Model, assets.Root.parent_path(), error));
	CHECK(error.find("asset folder") != std::string::npos);
	const std::filesystem::path outside = assets.Root.parent_path() / "Outside.txt";
	REQUIRE(FileSystem::WriteTextFile(outside, "not an asset"));
	CHECK_FALSE(AssetFiles::Move(outside, assets.Folder, error));
	CHECK_FALSE(AssetFiles::Delete(outside, error));
	CHECK_FALSE(AssetFiles::Delete(assets.Root, error));
	CHECK(FileSystem::Exists(outside));
	CHECK(FileSystem::Exists(assets.Root));

	// A name already taken, by the asset or by its settings: nothing changes.
	REQUIRE(FileSystem::WriteTextFile(assets.Root / "Models" / "Taken.glb", "other"));
	CHECK_FALSE(AssetFiles::Rename(assets.Model, "Taken.glb", error));
	CHECK(error.find("already exists") != std::string::npos);
	REQUIRE(FileSystem::WriteTextFile(assets.Root / "Models" / "Free.glb.bimport", "stray settings"));
	CHECK_FALSE(AssetFiles::Rename(assets.Model, "Free.glb", error));
	CHECK(FileSystem::Exists(assets.Model));
	CHECK(FileSystem::Exists(assets.Settings));
	CHECK_FALSE(FileSystem::Exists(assets.Root / "Models" / "Free.glb"));
}

TEST_CASE("A new file's path follows the same name rules in every folder")
{
	for (const char* path : { "Scripts/NUL.forge", "Scripts/con.py", "CON/Player.forge", "Scripts\\Aux\\Enemy.forge", "Scripts//Player.forge",
		"Scripts/Player?.forge", "Scripts/../Player.forge", "Scripts/" })
	{
		CAPTURE(path);
		CHECK(AssetFiles::CheckNewPath(path));
	}
	CHECK(AssetFiles::CheckNewPath("Scripts/NUL.forge")->find("'NUL.forge'") != std::string::npos);
	CHECK_FALSE(AssetFiles::CheckNewPath("Scripts/Player.forge"));
	CHECK_FALSE(AssetFiles::CheckNewPath("Scripts\\Enemies\\Bat.py"));
	CHECK_FALSE(AssetFiles::CheckNewPath("Console.forge"));
}

TEST_CASE("Deleting an asset moves it and its import settings to the Trash, where they can be restored")
{
	TestAssets assets("AssetFilesDelete");
	std::string error;
	REQUIRE(AssetFiles::Delete(assets.Model, error));
	CHECK(error.empty());
	CHECK_FALSE(FileSystem::Exists(assets.Model));
	CHECK_FALSE(FileSystem::Exists(assets.Settings));

#if !defined(BW_PLATFORM_WINDOWS)
	// freedesktop.org's layout: the file in files/, a note of where it was in info/.
	CHECK(FileSystem::ReadTextFile(assets.Trash / "files" / "Crate.glb") == "model");
	CHECK(FileSystem::Exists(assets.Trash / "files" / "Crate.glb.bimport"));
	const std::optional<std::string> info = FileSystem::ReadTextFile(assets.Trash / "info" / "Crate.glb.trashinfo");
	REQUIRE(info);
	CHECK(info->rfind("[Trash Info]\nPath=/", 0) == 0);
	CHECK(info->find("/Models/Crate.glb\n") != std::string::npos);
	CHECK(info->find("DeletionDate=") != std::string::npos);

	// A second file of the same name gets its own place, and names are percent-encoded.
	REQUIRE(FileSystem::WriteTextFile(assets.Model, "second"));
	REQUIRE(AssetFiles::Delete(assets.Model, error));
	CHECK(FileSystem::ReadTextFile(assets.Trash / "files" / "Crate.glb.2") == "second");
	const std::filesystem::path spaced = assets.Root / "Big Crate.glb";
	REQUIRE(FileSystem::WriteTextFile(spaced, "spaced"));
	REQUIRE(AssetFiles::Delete(spaced, error));
	CHECK(FileSystem::ReadTextFile(assets.Trash / "info" / "Big Crate.glb.trashinfo")->find("/Big%20Crate.glb\n") != std::string::npos);
#endif

	// A folder goes whole.
	REQUIRE(FileSystem::WriteTextFile(assets.Folder / "Inside.txt", "inside"));
	REQUIRE(AssetFiles::Delete(assets.Folder, error));
	CHECK_FALSE(FileSystem::Exists(assets.Folder));
	CHECK_FALSE(Platform::MoveToTrash(assets.Folder, error));
	CHECK(error.find("doesn't exist") != std::string::npos);
}

TEST_CASE("Renaming keeps an asset's file type: the name box edits the name, and another file type is refused")
{
	TestAssets assets("AssetFilesKeepType");
	const std::filesystem::path material = assets.Root / "Materials" / "wood.bmat";
	REQUIRE(FileSystem::WriteTextFile(material, "{}"));

	// The box starts with the name alone; the type is kept beside it. A folder has no type to keep.
	CHECK(AssetFiles::GetKeptFileType(material) == ".bmat");
	CHECK(AssetFiles::GetEditableName(material) == "wood");
	CHECK(AssetFiles::GetKeptFileType(assets.Folder).empty());
	CHECK(AssetFiles::GetEditableName(assets.Folder) == "Props");
	CHECK(AssetFiles::GetEditableName(assets.Model) == "Crate");

	// Ron's case: "Wood" gives Wood.bmat, not a file named Wood. Typing the type anyway doesn't double it.
	std::string name;
	CHECK_FALSE(AssetFiles::MakeNewName(material, "Wood", name).has_value());
	CHECK(name == "Wood.bmat");
	CHECK_FALSE(AssetFiles::MakeNewName(material, "Wood.bmat", name).has_value());
	CHECK(name == "Wood.bmat");
	CHECK_FALSE(AssetFiles::MakeNewName(material, "Wood.BMAT", name).has_value());
	CHECK(name == "Wood.bmat");
	// A dot that isn't a file type stays part of the name.
	CHECK_FALSE(AssetFiles::MakeNewName(material, "Wood.v2", name).has_value());
	CHECK(name == "Wood.v2.bmat");

	// Another file type is refused, saying why, instead of turning the material into something else.
	name.clear();
	const std::optional<std::string> png = AssetFiles::MakeNewName(material, "Wood.png", name);
	REQUIRE(png.has_value());
	CHECK(png->find("'.png' is another file type") != std::string::npos);
	CHECK(name.empty());
	CHECK(AssetFiles::MakeNewName(assets.Script, "Player.forge", name).has_value());
	CHECK(AssetFiles::MakeNewName(assets.Model, "Crate.bprefab", name).has_value());

	// Empty names, and names the type would hide a problem in, are refused too.
	CHECK(AssetFiles::MakeNewName(material, "", name).has_value());
	CHECK(AssetFiles::MakeNewName(material, ".bmat", name).has_value());
	CHECK(AssetFiles::MakeNewName(material, "Wood.", name).has_value());
	CHECK(AssetFiles::MakeNewName(material, "Wood ", name).has_value());
	CHECK(AssetFiles::MakeNewName(material, "CON", name).has_value());
	CHECK(AssetFiles::MakeNewName(material, "Wo/od", name).has_value());

	// A folder's name is used as typed, dots and all.
	CHECK_FALSE(AssetFiles::MakeNewName(assets.Folder, "Props.old", name).has_value());
	CHECK(name == "Props.old");

	// And the rename itself: the model keeps .glb and its import settings follow.
	REQUIRE_FALSE(AssetFiles::MakeNewName(assets.Model, "Barrel", name).has_value());
	std::string error;
	REQUIRE(AssetFiles::Rename(assets.Model, name, error));
	CHECK(FileSystem::Exists(assets.Root / "Models" / "Barrel.glb"));
	CHECK(FileSystem::Exists(assets.Root / "Models" / "Barrel.glb.bimport"));
}

TEST_CASE("Renaming, moving and deleting a scene takes its baked navmesh and GI with it")
{
	TestAssets assets("AssetFilesSceneBakes");
	const std::filesystem::path scenes = assets.Root / "Scenes";
	REQUIRE(FileSystem::WriteTextFile(scenes / "Main.bscene", "{}"));
	REQUIRE(FileSystem::WriteTextFile(scenes / "Main.bnav", "nav"));
	REQUIRE(FileSystem::WriteTextFile(scenes / "Main.bgi", "gi"));
	REQUIRE(FileSystem::WriteTextFile(scenes / "Main.bgi.bimport", "{ \"ID\": \"7\" }"));
	CHECK(AssetFiles::GetCompanionFiles(scenes / "Main.bscene").size() == 3);

	std::string error;
	REQUIRE(AssetFiles::Rename(scenes / "Main.bscene", "Level.bscene", error));
	CHECK(FileSystem::Exists(scenes / "Level.bnav"));
	CHECK(FileSystem::Exists(scenes / "Level.bgi"));
	CHECK(FileSystem::ReadTextFile(scenes / "Level.bgi.bimport") == "{ \"ID\": \"7\" }");
	CHECK_FALSE(FileSystem::Exists(scenes / "Main.bnav"));
	CHECK_FALSE(FileSystem::Exists(scenes / "Main.bgi"));

	REQUIRE(AssetFiles::Move(scenes / "Level.bscene", assets.Folder, error));
	CHECK(FileSystem::Exists(assets.Folder / "Level.bnav"));
	CHECK(FileSystem::Exists(assets.Folder / "Level.bgi"));

	// A scene whose baked file already has the new name isn't renamed over it.
	REQUIRE(FileSystem::WriteTextFile(assets.Folder / "Other.bgi", "other"));
	CHECK_FALSE(AssetFiles::Rename(assets.Folder / "Level.bscene", "Other.bscene", error));
	CHECK(error.find("Other.bgi") != std::string::npos);
	CHECK(FileSystem::Exists(assets.Folder / "Level.bscene"));
	CHECK(FileSystem::ReadTextFile(assets.Folder / "Other.bgi") == "other");
}
