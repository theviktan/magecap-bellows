#include <doctest/doctest.h>

#include "TestUtilities.h"

#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Core/Application.h"
#include "Bellows/Core/FileSystem.h"
#include "Bellows/Renderer/Image.h"
#include "Bellows/Renderer/RenderDevice.h"
#include "Bellows/Renderer/Renderer.h"
#include "Bellows/Renderer/SceneRenderer.h"
#include "Bellows/Scene/Components.h"
#include "Bellows/Scene/Entity.h"
#include "Bellows/Scene/Scene.h"
#include "Bellows/Scene/SceneSerializer.h"
#include "Bellows/Scripting/ScriptEngine.h"

#include <glm/gtc/matrix_transform.hpp>

#include <filesystem>
#include <string>

using namespace Bellows;

namespace {

	// A project holding Tools/GenerateTestModels.py's two squares: "Skin" (white) on the left, "Cloth"
	// (blue) on the right.
	std::filesystem::path UseTwoMaterialsProject(const char* name)
	{
		const std::filesystem::path assets = BellowsTests::GetTestOutputDirectory() / name;
		std::filesystem::create_directories(assets / "Models");
		std::filesystem::copy_file(BellowsTests::GetSourceDirectory() / "BellowsTests" / "Data" / "TwoMaterials.glb",
			assets / "Models" / "TwoMaterials.glb", std::filesystem::copy_options::overwrite_existing);
		AssetManager::SetAssetDirectory(assets);
		return assets;
	}

}

TEST_CASE("Material colors are saved with the scene, by material name, and a copied entity keeps its own")
{
	Scene scene;
	Entity goblin = scene.CreateEntity("Goblin");
	auto& renderer = goblin.AddComponent<MeshRendererComponent>();
	renderer.MeshPath = "Models/TwoMaterials.glb";
	renderer.MaterialColors.push_back({ "Skin", { 0.2f, 0.7f, 0.3f, 1.0f } });

	Json saved = SceneSerializer::SerializeEntityTree(goblin);
	const Json& colors = saved[0]["MeshRenderer"]["MaterialColors"];
	REQUIRE(colors.is_array());
	CHECK(colors.size() == 1);
	CHECK(colors[0]["Material"] == "Skin");

	// Loading keeps it; a second color for the same material, one with no name and one that isn't an
	// object are skipped. A scene from before material colors loads with none.
	saved[0]["MeshRenderer"]["MaterialColors"].push_back({ { "Material", "Skin" }, { "Color", { 1.0, 0.0, 0.0, 1.0 } } });
	saved[0]["MeshRenderer"]["MaterialColors"].push_back({ { "Color", { 1.0, 0.0, 0.0, 1.0 } } });
	saved[0]["MeshRenderer"]["MaterialColors"].push_back(7);
	Entity loaded = SceneSerializer::DeserializeEntityTree(scene, saved, true);
	REQUIRE(loaded);
	const auto& loadedColors = loaded.GetComponent<MeshRendererComponent>().MaterialColors;
	REQUIRE(loadedColors.size() == 1);
	CHECK(loadedColors[0].Material == "Skin");
	CHECK(loadedColors[0].Color == glm::vec4(0.2f, 0.7f, 0.3f, 1.0f));
	Json old = saved;
	old[0]["MeshRenderer"].erase("MaterialColors");
	Entity oldEntity = SceneSerializer::DeserializeEntityTree(scene, old, true);
	CHECK(oldEntity.GetComponent<MeshRendererComponent>().MaterialColors.empty());

	// A copy of the component keeps the colors but not the material copies made from them, so it makes
	// its own: a duplicate's color never changes the original's.
	renderer.RuntimeMeshMaterials.Materials.push_back(CreateRef<Material>("Copy"));
	MeshRendererComponent copied = renderer;
	CHECK(copied.MaterialColors.size() == 1);
	CHECK(copied.RuntimeMeshMaterials.Materials.empty());
	copied = renderer;
	CHECK(copied.RuntimeMeshMaterials.Materials.empty());
	Entity duplicate = scene.DuplicateEntity(goblin);
	CHECK(duplicate.GetComponent<MeshRendererComponent>().MaterialColors.size() == 1);
	CHECK(duplicate.GetComponent<MeshRendererComponent>().RuntimeMeshMaterials.Materials.empty());
	CHECK(renderer.RuntimeMeshMaterials.Materials.size() == 1);
}

