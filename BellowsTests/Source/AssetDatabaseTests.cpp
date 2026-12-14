#include <doctest/doctest.h>

#include "TestUtilities.h"

#include "Bellows/Asset/AssetDatabase.h"
#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Asset/MeshImporter.h"
#include "Bellows/Core/FileSystem.h"
#include "Bellows/Renderer/Material.h"
#include "Bellows/Scene/Components.h"
#include "Bellows/Scene/Entity.h"
#include "Bellows/Scene/Scene.h"
#include "Bellows/Scene/SceneSerializer.h"

#include <filesystem>
#include <string>

using namespace Bellows;

namespace {

	// A project's assets: a texture, a model, a material naming the texture, a scene naming the model and
	// the material, and a script naming the model in its text.
	struct Project
	{
		std::filesystem::path Root;

		explicit Project(const char* name)
		{
			const std::filesystem::path base = BellowsTests::GetTestOutputDirectory() / name;
			std::filesystem::remove_all(base);
			Root = base / "Assets";
			REQUIRE(FileSystem::WriteTextFile(Root / "Textures" / "Bark.png", "png"));
			REQUIRE(FileSystem::WriteTextFile(Root / "Models" / "Tree.glb", "glb"));
			REQUIRE(FileSystem::WriteTextFile(Root / "Models" / "Treehouse.glb", "glb"));
			REQUIRE(FileSystem::WriteTextFile(Root / "Materials" / "Bark.bmat", R"({ "Name": "Bark", "AlbedoMap": "Textures/Bark.png" })"));
			REQUIRE(FileSystem::WriteTextFile(Root / "Scripts" / "Grow.py", "model = 'Models/Tree.glb'\n"));
			AssetManager::SetAssetDirectory(Root);
			AssetDatabase::Clear();
		}

		~Project()
		{
			AssetDatabase::Clear();
			AssetManager::SetAssetDirectory({});
		}

		std::filesystem::path operator/(const std::string& path) const { return Root / path; }
	};

	void SaveForestScene(const Project& project)
	{
		Scene scene("Forest");
		Entity tree = scene.CreateEntity("Tree");
		MeshRendererComponent& renderer = tree.AddComponent<MeshRendererComponent>();
		renderer.MeshPath = "Models/Tree.glb";
		renderer.MaterialPath = "Materials/Bark.bmat";
		REQUIRE(SceneSerializer::Serialize(scene, project / "Scenes/Forest.bscene"));
	}

	Json ReadJson(const std::filesystem::path& path)
	{
		const std::optional<std::string> text = FileSystem::ReadTextFile(path);
		REQUIRE(text);
		return ParseJson(*text);
	}

}

TEST_CASE("Asset IDs: made once in the .bimport, kept with the import settings, and never changed")
{
	Project project("AssetIDsMade");
	const std::filesystem::path model = project / "Models/Tree.glb";
	CHECK_FALSE(AssetDatabase::ReadID(model));
	const std::optional<UUID> id = AssetDatabase::EnsureID(model);
	REQUIRE(id);
	CHECK(id->IsValid());
	CHECK(AssetDatabase::ReadID(model) == id);
	CHECK(AssetDatabase::EnsureID(model) == id);

	// Saving the model's import settings keeps its ID, and its ID keeps the settings.
	MeshImportSettings settings;
	settings.Front = ModelFront::PositiveZ;
	settings.Clips["Sway"].Events.push_back({ 0.5f, "rustle" });
	REQUIRE(settings.Save(model));
	CHECK(AssetDatabase::ReadID(model) == id);
	const std::optional<MeshImportSettings> loaded = MeshImportSettings::Load(model);
	REQUIRE(loaded);
	CHECK(loaded->Front == ModelFront::PositiveZ);
	CHECK(loaded->Clips.at("Sway").Events.size() == 1);
	settings.Clips.clear();
	REQUIRE(settings.Save(model));
	CHECK_FALSE(ReadJson(AssetDatabase::GetSidecarPath(model)).contains("Clips"));
	CHECK(AssetDatabase::ReadID(model) == id);

	// Keys Bellows doesn't know are kept too, and a damaged .bimport is written again with an ID.
	REQUIRE(AssetDatabase::EditSidecar(model, [](Json& json) { json["Forge"] = "kept"; }));
	REQUIRE(settings.Save(model));
	CHECK(ReadJson(AssetDatabase::GetSidecarPath(model))["Forge"] == "kept");
	REQUIRE(FileSystem::WriteTextFile(AssetDatabase::GetSidecarPath(project / "Textures/Bark.png"), "{ damaged"));
	CHECK_FALSE(AssetDatabase::ReadID(project / "Textures/Bark.png"));
	CHECK(AssetDatabase::EnsureID(project / "Textures/Bark.png"));
	REQUIRE(FileSystem::WriteTextFile(AssetDatabase::GetSidecarPath(project / "Textures/Bark.png"), R"({ "ID": "not a number" })"));
	CHECK_FALSE(AssetDatabase::ReadID(project / "Textures/Bark.png"));
}

