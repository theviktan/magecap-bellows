#include <doctest/doctest.h>

#include "TestUtilities.h"

#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Core/Application.h"
#include "Bellows/Core/FileSystem.h"
#include "Bellows/Math/Math.h"
#include "Bellows/Renderer/Material.h"
#include "Bellows/Renderer/Mesh.h"
#include "Bellows/Renderer/RenderDevice.h"
#include "Bellows/Renderer/SceneRenderer.h"
#include "Bellows/Scene/Components.h"
#include "Bellows/Scene/Entity.h"
#include "Bellows/Scene/Scene.h"
#include "Bellows/Scene/SceneSerializer.h"
#include "Bellows/Scene/SpriteFrames.h"

#include <glm/gtc/matrix_transform.hpp>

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

	// What the asset cache counts as two frames later: what was asked for this frame or the last is kept.
	size_t FreeNow()
	{
		AssetManager::AdvanceFrame();
		AssetManager::AdvanceFrame();
		return Scene::FreeUnusedAssets();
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
	CHECK(FreeNow() >= 7);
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
	CHECK(FreeNow() == 0);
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
	FreeNow();
	CHECK_FALSE(secondFrame.expired());
	CHECK(unrelated.expired());

	// Once the animation is gone, so is its image.
	animator.RuntimeFrames = nullptr;
	FreeNow();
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
	for (int frame = 0; frame < 3; frame++)
	{
		play->OnUpdateRuntime(Timestep(1.0f / 60.0f));
		Scene::OnEndOfFrame();
	}
	// Taken from the entities, not asked for (asking counts as using it this frame).
	std::weak_ptr<Mesh> first = play->FindEntityByName("Pet 1").GetComponent<MeshRendererComponent>().RuntimeMesh;
	std::weak_ptr<Mesh> second = play->FindEntityByName("Pet 2").GetComponent<MeshRendererComponent>().RuntimeMesh;
	REQUIRE_FALSE(first.expired());

	REQUIRE(play->ChangeScene(trainingJson, "Scenes/Training.bscene"));
	// Freed at the end of the next frame, after it has drawn: the new scene's preloads are taken up by then.
	CHECK_FALSE(first.expired());
	Scene::OnEndOfFrame();
	CHECK_FALSE(first.expired());
	play->OnUpdateRuntime(Timestep(1.0f / 60.0f));
	Scene::OnEndOfFrame();
	// Pet 1 only the nursery showed: gone. Pet 2 both show: the same model, not loaded again.
	CHECK(first.expired());
	CHECK_FALSE(second.expired());
	Entity third = play->FindEntityByName("Pet 3");
	REQUIRE(third);
	CHECK(third.GetComponent<MeshRendererComponent>().RuntimeMesh);
	play->OnRuntimeStop();
	CHECK(RenderDevice::GetValidationErrorCount() == 0);
}