TEST_CASE("Python colors one material of a mesh by name: material_names, set_material_color and material_color")
{
	ScriptEngine::ResetErrorCount();
	UseTwoMaterialsProject("MaterialColorScript");
	Ref<Scene> scene = CreateRef<Scene>();
	Entity goblin = scene->CreateEntity("Goblin");
	goblin.AddComponent<MeshRendererComponent>().MeshPath = "Models/TwoMaterials.glb";
	scene->OnRuntimeStart();
	ScriptEngine::SetContextScene(scene.get());

	std::string output;
	REQUIRE(ScriptEngine::ExecuteSource(
		"r = bellows.find_entity('Goblin').get_component(bellows.MeshRenderer)\n"
		"print(r.material_names)\n"
		"print(tuple(round(c, 2) for c in r.material_color('Cloth')))\n"
		"r.set_material_color('Skin', (0.5, 0.25, 0.0, 1.0))\n"
		"print(tuple(round(c, 2) for c in r.material_color('Skin')))\n", output));
	INFO(output);
	CHECK(output.find("['Skin', 'Cloth']") != std::string::npos);
	CHECK(output.find("(0.1, 0.2, 0.9, 1.0)") != std::string::npos);		// The mesh's own color
	CHECK(output.find("(0.5, 0.25, 0.0, 1.0)") != std::string::npos);
	const auto& colors = goblin.GetComponent<MeshRendererComponent>().MaterialColors;
	REQUIRE(colors.size() == 1);
	CHECK(colors[0].Material == "Skin");

	// Setting it again changes the one entry; None gives the mesh's color back.
	REQUIRE(ScriptEngine::ExecuteSource("r.set_material_color('Skin', (0.0, 1.0, 0.0, 1.0))", output));
	CHECK(colors.size() == 1);
	CHECK(colors[0].Color == glm::vec4(0.0f, 1.0f, 0.0f, 1.0f));
	REQUIRE(ScriptEngine::ExecuteSource("r.set_material_color('Skin', None)\nprint(tuple(round(c, 2) for c in r.material_color('Skin')))", output));
	CHECK(colors.empty());
	CHECK(output.find("(1.0, 1.0, 1.0, 1.0)") != std::string::npos);

	// A name the mesh doesn't have is refused, naming the ones it has.
	CHECK_FALSE(ScriptEngine::ExecuteSource("r.set_material_color('Hair', (1.0, 0.0, 0.0, 1.0))", output));
	CHECK(output.find("has no material 'Hair'; it has: Skin, Cloth") != std::string::npos);
	CHECK_FALSE(ScriptEngine::ExecuteSource("r.material_color('Hair')", output));

	scene->OnRuntimeStop();
	ScriptEngine::SetContextScene(nullptr);
	AssetManager::SetAssetDirectory({});
}

