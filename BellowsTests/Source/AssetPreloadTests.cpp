#include <doctest/doctest.h>

#include "TestUtilities.h"

#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Asset/MeshImporter.h"
#include "Bellows/Core/Application.h"
#include "Bellows/Core/FileSystem.h"
#include "Bellows/Core/JobSystem.h"
#include "Bellows/Math/Math.h"
#include "Bellows/Renderer/DeferredGpuWork.h"
#include "Bellows/Renderer/Image.h"
#include "Bellows/Renderer/RenderDevice.h"
#include "Bellows/Renderer/Renderer.h"
#include "Bellows/Renderer/SceneRenderer.h"
#include "Bellows/Scene/Components.h"
#include "Bellows/Scene/Entity.h"
#include "Bellows/Scene/Scene.h"

#include <glm/gtc/matrix_transform.hpp>

#include <filesystem>
#include <string_view>
#include <thread>
#include <vector>

using namespace Bellows;

TEST_CASE("GPU work is recorded on a thread inside a scope and run later, in order")
{
	std::vector<int> order;
	CHECK_FALSE(DeferredGpuWork::IsDeferring());
	CHECK_FALSE(DeferredGpuWork::Defer([&] { order.push_back(0); }));

	DeferredGpuWork outer;
	DeferredGpuWork inner;
	{
		DeferredGpuWork::Scope outerScope(outer);
		CHECK(DeferredGpuWork::Defer([&] { order.push_back(1); }));
		{
			DeferredGpuWork::Scope innerScope(inner);
			CHECK(DeferredGpuWork::Defer([&] { order.push_back(10); }));
		}
		CHECK(DeferredGpuWork::Defer([&] { order.push_back(2); }));

		// Another thread has no scope of its own: its work runs where it's asked for.
		bool otherDeferred = true;
		std::thread other([&] { otherDeferred = DeferredGpuWork::IsDeferring(); });
		other.join();
		CHECK_FALSE(otherDeferred);
	}
	CHECK_FALSE(DeferredGpuWork::IsDeferring());
	CHECK(order.empty());

	outer.Run();
	CHECK(order == std::vector<int> { 1, 2 });
	CHECK(outer.IsEmpty());
	inner.Run();
	CHECK(order == std::vector<int> { 1, 2, 10 });
	outer.Run();
	CHECK(order.size() == 3);
}

namespace {

	const std::filesystem::path c_PreloadAssets = "PreloadAssets";

	std::filesystem::path MakePreloadAssets()
	{
		const std::filesystem::path assets = BellowsTests::GetTestOutputDirectory() / c_PreloadAssets;
		std::filesystem::remove_all(assets);
		const std::filesystem::path source = BellowsTests::GetSourceDirectory();
		const auto copy = [&](const std::filesystem::path& from, const std::filesystem::path& to)
		{
			std::filesystem::create_directories((assets / to).parent_path());
			std::filesystem::copy_file(source / from, assets / to);
		};
		// Small files: GPU tests run no frames, so the GPU memory of each texture made stays until the end.
		copy("BellowsTests/Data/FoundryStarterHouse.glb", "Models/House.glb");
		copy("BellowsTests/Data/SkinnedColumn.glb", "Models/SkinnedColumn.glb");
		copy("BellowsTests/Data/TwoMaterials.glb", "Models/TwoMaterials.glb");
		copy("Projects/FeatureTest2D/Assets/Textures/Hero.png", "Textures/Hero.png");
		copy("Projects/FeatureTest2D/Assets/Textures/Tiles.png", "Textures/Tiles.png");
		copy("Projects/FeatureTest2D/Assets/Textures/Crate.png", "Textures/Crate.png");
		REQUIRE(FileSystem::WriteTextFile(assets / "Materials" / "Tiled.bmat",
			R"({ "Name": "Tiled", "AlbedoMap": "Textures/Tiles.png", "NormalMap": "Textures/Crate.png" })"));
		REQUIRE(FileSystem::WriteTextFile(assets / "Models" / "Broken.glb", "not a model"));
		return assets;
	}

	Image RenderMesh(const Ref<Mesh>& mesh)
	{
		SceneRenderer renderer;
		renderer.SetViewportSize(256, 256);
		RenderCamera camera;
		// The whole model in view, seen from the front and a little above.
		const AABB bounds = mesh->GetBoundingBox();
		const glm::vec3 center = (bounds.Min + bounds.Max) * 0.5f;
		const float radius = glm::length(bounds.Max - bounds.Min) * 0.5f;
		camera.Position = center + glm::normalize(glm::vec3(0.3f, 0.4f, 1.0f)) * radius * 2.5f;
		camera.View = glm::lookAt(camera.Position, center, glm::vec3(0.0f, 1.0f, 0.0f));
		camera.NearClip = 0.05f;
		camera.FarClip = 100.0f;
		camera.Projection = Math::PerspectiveProjection(glm::radians(50.0f), 1.0f, camera.NearClip, camera.FarClip);
		renderer.BeginScene(camera);
		renderer.SubmitDirectionalLight({ glm::normalize(glm::vec3(-0.4f, -0.6f, -0.7f)), glm::vec3(1.0f), 3.0f, false });
		renderer.SubmitMesh(mesh, glm::mat4(1.0f), 1);
		renderer.EndScene();
		return Renderer::ReadbackTexture(renderer.GetFinalImage());
	}

}