TEST_CASE("Asset IDs: only assets something names get one, a copied .bimport gets a new one, and IDs find moved assets")
{
	Project project("AssetIDsScan");
	// Reading IDs writes nothing: an asset gets its ID when something that names it is saved.
	AssetDatabase::Scan();
	for (const char* path : { "Textures/Bark.png", "Models/Tree.glb", "Materials/Bark.bmat", "Scripts/Grow.py" })
	{
		INFO(path);
		CHECK_FALSE(FileSystem::Exists(project / (std::string(path) + ".bimport")));
	}
	const std::optional<UUID> original = AssetDatabase::EnsureID(project / "Models/Tree.glb");
	REQUIRE(original);

	// A file copied outside Bellows with its .bimport has the same ID: the copy gets a new one when it's
	// named, and the original keeps its own.
	std::filesystem::copy_file(project / "Models/Tree.glb", project / "Models/Tree2.glb");
	std::filesystem::copy_file(project / "Models/Tree.glb.bimport", project / "Models/Tree2.glb.bimport");
	const std::optional<UUID> copy = AssetDatabase::EnsureID(project / "Models/Tree2.glb");
	REQUIRE(copy);
	CHECK(*copy != *original);
	CHECK(AssetDatabase::ReadID(project / "Models/Tree2.glb") == copy);
	CHECK(AssetDatabase::EnsureID(project / "Models/Tree.glb") == original);

	// Moved outside Bellows with its .bimport: its ID finds it where it is now.
	CHECK(AssetDatabase::FindPath(*original) == std::optional<std::string>("Models/Tree.glb"));
	std::filesystem::create_directories(project / "Plants");
	std::filesystem::rename(project / "Models/Tree.glb", project / "Plants/Oak.glb");
	std::filesystem::rename(project / "Models/Tree.glb.bimport", project / "Plants/Oak.glb.bimport");
	CHECK(AssetDatabase::FindPath(*original) == std::optional<std::string>("Plants/Oak.glb"));
	CHECK(AssetDatabase::FindPath(*copy) == std::optional<std::string>("Models/Tree2.glb"));
	CHECK_FALSE(AssetDatabase::FindPath(UUID(12345)));
}

TEST_CASE("Asset IDs: a scene and a material find what they name after it's moved outside Bellows")
{
	Project project("AssetIDsResolve");
	SaveForestScene(project);
	// The scene keeps each named asset's ID; names that aren't assets aren't kept.
	const Json scene = ReadJson(project / "Scenes/Forest.bscene");
	REQUIRE(scene.contains("AssetIDs"));
	CHECK(scene["AssetIDs"].size() == 2);
	CHECK(scene["AssetIDs"]["Models/Tree.glb"] == std::to_string(static_cast<uint64_t>(*AssetDatabase::ReadID(project / "Models/Tree.glb"))));
	CHECK(scene["AssetIDs"].contains("Materials/Bark.bmat"));

	// The material, saved by Bellows, keeps its texture's.
	Ref<Material> bark = AssetManager::LoadMaterialFile(project / "Materials/Bark.bmat");
	REQUIRE(bark);
	REQUIRE(AssetManager::SaveMaterial(bark, "Materials/Bark.bmat"));
	CHECK(ReadJson(project / "Materials/Bark.bmat")["AssetIDs"].contains("Textures/Bark.png"));

	// Moved in a file manager, each with its .bimport.
	std::filesystem::create_directories(project / "Plants");
	std::filesystem::rename(project / "Models/Tree.glb", project / "Plants/Oak.glb");
	std::filesystem::rename(project / "Models/Tree.glb.bimport", project / "Plants/Oak.glb.bimport");
	std::filesystem::rename(project / "Textures/Bark.png", project / "Textures/OakBark.png");
	std::filesystem::rename(project / "Textures/Bark.png.bimport", project / "Textures/OakBark.png.bimport");

	Scene loaded;
	REQUIRE(SceneSerializer::Deserialize(loaded, project / "Scenes/Forest.bscene"));
	bool found = false;
	loaded.GetRegistry().view<MeshRendererComponent>().each([&found](const MeshRendererComponent& renderer)
		{
			CHECK(renderer.MeshPath == "Plants/Oak.glb");
			CHECK(renderer.MaterialPath == "Materials/Bark.bmat");
			found = true;
		});
	CHECK(found);
	bark = AssetManager::LoadMaterialFile(project / "Materials/Bark.bmat");
	REQUIRE(bark);
	CHECK(bark->AlbedoMapPath == "Textures/OakBark.png");

	// A damaged table changes nothing and stops nothing.
	Json damaged = ReadJson(project / "Scenes/Forest.bscene");
	damaged["AssetIDs"] = Json { { "Models/Gone.glb", 42 }, { "", "7" }, { "Models/Gone2.glb", "x" } };
	CHECK(AssetDatabase::ResolveMovedAssets(damaged, "test") == 0);
	damaged["AssetIDs"] = "not a table";
	CHECK(AssetDatabase::ResolveMovedAssets(damaged, "test") == 0);
}