TEST_CASE("MeshRenderer.color is kept in the component, so it is saved with the scene and loads again")
{
	ScriptEngine::ResetErrorCount();
	UseTwoMaterialsProject("MeshColorSaved");
	Ref<Scene> scene = CreateRef<Scene>();
	Entity goblin = scene->CreateEntity("Goblin");
	MeshRendererComponent& goblinRenderer = goblin.AddComponent<MeshRendererComponent>();
	goblinRenderer.MeshPath = "Models/TwoMaterials.glb";
	Entity crate = scene->CreateEntity("Crate");
	crate.AddComponent<MeshRendererComponent>().MeshPath = "Builtin/Cube";
	Entity statue = scene->CreateEntity("Statue");
	statue.AddComponent<MeshRendererComponent>().MeshPath = "Builtin/Cube";
	ScriptEngine::SetContextScene(scene.get());

	// Without a material, color colors every material of the mesh (a built-in shape's one, "Default",
	// even without a GPU); with one, it is this entity's color for that material.
	std::string output;
	REQUIRE(ScriptEngine::ExecuteSource(
		"g = bellows.find_entity('Goblin').get_component(bellows.MeshRenderer)\n"
		"g.color = (0.5, 0.25, 0.0, 1.0)\n"
		"print('GOBLIN', tuple(round(c, 2) for c in g.color), repr(g.material))\n"
		"c = bellows.find_entity('Crate').get_component(bellows.MeshRenderer)\n"
		"c.color = (0.0, 0.0, 1.0, 1.0)\n"
		"print('CRATE', tuple(round(c, 2) for c in c.color))\n"
		"s = bellows.find_entity('Statue').get_component(bellows.MeshRenderer)\n"
		"m = bellows.Material('Stone', color=(0.5, 0.5, 0.5, 1.0))\n"
		"m.save('Materials/Stone.bmat')\n"
		"s.material = m\n"
		"s.color = (1.0, 0.0, 0.0, 1.0)\n"
		"print('STATUE', tuple(round(c, 2) for c in s.color), s.material, tuple(round(c, 2) for c in m.color))\n", output));
	INFO(output);
	CHECK(output.find("GOBLIN (0.5, 0.25, 0.0, 1.0) ''") != std::string::npos);
	CHECK(output.find("CRATE (0.0, 0.0, 1.0, 1.0)") != std::string::npos);
	CHECK(output.find("STATUE (1.0, 0.0, 0.0, 1.0) Materials/Stone.bmat (0.5, 0.5, 0.5, 1.0)") != std::string::npos);	// The shared material keeps its color
	REQUIRE(goblinRenderer.MaterialColors.size() == 2);
	CHECK(goblinRenderer.MaterialColors[0].Material == "Skin");
	CHECK(goblinRenderer.MaterialColors[1].Material == "Cloth");
	CHECK(goblinRenderer.MaterialColors[1].Color == glm::vec4(0.5f, 0.25f, 0.0f, 1.0f));
	REQUIRE(crate.GetComponent<MeshRendererComponent>().MaterialColors.size() == 1);
	CHECK(crate.GetComponent<MeshRendererComponent>().MaterialColors[0].Material == "Default");

	// Saved and loaded again (as a new session would), every color is still there.
	const Json saved = SceneSerializer::SerializeToJson(*scene);
	Scene reopened;
	REQUIRE(SceneSerializer::DeserializeFromJson(reopened, saved));
	ScriptEngine::SetContextScene(&reopened);
	REQUIRE(ScriptEngine::ExecuteSource(
		"for name in ('Goblin', 'Crate', 'Statue'):\n"
		"    r = bellows.find_entity(name).get_component(bellows.MeshRenderer)\n"
		"    print('LOADED', name, tuple(round(c, 2) for c in r.color))\n", output));
	CHECK(output.find("LOADED Goblin (0.5, 0.25, 0.0, 1.0)") != std::string::npos);
	CHECK(output.find("LOADED Crate (0.0, 0.0, 1.0, 1.0)") != std::string::npos);
	CHECK(output.find("LOADED Statue (1.0, 0.0, 0.0, 1.0)") != std::string::npos);

	// A color that isn't four numbers is skipped.
	Json damaged = saved;
	for (Json& entity : damaged["Entities"])
	{
		if (entity.contains("MeshRenderer"))
			entity["MeshRenderer"]["OverrideColor"] = { 1.0, "red" };
	}
	Scene damagedScene;
	REQUIRE(SceneSerializer::DeserializeFromJson(damagedScene, damaged));
	damagedScene.GetRegistry().view<MeshRendererComponent>().each([](const MeshRendererComponent& c) { CHECK_FALSE(c.OverrideColor); });
	CHECK(ScriptEngine::GetErrorCount() == 0);
	ScriptEngine::SetContextScene(nullptr);
	AssetManager::SetAssetDirectory({});
}