TEST_CASE("[gpu] A scene's models and textures load together on many threads and match loading one by one")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	REQUIRE(JobSystem::IsInitialized());
	RenderDevice::ResetValidationErrorCount();

	const std::filesystem::path assets = MakePreloadAssets();
	AssetManager::SetAssetDirectory(assets);

	AssetPreloadList list;
	list.Meshes = { "Models/House.glb", "Models/SkinnedColumn.glb", "Models/TwoMaterials.glb", "Models/Broken.glb",
		"Models/House.glb", "Builtin/Cube" };
	list.Materials = { "Materials/Tiled.bmat", "Builtin/DefaultMaterial" };
	list.Textures = { { "Textures/Hero.png", TextureColorSpace::Linear }, { "Textures/Hero.png", TextureColorSpace::SRGB } };
	AssetManager::Preload(list);

	// Each model matches the same file imported on this thread.
	Ref<Mesh> directHouse;
	{
		for (const char* path : { "Models/House.glb", "Models/SkinnedColumn.glb", "Models/TwoMaterials.glb" })
		{
			CAPTURE(path);
			const Ref<Mesh> preloaded = AssetManager::GetMesh(path);
			REQUIRE(preloaded);
			// Asked for again, it's the same model: nothing was imported twice.
			CHECK(AssetManager::GetMesh(path) == preloaded);
			CHECK(preloaded->GetVertexBuffer());

			const Ref<Mesh> direct = MeshImporter::ImportGLTF(assets / path, AssetManager::GetMeshImportSettings(path));
			REQUIRE(direct);
			if (std::string_view(path) == "Models/House.glb")
				directHouse = direct;
			CHECK(preloaded->GetVertices().size() == direct->GetVertices().size());
			CHECK(preloaded->GetIndices() == direct->GetIndices());
			CHECK(preloaded->GetSubmeshes().size() == direct->GetSubmeshes().size());
			CHECK((preloaded->GetSkin() != nullptr) == (direct->GetSkin() != nullptr));
			if (preloaded->GetSkin())
				CHECK(preloaded->GetSkinVertexBuffer());
			REQUIRE(preloaded->GetMaterials().size() == direct->GetMaterials().size());
			for (size_t i = 0; i < preloaded->GetMaterials().size(); i++)
			{
				const Ref<Texture2D>& albedo = preloaded->GetMaterials()[i]->GetAlbedoMap();
				const Ref<Texture2D>& directAlbedo = direct->GetMaterials()[i]->GetAlbedoMap();
				REQUIRE((albedo != nullptr) == (directAlbedo != nullptr));
				if (!albedo)
					continue;
				CHECK(albedo->GetHandle());
				CHECK(albedo->GetWidth() == directAlbedo->GetWidth());
				CHECK(albedo->GetMipCount() == directAlbedo->GetMipCount());
			}
		}

		// Textured, the house looks exactly the same either way.
		REQUIRE(directHouse);
		const Image preloadedImage = RenderMesh(AssetManager::GetMesh("Models/House.glb"));
		const Image directImage = RenderMesh(directHouse);
		REQUIRE(preloadedImage.IsValid());
		CHECK(preloadedImage.Pixels == directImage.Pixels);
		// And it was drawn: many pixels differ from the empty background in the corner.
		const glm::u8vec4 background = preloadedImage.GetPixel(0, 0);
		size_t drawn = 0;
		for (uint32_t y = 0; y < preloadedImage.Height; y++)
		{
			for (uint32_t x = 0; x < preloadedImage.Width; x++)
				drawn += preloadedImage.GetPixel(x, y) != background ? 1 : 0;
		}
		CHECK(drawn > 5000);
		preloadedImage.SavePNG(BellowsTests::GetTestOutputDirectory() / "PreloadedHouse.png");
	}

	// Textures and material maps are loaded in each color space asked for.
	{
		const Ref<Texture2D> raw = AssetManager::GetTexture("Textures/Hero.png", TextureColorSpace::Linear);
		const Ref<Texture2D> color = AssetManager::GetTexture("Textures/Hero.png", TextureColorSpace::SRGB);
		REQUIRE(raw);
		REQUIRE(color);
		CHECK(raw != color);
		CHECK(raw->GetHandle());
		CHECK(color->GetHandle());
		CHECK(raw->GetHandle()->getDesc().format == nvrhi::Format::RGBA8_UNORM);
		CHECK(color->GetHandle()->getDesc().format == nvrhi::Format::SRGBA8_UNORM);
		CHECK(raw->GetMipCount() == Texture2D::CalculateMipCount(raw->GetWidth(), raw->GetHeight()));

		// The material's maps were loaded ahead; the material finds them in the cache.
		// They're material textures, kept apart from the same files loaded as pictures.
		const Ref<Texture2D> tiles = AssetManager::GetMaterialTexture("Textures/Tiles.png", MaterialTextureUse::Color);
		const Ref<Material> material = AssetManager::GetMaterial("Materials/Tiled.bmat");
		REQUIRE(material);
		CHECK(material->GetAlbedoMap() == tiles);
		CHECK(material->GetAlbedoMap() != AssetManager::GetTexture("Textures/Tiles.png", TextureColorSpace::SRGB));
		CHECK(material->GetNormalMap() == AssetManager::GetMaterialTexture("Textures/Crate.png", MaterialTextureUse::Normal));
		CHECK(material->GetNormalMap()->GetHandle());
	}

	// A file that fails is reported when asked for, and a fixed file loads again.
	{
		CHECK_FALSE(AssetManager::GetMesh("Models/Broken.glb"));
		std::filesystem::copy_file(assets / "Models/TwoMaterials.glb", assets / "Models/Broken.glb", std::filesystem::copy_options::overwrite_existing);
		CHECK(AssetManager::GetMesh("Models/Broken.glb"));
	}

	CHECK(RenderDevice::GetValidationErrorCount() == 0);
	AssetManager::SetAssetDirectory({});
}