TEST_CASE("Asset references: found in scenes, materials, .gltf files and scripts, and rewritten on renames")
{
	Project project("AssetReferences");
	SaveForestScene(project);
	REQUIRE(FileSystem::WriteTextFile(project / "Models/Bush.gltf", R"({ "asset": { "version": "2.0" }, "images": [ { "uri": "../Textures/Bark.png" } ] })"));

	CHECK(AssetDatabase::FindUsers("Models/Tree.glb") == std::vector<std::string> { "Scenes/Forest.bscene" });
	CHECK(AssetDatabase::FindUsers("Textures/Bark.png") == std::vector<std::string> { "Materials/Bark.bmat", "Models/Bush.gltf" });
	CHECK(AssetDatabase::FindUsers("Models") == std::vector<std::string> { "Scenes/Forest.bscene" });
	CHECK(AssetDatabase::FindUsers("Models/Tree").empty());				// Not Models/Tree.glb, nor Treehouse
	CHECK(AssetDatabase::FindScriptMentions("Models/Tree.glb") == std::vector<std::string> { "Scripts/Grow.py" });
	CHECK(AssetDatabase::FindScriptMentions("Models") == std::vector<std::string> { "Scripts/Grow.py" });
	CHECK(AssetDatabase::FindScriptMentions("Textures/Bark.png").empty());

	// A file renamed: the scene names the new name, in its components and its ID table, and only there.
	std::vector<std::string> errors;
	CHECK(AssetDatabase::RewriteReferences("Models/Tree.glb", "Models/Oak.glb", errors) == std::vector<std::string> { "Scenes/Forest.bscene" });
	CHECK(errors.empty());
	Json scene = ReadJson(project / "Scenes/Forest.bscene");
	CHECK(scene["AssetIDs"].contains("Models/Oak.glb"));
	CHECK_FALSE(scene["AssetIDs"].contains("Models/Tree.glb"));
	CHECK(scene.dump().find("\"Models/Oak.glb\"") != std::string::npos);
	CHECK(scene.dump().find("Models/Tree.glb") == std::string::npos);

	// A folder renamed: everything in it, not a folder that only starts the same.
	CHECK(AssetDatabase::RewriteReferences("Materials", "Surfaces", errors) == std::vector<std::string> { "Scenes/Forest.bscene" });
	scene = ReadJson(project / "Scenes/Forest.bscene");
	CHECK(scene.dump().find("\"Surfaces/Bark.bmat\"") != std::string::npos);
	Json other = { { "A", "Models/Treehouse.glb" }, { "B", "Models/Tree.glb/x" } };
	CHECK(AssetDatabase::RewritePaths(other, "Models/Tree.glb", "Models/Oak.glb"));
	CHECK(other["A"] == "Models/Treehouse.glb");
	CHECK(other["B"] == "Models/Oak.glb/x");
	CHECK_FALSE(AssetDatabase::RewritePaths(other, "Nothing", "Else"));
}
