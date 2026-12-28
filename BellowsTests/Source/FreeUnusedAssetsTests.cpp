#include <doctest/doctest.h>

#include "TestUtilities.h"

#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Core/Application.h"
#include "Bellows/Core/FileSystem.h"
#include "Bellows/Renderer/RenderDevice.h"
#include "Bellows/Scene/Components.h"
#include "Bellows/Scene/Entity.h"
#include "Bellows/Scene/Scene.h"
#include "Bellows/Scene/SceneSerializer.h"
#include "Bellows/Scene/SpriteFrames.h"

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

using namespace Bellows;

namespace {

	// Six copies of one model under different names, as six pets would be: each is its own cached model.
	std::filesystem::path MakePetAssets()
	{
		const std::filesystem::path assets = BellowsTests::GetTestOutputDirectory() / "FreeUnusedAssets";
		std::filesystem::remove_all(assets);
		const std::filesystem::path source = BellowsTests::GetSourceDirectory();
		std::filesystem::create_directories(assets / "Models");
		std::filesystem::create_directories(assets / "Textures");
		for (int pet = 1; pet <= 6; pet++)
			std::filesystem::copy_file(source / "BellowsTests/Data/SkinnedColumn.glb", assets / "Models" / ("Pet" + std::to_string(pet) + ".glb"));
		for (const char* name : { "Hero", "Tiles", "Crate" })
			std::filesystem::copy_file(source / "Projects/FeatureTest2D/Assets/Textures" / (std::string(name) + ".png"), assets / "Textures" / (std::string(name) + ".png"));
		REQUIRE(FileSystem::WriteTextFile(assets / "Materials" / "Tiled.bmat", R"({ "Name": "Tiled", "AlbedoMap": "Textures/Tiles.png" })"));
		return assets;
	}

	std::string PetPath(int pet)
	{
		return "Models/Pet" + std::to_string(pet) + ".glb";
	}

	// Restores the asset folder even if a check stops the test.
	struct AssetFolder
	{
		explicit AssetFolder(const std::filesystem::path& path) { AssetManager::SetAssetDirectory(path); }
		~AssetFolder() { AssetManager::SetAssetDirectory({}); }
	};

}

TEST_CASE("[gpu] free_unused_assets frees the models, materials and textures nothing uses, and keeps the rest")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();
	AssetFolder folder(MakePetAssets());

	Scene scene("Nursery");
	Entity pet = scene.CreateEntity("Pet");
	MeshRendererComponent& renderer = pet.AddComponent<MeshRendererComponent>();

	// One pet after another on the same entity, as a game shows them: each stays cached when the next comes.
	std::vector<std::weak_ptr<Mesh>> shown;
	for (int index = 1; index <= 6; index++)
	{
		renderer.MeshPath = PetPath(index);
		scene.OnUpdateEditor(Timestep(1.0f / 60.0f));
		REQUIRE(renderer.RuntimeMesh);
		CHECK(renderer.RuntimeMesh == AssetManager::GetMesh(PetPath(index)));
		shown.push_back(renderer.RuntimeMesh);
	}
	for (const std::weak_ptr<Mesh>& mesh : shown)
		CHECK_FALSE(mesh.expired());

	// A material file and its texture, used once and let go; and one a script still holds.
	std::weak_ptr<Material> letGo = AssetManager::GetMaterial("Materials/Tiled.bmat");
	REQUIRE_FALSE(letGo.expired());
	std::weak_ptr<Texture2D> letGoTexture = letGo.lock()->GetAlbedoMap();
	REQUIRE_FALSE(letGoTexture.expired());
	const Ref<Texture2D> held = AssetManager::GetTexture("Textures/Hero.png", TextureColorSpace::Linear);
	REQUIRE(held);

	// The five pets no longer shown go, with the material and its texture; the shown pet and the held texture stay.
	CHECK(Scene::FreeUnusedAssets() >= 7);
	for (size_t index = 0; index + 1 < shown.size(); index++)
	{
		CAPTURE(index);
		CHECK(shown[index].expired());
	}
	CHECK_FALSE(shown.back().expired());
	CHECK(renderer.RuntimeMesh == AssetManager::GetMesh(PetPath(6)));
	CHECK(letGo.expired());
	CHECK(letGoTexture.expired());
	CHECK(AssetManager::GetTexture("Textures/Hero.png", TextureColorSpace::Linear) == held);

	// Nothing left to free, and a freed pet shown again is loaded from its file again.
	CHECK(Scene::FreeUnusedAssets() == 0);
	renderer.MeshPath = PetPath(1);
	scene.OnUpdateEditor(Timestep(1.0f / 60.0f));
	REQUIRE(renderer.RuntimeMesh);
	CHECK(renderer.RuntimeMesh->GetVertexBuffer());
	CHECK(RenderDevice::GetValidationErrorCount() == 0);
}