TEST_CASE("[gpu] Opening a scene loads every model it uses, once")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();

	const std::filesystem::path assets = MakePreloadAssets();
	AssetManager::SetAssetDirectory(assets);

	Ref<Scene> scene = CreateRef<Scene>();
	const char* models[] = { "Models/House.glb", "Models/TwoMaterials.glb", "Models/SkinnedColumn.glb", "Models/House.glb" };
	std::vector<Entity> entities;
	for (const char* model : models)
	{
		Entity entity = scene->CreateEntity(model);
		entity.AddComponent<MeshRendererComponent>().MeshPath = model;
		entities.push_back(entity);
	}
	Entity many = scene->CreateEntity("Many");
	many.AddComponent<MeshInstancesComponent>().MeshPath = "Models/SkinnedColumn.glb";
	many.GetComponent<MeshInstancesComponent>().MaterialPath = "Materials/Tiled.bmat";
	Entity hero = scene->CreateEntity("Hero");
	hero.AddComponent<SpriteRendererComponent>().TexturePath = "Textures/Hero.png";

	scene->OnUpdateEditor(0.0f);

	for (size_t i = 0; i < entities.size(); i++)
	{
		CAPTURE(models[i]);
		const Ref<Mesh>& mesh = entities[i].GetComponent<MeshRendererComponent>().RuntimeMesh;
		REQUIRE(mesh);
		CHECK(mesh->GetVertexBuffer());
		CHECK(mesh == AssetManager::GetMesh(models[i]));
	}
	CHECK(entities[0].GetComponent<MeshRendererComponent>().RuntimeMesh == entities[3].GetComponent<MeshRendererComponent>().RuntimeMesh);
	const MeshInstancesComponent& instances = many.GetComponent<MeshInstancesComponent>();
	REQUIRE(instances.RuntimeMesh);
	CHECK(instances.RuntimeMesh->GetSkinVertexBuffer());
	REQUIRE(instances.RuntimeMaterial);
	CHECK(instances.RuntimeMaterial->GetAlbedoMap()->GetHandle());
	// The sprite's image was loaded with the models, ready when sprites are drawn.
	const Ref<Texture2D> heroTexture = AssetManager::GetTexture("Textures/Hero.png", TextureColorSpace::Linear);
	REQUIRE(heroTexture);
	CHECK(heroTexture->GetHandle());

	CHECK(RenderDevice::GetValidationErrorCount() == 0);
	scene = nullptr;
	AssetManager::SetAssetDirectory({});
}

TEST_CASE("Recorded GPU work that's cleared never runs, for a load that failed and freed what it made")
{
	DeferredGpuWork work;
	int ran = 0;
	{
		DeferredGpuWork::Scope scope(work);
		CHECK(DeferredGpuWork::Defer([&] { ran++; }));
		CHECK(DeferredGpuWork::Defer([&] { ran++; }));
	}
	CHECK_FALSE(work.IsEmpty());
	work.Clear();
	CHECK(work.IsEmpty());
	work.Run();
	CHECK(ran == 0);
}