TEST_CASE("A material a script made, saved in a scene from an earlier session, is cleared when the scene loads")
{
	Scene scene;
	Entity box = scene.CreateEntity("Box");
	box.AddComponent<MeshRendererComponent>().MaterialPath = "Runtime/Entity_12345";
	Entity rocks = scene.CreateEntity("Rocks");
	rocks.AddComponent<MeshInstancesComponent>().MaterialPath = "Runtime/Material_99999";
	Entity held = scene.CreateEntity("Held");
	AssetManager::RegisterMaterial("Runtime/Material_88888", CreateRef<Material>("Held"));
	held.AddComponent<MeshRendererComponent>().MaterialPath = "Runtime/Material_88888";
	const Json saved = SceneSerializer::SerializeToJson(scene);

	Scene loaded;
	REQUIRE(SceneSerializer::DeserializeFromJson(loaded, saved));
	bool sawBox = false, sawRocks = false, sawHeld = false;
	loaded.GetRegistry().view<TagComponent>().each([&](entt::entity handle, const TagComponent& tag)
		{
			Entity entity(handle, &loaded);
			if (tag.Tag == "Box") { sawBox = true; CHECK(entity.GetComponent<MeshRendererComponent>().MaterialPath.empty()); }
			if (tag.Tag == "Rocks") { sawRocks = true; CHECK(entity.GetComponent<MeshInstancesComponent>().MaterialPath.empty()); }
			// One that is still held (undo, a copy in the same session) stays.
			if (tag.Tag == "Held") { sawHeld = true; CHECK(entity.GetComponent<MeshRendererComponent>().MaterialPath == "Runtime/Material_88888"); }
		});
	CHECK(sawBox);
	CHECK(sawRocks);
	CHECK(sawHeld);
	AssetManager::Invalidate("Runtime/Material_88888");
}

TEST_CASE("[gpu] A one-material mesh's color is its material color: the Inspector's Color row and MeshRenderer.color agree")
{
	// Built-in shapes come from the renderer.
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	ScriptEngine::ResetErrorCount();
	Ref<Scene> scene = CreateRef<Scene>();
	Entity cube = scene->CreateEntity("Cube");
	MeshRendererComponent& renderer = cube.AddComponent<MeshRendererComponent>();
	renderer.MeshPath = "Builtin/Cube";
	scene->OnRuntimeStart();
	ScriptEngine::SetContextScene(scene.get());

	// What the Inspector's Color row writes: this entity's color for the cube's one material.
	std::string output;
	REQUIRE(ScriptEngine::ExecuteSource(
		"r = bellows.find_entity('Cube').get_component(bellows.MeshRenderer)\n"
		"print(r.material_names)\n", output));
	INFO(output);
	REQUIRE(output.find("['Default']") != std::string::npos);
	renderer.MaterialColors.push_back({ "Default", glm::vec4(0.2f, 0.4f, 0.6f, 1.0f) });
	REQUIRE(ScriptEngine::ExecuteSource("print(tuple(round(c, 2) for c in r.color))", output));
	CHECK(output.find("(0.2, 0.4, 0.6, 1.0)") != std::string::npos);

	// Without it, color is the mesh's own.
	renderer.MaterialColors.clear();
	const glm::vec4 own = AssetManager::GetMesh("Builtin/Cube")->GetUsedMaterials().front()->GetProperties().AlbedoColor;
	const std::string expected = "(" + std::to_string(own.x) + ", " + std::to_string(own.y) + ", " + std::to_string(own.z) + ", " + std::to_string(own.w) + ")";
	REQUIRE(ScriptEngine::ExecuteSource("print('OWN' if all(abs(a - b) < 1e-4 for a, b in zip(r.color, " + expected + ")) else 'OTHER')", output));
	CHECK(output.find("OWN") != std::string::npos);
	CHECK(ScriptEngine::GetErrorCount() == 0);

	scene->OnRuntimeStop();
	ScriptEngine::SetContextScene(nullptr);
}