TEST_CASE("[gpu] Freeing keeps what was asked for this frame or the last, and a script's materials, and frees drawn sprite images")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();
	AssetFolder folder(MakePetAssets());

	// Asked for by path each frame and not held (as the editor's thumbnails are): kept while it's asked for.
	std::weak_ptr<Texture2D> thumbnail = AssetManager::GetTexture("Textures/Tiles.png", TextureColorSpace::Linear);
	REQUIRE_FALSE(thumbnail.expired());
	AssetManager::AdvanceFrame();
	CHECK(Scene::FreeUnusedAssets() == 0);
	CHECK_FALSE(thumbnail.expired());
	AssetManager::GetTexture("Textures/Tiles.png", TextureColorSpace::Linear);
	AssetManager::AdvanceFrame();
	Scene::FreeUnusedAssets();
	CHECK_FALSE(thumbnail.expired());
	FreeNow();
	CHECK(thumbnail.expired());

	// A script's material has no file to load again: the cache keeps it.
	const std::string scriptMaterial = "Runtime/Material_FreeTest";
	{
		Ref<Material> gold = CreateRef<Material>("Gold");
		AssetManager::RegisterMaterial(scriptMaterial, gold);
	}
	FreeNow();
	CHECK(AssetManager::GetMaterial(scriptMaterial));

	// A sprite drawn by a renderer that's still around: once the sprite shows another image, the first goes.
	Scene scene("Sprites");
	SpriteRendererComponent& sprite = scene.CreateEntity("Hero").AddComponent<SpriteRendererComponent>();
	sprite.TexturePath = "Textures/Hero.png";
	SceneRenderer renderer;
	renderer.SetViewportSize(64, 64);
	RenderCamera view;
	view.Position = glm::vec3(0.0f, 0.0f, 5.0f);
	view.View = glm::lookAt(view.Position, glm::vec3(0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
	view.Projection = Math::PerspectiveProjection(glm::radians(50.0f), 1.0f, 0.1f, 100.0f);
	scene.OnUpdateEditor(Timestep(1.0f / 60.0f));
	scene.OnRender(renderer, view);
	std::weak_ptr<Texture2D> hero = AssetManager::GetTexture("Textures/Hero.png", TextureColorSpace::Linear);
	REQUIRE_FALSE(hero.expired());
	sprite.TexturePath = "Textures/Crate.png";
	scene.OnUpdateEditor(Timestep(1.0f / 60.0f));
	scene.OnRender(renderer, view);
	FreeNow();
	scene.OnRender(renderer, view);
	CHECK(hero.expired());
	CHECK(RenderDevice::GetValidationErrorCount() == 0);
}

TEST_CASE("[gpu] free_unused_assets asked for in the frame a model is replaced frees it, even when asked for every frame")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();
	AssetFolder folder(MakePetAssets());

	Ref<Scene> play = CreateRef<Scene>("Picker");
	MeshRendererComponent& renderer = play->CreateEntity("Pet").AddComponent<MeshRendererComponent>();
	renderer.MeshPath = PetPath(1);
	play->OnRuntimeStart();
	const auto frame = [&]
	{
		play->OnUpdateRuntime(Timestep(1.0f / 60.0f));
		Scene::OnEndOfFrame();
	};
	for (int count = 0; count < 3; count++)
		frame();
	std::weak_ptr<Mesh> first = renderer.RuntimeMesh;
	REQUIRE_FALSE(first.expired());

	// A script's handler: the model is replaced and the free asked for in the same frame. The Mesh
	// Renderer takes up its new model in the next frame's update, and the free runs after that frame.
	renderer.MeshPath = PetPath(2);
	Scene::RequestFreeUnusedAssets();
	Scene::OnEndOfFrame();
	CHECK_FALSE(first.expired());
	frame();
	CHECK(first.expired());
	std::weak_ptr<Mesh> second = renderer.RuntimeMesh;
	REQUIRE_FALSE(second.expired());

	// A picker that swaps and asks every frame still frees: a request doesn't put off the one waiting.
	std::vector<std::weak_ptr<Mesh>> shown;
	for (int pet = 3; pet <= 6; pet++)
	{
		renderer.MeshPath = PetPath(pet);
		Scene::RequestFreeUnusedAssets();
		frame();
		shown.push_back(renderer.RuntimeMesh);
	}
	for (int count = 0; count < 4; count++)
		frame();
	CHECK(second.expired());
	for (size_t index = 0; index + 1 < shown.size(); index++)
	{
		CAPTURE(index);
		CHECK(shown[index].expired());
	}
	CHECK_FALSE(shown.back().expired());
	play->OnRuntimeStop();
	CHECK(RenderDevice::GetValidationErrorCount() == 0);
}

TEST_CASE("[gpu] Freeing keeps an image a hidden UI image names, though it isn't shown yet")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	AssetFolder folder(MakePetAssets());

	Scene scene("Menu");
	UIImageComponent& image = scene.CreateEntity("Pause Menu").AddComponent<UIImageComponent>();
	image.TexturePath = "Textures/Crate.png";
	image.Visible = false;
	std::weak_ptr<Texture2D> preloaded = AssetManager::GetTexture("Textures/Crate.png", TextureColorSpace::Linear);
	REQUIRE_FALSE(preloaded.expired());
	FreeNow();
	CHECK_FALSE(preloaded.expired());
	image.TexturePath.clear();
	FreeNow();
	CHECK(preloaded.expired());
}