TEST_CASE("[gpu] Freeing keeps the images a sprite animation shows by name, not only the frame it shows now")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	AssetFolder folder(MakePetAssets());

	Scene scene("Flipbook");
	SpriteAnimatorComponent& animator = scene.CreateEntity("Walker").AddComponent<SpriteAnimatorComponent>();
	Ref<SpriteFrames> frames = CreateRef<SpriteFrames>();
	SpriteClip walk;
	walk.Name = "Walk";
	for (const char* image : { "Textures/Hero.png", "Textures/Crate.png" })
	{
		SpriteFrame frame;
		frame.Texture = image;
		walk.Frames.push_back(frame);
	}
	REQUIRE(frames->AddClip(walk));
	animator.RuntimeFrames = frames;

	// The second frame's image isn't held by anything but the cache while the first one shows.
	std::weak_ptr<Texture2D> secondFrame = AssetManager::GetTexture("Textures/Crate.png", TextureColorSpace::Linear);
	std::weak_ptr<Texture2D> unrelated = AssetManager::GetTexture("Textures/Tiles.png", TextureColorSpace::Linear);
	REQUIRE_FALSE(secondFrame.expired());
	Scene::FreeUnusedAssets();
	CHECK_FALSE(secondFrame.expired());
	CHECK(unrelated.expired());

	// Once the animation is gone, so is its image.
	animator.RuntimeFrames = nullptr;
	Scene::FreeUnusedAssets();
	CHECK(secondFrame.expired());
}

TEST_CASE("[gpu] load_scene frees what the old scene used and the new one doesn't")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();
	AssetFolder folder(MakePetAssets());

	// The training scene shows pets 2 and 3; the nursery shows 1 and 2.
	Scene training("Training");
	for (int pet : { 2, 3 })
		training.CreateEntity("Pet " + std::to_string(pet)).AddComponent<MeshRendererComponent>().MeshPath = PetPath(pet);
	const Json trainingJson = SceneSerializer::SerializeToJson(training);

	Ref<Scene> play = CreateRef<Scene>("Nursery");
	for (int pet : { 1, 2 })
		play->CreateEntity("Pet " + std::to_string(pet)).AddComponent<MeshRendererComponent>().MeshPath = PetPath(pet);
	play->OnRuntimeStart();
	play->OnUpdateRuntime(Timestep(1.0f / 60.0f));
	std::weak_ptr<Mesh> first = AssetManager::GetMesh(PetPath(1));
	std::weak_ptr<Mesh> second = AssetManager::GetMesh(PetPath(2));
	REQUIRE_FALSE(first.expired());

	REQUIRE(play->ChangeScene(trainingJson, "Scenes/Training.bscene"));
	// Pet 1 only the nursery showed: gone. Pet 2 both show: the same model, not loaded again.
	CHECK(first.expired());
	CHECK_FALSE(second.expired());
	Entity third = play->FindEntityByName("Pet 3");
	REQUIRE(third);
	CHECK(third.GetComponent<MeshRendererComponent>().RuntimeMesh);
	play->OnRuntimeStop();
	CHECK(RenderDevice::GetValidationErrorCount() == 0);
}