TEST_CASE("[gpu] A material color changes that material on that entity only")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();
	UseTwoMaterialsProject("MaterialColorRender");

	// Two entities with the same mesh, side by side; only the left one colors its skin.
	Ref<Scene> scene = CreateRef<Scene>("Material colors");
	SceneRendererSettings& settings = scene->GetSettings().Rendering;
	settings.BloomEnabled = false;
	settings.FXAAEnabled = false;
	settings.Vignette = 0.0f;
	Entity sun = scene->CreateEntity("Sun");
	sun.AddComponent<DirectionalLightComponent>().Intensity = 3.0f;
	Entity left = scene->CreateEntity("Left");
	left.GetTransform().Translation = { -1.5f, 0.0f, 0.0f };
	auto& leftRenderer = left.AddComponent<MeshRendererComponent>();
	leftRenderer.MeshPath = "Models/TwoMaterials.glb";
	leftRenderer.MaterialColors.push_back({ "Skin", { 1.0f, 0.1f, 0.1f, 1.0f } });
	Entity right = scene->CreateEntity("Right");
	right.GetTransform().Translation = { 1.5f, 0.0f, 0.0f };
	right.AddComponent<MeshRendererComponent>().MeshPath = "Models/TwoMaterials.glb";

	constexpr uint32_t width = 320, height = 180;
	SceneRenderer renderer;
	renderer.SetViewportSize(width, height);
	RenderCamera camera;
	camera.Position = glm::vec3(0.0f, 0.5f, 6.0f);
	camera.View = glm::lookAt(camera.Position, glm::vec3(0.0f, 0.5f, 0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
	camera.Projection = glm::perspective(glm::radians(45.0f), static_cast<float>(width) / height, 0.1f, 50.0f);
	auto pixelAt = [&](const glm::vec3& world)
	{
		const glm::vec4 clip = camera.Projection * camera.View * glm::vec4(world, 1.0f);
		const glm::vec2 ndc = glm::vec2(clip) / clip.w;
		return glm::ivec2(static_cast<int>((ndc.x * 0.5f + 0.5f) * width), static_cast<int>((0.5f - ndc.y * 0.5f) * height));
	};
	auto render = [&]()
	{
		for (int frame = 0; frame < 2; frame++)
			scene->OnRender(renderer, camera);
		return Renderer::ReadbackTexture(renderer.GetFinalImage());
	};
	auto colorAt = [](const Image& image, glm::ivec2 at) { return glm::vec3(image.GetAverageColor(at.x - 2, at.y - 2, 5, 5)); };

	// Each square's middle: the skin squares are 1 m left of each entity, the cloth ones on its right.
	const glm::ivec2 leftSkin = pixelAt({ -2.0f, 0.5f, 0.0f }), leftCloth = pixelAt({ -1.0f, 0.5f, 0.0f });
	const glm::ivec2 rightSkin = pixelAt({ 1.0f, 0.5f, 0.0f }), rightCloth = pixelAt({ 2.0f, 0.5f, 0.0f });
	const Image image = render();
	REQUIRE(image.IsValid());
	image.SavePNG(BellowsTests::GetTestOutputDirectory() / "MaterialColors.png");
	CHECK(renderer.ReadEntityID(leftSkin.x, leftSkin.y) == left.GetRenderID());
	CHECK(renderer.ReadEntityID(rightSkin.x, rightSkin.y) == right.GetRenderID());

	const glm::vec3 redSkin = colorAt(image, leftSkin), whiteSkin = colorAt(image, rightSkin);
	const glm::vec3 leftBlue = colorAt(image, leftCloth), rightBlue = colorAt(image, rightCloth);
	INFO("left skin ", redSkin.r, " ", redSkin.g, " ", redSkin.b, "; right skin ", whiteSkin.r, " ", whiteSkin.g, " ", whiteSkin.b,
		"; cloth ", leftBlue.b, " / ", rightBlue.b);
	CHECK(redSkin.r > redSkin.g + 0.2f);									// Red
	CHECK(std::abs(whiteSkin.r - whiteSkin.g) < 0.05f);						// Still white (gray in the light)
	CHECK(whiteSkin.g > redSkin.g + 0.2f);
	CHECK(leftBlue.b > leftBlue.r + 0.2f);									// The cloth stays blue on both
	CHECK(glm::length(leftBlue - rightBlue) < 0.03f);

	// A new color changes it on the next frame; taking it away gives the mesh's white back.
	leftRenderer.MaterialColors[0].Color = { 0.1f, 1.0f, 0.1f, 1.0f };
	const glm::vec3 greenSkin = colorAt(render(), leftSkin);
	CHECK(greenSkin.g > greenSkin.r + 0.2f);
	leftRenderer.MaterialColors.clear();
	const glm::vec3 backToWhite = colorAt(render(), leftSkin);
	CHECK(glm::length(backToWhite - whiteSkin) < 0.03f);

	// Both share one material; the left one's own color for it (OverrideColor, what MeshRenderer.color
	// sets) changes it on that entity only.
	Ref<Material> shared = CreateRef<Material>("Shared");
	const glm::vec4 sharedColor = shared->GetProperties().AlbedoColor;
	AssetManager::RegisterMaterial("Materials/Shared.bmat", shared);
	leftRenderer.MaterialPath = "Materials/Shared.bmat";
	right.GetComponent<MeshRendererComponent>().MaterialPath = "Materials/Shared.bmat";
	leftRenderer.OverrideColor = glm::vec4(1.0f, 0.1f, 0.1f, 1.0f);
	Image tinted = render();
	tinted.SavePNG(BellowsTests::GetTestOutputDirectory() / "MaterialOverrideColor.png");
	const glm::vec3 leftTint = colorAt(tinted, leftCloth), rightPlain = colorAt(tinted, rightCloth);
	INFO("override: left ", leftTint.r, " ", leftTint.g, " ", leftTint.b, "; right ", rightPlain.r, " ", rightPlain.g, " ", rightPlain.b);
	CHECK(leftTint.r > leftTint.g + 0.2f);									// Red, on both squares
	CHECK(colorAt(tinted, leftSkin).r > colorAt(tinted, leftSkin).g + 0.2f);
	CHECK(std::abs(rightPlain.r - rightPlain.b) < 0.05f);					// The shared material is still white
	CHECK(shared->GetProperties().AlbedoColor == sharedColor);			// Not changed by the entity's color

	// An edit to the shared material shows on both, the tinted one too, which keeps its own color.
	shared->EditProperties().AlbedoColor = { 0.1f, 0.1f, 1.0f, 1.0f };
	shared->EditProperties().EmissiveColor = { 0.0f, 1.0f, 0.0f };
	shared->EditProperties().EmissiveIntensity = 0.5f;
	Image edited = render();
	const glm::vec3 leftEdited = colorAt(edited, leftCloth), rightEdited = colorAt(edited, rightCloth);
	INFO("edited: left ", leftEdited.r, " ", leftEdited.g, " ", leftEdited.b, "; right ", rightEdited.r, " ", rightEdited.g, " ", rightEdited.b);
	CHECK(rightEdited.b > rightEdited.r + 0.1f);							// Blue now
	CHECK(leftEdited.r > leftEdited.b + 0.1f);								// Still its own red
	CHECK(leftEdited.g > leftTint.g + 0.1f);								// With the new green glow

	// Taking the color away gives the shared material back.
	leftRenderer.OverrideColor.reset();
	const glm::vec3 leftShared = colorAt(render(), leftCloth);
	INFO("color taken away: left ", leftShared.r, " ", leftShared.g, " ", leftShared.b);
	CHECK(leftShared.b > leftShared.r + 0.1f);								// Blue like the right one
	AssetManager::Invalidate("Materials/Shared.bmat");
	CHECK(RenderDevice::GetValidationErrorCount() == 0);
	AssetManager::SetAssetDirectory({});
}