TEST_CASE("[gpu] A model the GPU had no room for is made again once something is freed")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();
	AssetFolder folder(MakePetAssets());
	// Lifts the buffer limit even if a check stops the test.
	struct BufferLimit
	{
		BufferLimit() { Mesh::SetMaxBufferBytes(64); }
		~BufferLimit() { Mesh::SetMaxBufferBytes(0); }
	} limit;

	// No tries left over from an earlier test's freeing: they last a few frames, and these use them up.
	for (int frame = 0; frame < 8; frame++)
		Mesh::RetryFailedUploads();

	Scene scene("Nursery");
	SceneRenderer renderer;
	renderer.SetViewportSize(64, 64);
	RenderCamera camera;
	camera.Position = glm::vec3(0.0f, 1.0f, 6.0f);
	camera.View = glm::lookAt(camera.Position, glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
	camera.Projection = Math::PerspectiveProjection(glm::radians(50.0f), 1.0f, 0.1f, 100.0f);

	// With no room, the pet loads but has no buffers, and isn't drawn; nothing crashes.
	Entity pet = scene.CreateEntity("Pet");
	MeshRendererComponent& petRenderer = pet.AddComponent<MeshRendererComponent>();
	petRenderer.MeshPath = PetPath(1);
	scene.OnUpdateEditor(Timestep(1.0f / 60.0f));
	scene.OnRender(renderer, camera);
	REQUIRE(petRenderer.RuntimeMesh);
	CHECK_FALSE(petRenderer.RuntimeMesh->GetVertexBuffer());

	// A second pet fails too; it's let go and freed while it waits to be tried again.
	Entity other = scene.CreateEntity("Other");
	MeshRendererComponent& otherRenderer = other.AddComponent<MeshRendererComponent>();
	otherRenderer.MeshPath = PetPath(2);
	scene.OnUpdateEditor(Timestep(1.0f / 60.0f));
	REQUIRE(otherRenderer.RuntimeMesh);
	std::weak_ptr<Mesh> otherMesh = otherRenderer.RuntimeMesh;
	scene.DestroyEntity(other);
	scene.OnUpdateEditor(Timestep(1.0f / 60.0f));

	// Room again, but nothing was freed yet: the pet isn't tried again every frame.
	Mesh::SetMaxBufferBytes(0);
	scene.OnRender(renderer, camera);
	CHECK_FALSE(petRenderer.RuntimeMesh->GetVertexBuffer());

	// Something is freed (the second pet) while there's still no room: the next frame's try fails.
	Mesh::SetMaxBufferBytes(64);
	CHECK(FreeNow() >= 1);
	CHECK(otherMesh.expired());
	scene.OnRender(renderer, camera);
	CHECK_FALSE(petRenderer.RuntimeMesh->GetVertexBuffer());

	// The tries go on for a few frames after a free (the GPU lets go of freed buffers a few frames
	// late): once there's room, the next frame makes the first pet's buffers, skin too.
	Mesh::SetMaxBufferBytes(0);
	scene.OnRender(renderer, camera);
	CHECK(petRenderer.RuntimeMesh->GetVertexBuffer());
	CHECK(petRenderer.RuntimeMesh->GetSkinVertexBuffer());
	CHECK(petRenderer.RuntimeMesh == AssetManager::GetMesh(PetPath(1)));

	// After a scene change the new scene's models can fail a frame after the free, while the GPU still
	// holds the old ones: they're tried in the frames left too.
	Mesh::NoteMemoryFreed();
	scene.OnRender(renderer, camera);
	Mesh::SetMaxBufferBytes(64);
	Entity late = scene.CreateEntity("Late");
	MeshRendererComponent& lateRenderer = late.AddComponent<MeshRendererComponent>();
	lateRenderer.MeshPath = PetPath(3);
	scene.OnUpdateEditor(Timestep(1.0f / 60.0f));
	REQUIRE(lateRenderer.RuntimeMesh);
	CHECK_FALSE(lateRenderer.RuntimeMesh->GetVertexBuffer());
	Mesh::SetMaxBufferBytes(0);
	scene.OnRender(renderer, camera);
	CHECK(lateRenderer.RuntimeMesh->GetVertexBuffer());
	CHECK(RenderDevice::GetValidationErrorCount() == 0);
}
