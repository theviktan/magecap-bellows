#include <doctest/doctest.h>

#include "TestUtilities.h"

#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Asset/RuntimeTextures.h"
#include "Bellows/Asset/TextureImport.h"
#include "Bellows/Core/Application.h"
#include "Bellows/Core/FileSystem.h"
#include "Bellows/Renderer/Image.h"
#include "Bellows/Renderer/Material.h"
#include "Bellows/Renderer/RenderDevice.h"
#include "Bellows/Renderer/Renderer.h"
#include "Bellows/Renderer/SceneRenderer.h"
#include "Bellows/Renderer/Texture.h"
#include "Bellows/Scene/Components.h"
#include "Bellows/Scene/Entity.h"
#include "Bellows/Scene/Scene.h"
#include "Bellows/Scene/SceneSerializer.h"
#include "Bellows/Scripting/ScriptApiDefinition.h"
#include "Bellows/Scripting/ScriptEngine.h"

#include <glm/gtc/matrix_transform.hpp>

#include <filesystem>
#include <string>

using namespace Bellows;

namespace {

	const glm::u8vec4 c_Red(255, 0, 0, 255);
	const glm::u8vec4 c_Blue(0, 0, 255, 255);
	const glm::u8vec4 c_Clear(0, 0, 0, 0);

	// Each test starts with no script textures, and leaves none behind.
	struct CleanRuntimeTextures
	{
		CleanRuntimeTextures() { RuntimeTextures::Clear(); }
		~CleanRuntimeTextures() { RuntimeTextures::Clear(); }
	};

}

TEST_CASE("A script texture keeps its pixels as set, and is found by its name or its path")
{
	CleanRuntimeTextures clean;
	std::string error;
	Ref<RuntimeTexture> texture = RuntimeTextures::Create("Minimap", 4, 3, c_Clear, error);
	REQUIRE(texture);
	CHECK(error.empty());
	CHECK(texture->GetPath() == "Runtime/Textures/Minimap.png");
	CHECK(RuntimeTextures::IsPath(texture->GetPath()));
	CHECK_FALSE(RuntimeTextures::IsPath("Runtime/Material_3"));
	CHECK_FALSE(RuntimeTextures::IsPath("Runtime/Textures/.png"));
	CHECK(AssetManager::GetAssetType(texture->GetPath()) == AssetType::Texture);
	CHECK(RuntimeTextures::Find("Minimap") == texture);
	CHECK(RuntimeTextures::Find("Runtime/Textures/Minimap.png") == texture);
	CHECK(RuntimeTextures::Find("Map") == nullptr);

	CHECK(texture->GetPixel(3, 2) == c_Clear);
	const uint64_t before = texture->GetVersion();
	texture->SetPixel(3, 2, c_Red);
	CHECK(texture->GetPixel(3, 2) == c_Red);
	CHECK(texture->GetVersion() > before);
	// The same color again changes nothing, so nothing is sent to the GPU for it.
	const uint64_t after = texture->GetVersion();
	texture->SetPixel(3, 2, c_Red);
	CHECK(texture->GetVersion() == after);
	// Outside the texture: ignored, and read as clear.
	texture->SetPixel(4, 0, c_Red);
	CHECK(texture->GetPixel(4, 0) == c_Clear);

	// A rectangle partly outside keeps to the texture; rows are top to bottom, as in an image file.
	texture->FillRect(-2, 1, 4, 10, c_Blue);
	CHECK(texture->GetPixel(0, 0) == c_Clear);
	CHECK(texture->GetPixel(1, 1) == c_Blue);
	CHECK(texture->GetPixel(1, 2) == c_Blue);
	CHECK(texture->GetPixel(2, 1) == c_Clear);
	const std::vector<uint8_t>& pixels = texture->GetPixels();
	REQUIRE(pixels.size() == 4 * 3 * 4);
	CHECK(pixels[(1 * 4 + 1) * 4 + 2] == 255);	// (1, 1) is blue
	CHECK(pixels[(2 * 4 + 3) * 4 + 0] == 255);	// (3, 2) is still red

	CHECK_FALSE(texture->SetPixels(std::vector<uint8_t>(10)));
	texture->Fill(c_Red);
	CHECK(texture->GetPixel(0, 0) == c_Red);
	CHECK(texture->ToImage().GetPixel(2, 1) == c_Red);
}

TEST_CASE("Making a script texture again by name gives the same one, at the same size only")
{
	CleanRuntimeTextures clean;
	std::string error;
	Ref<RuntimeTexture> first = RuntimeTextures::Create("Paint", 8, 8, c_Red, error);
	REQUIRE(first);
	first->SetPixel(0, 0, c_Blue);

	// Playing a game again in the editor makes its textures again: the same one, filled again.
	Ref<RuntimeTexture> again = RuntimeTextures::Create("Paint", 8, 8, c_Clear, error);
	CHECK(again == first);
	CHECK(first->GetPixel(0, 0) == c_Clear);

	CHECK(RuntimeTextures::Create("Paint", 16, 8, c_Clear, error) == nullptr);
	CHECK(error.find("already a texture named 'Paint' (8 by 8 pixels)") != std::string::npos);

	// Removed, the name is free; whatever held the old one keeps it.
	CHECK(RuntimeTextures::Remove("Runtime/Textures/Paint.png"));
	CHECK_FALSE(RuntimeTextures::Remove("Paint"));
	Ref<RuntimeTexture> bigger = RuntimeTextures::Create("Paint", 16, 8, c_Clear, error);
	REQUIRE(bigger);
	CHECK(bigger != first);
	CHECK(first->GetWidth() == 8);
	CHECK(RuntimeTextures::GetNames() == std::vector<std::string> { "Paint" });
}

TEST_CASE("A script texture's name and size are checked")
{
	CleanRuntimeTextures clean;
	std::string error;
	for (const char* name : { "", "Maps/Minimap", "a\\b", "What?", " Map", "Map.", "x:y" })
	{
		CAPTURE(name);
		CHECK(RuntimeTextures::Create(name, 4, 4, c_Clear, error) == nullptr);
		CHECK_FALSE(error.empty());
	}
	CHECK(RuntimeTextures::Create(std::string(65, 'a'), 4, 4, c_Clear, error) == nullptr);
	CHECK(RuntimeTextures::Create(std::string(64, 'a'), 4, 4, c_Clear, error) != nullptr);
	CHECK(RuntimeTextures::Create("Zero", 0, 4, c_Clear, error) == nullptr);
	CHECK(error == "A texture is 1 to 4096 pixels wide and high");
	CHECK(RuntimeTextures::Create("Huge", 4097, 4, c_Clear, error) == nullptr);
	CHECK(RuntimeTextures::Create("Mini map 2", 4096, 1, c_Clear, error) != nullptr);
}

TEST_CASE("Python makes, draws on, reads back and saves a texture")
{
	CleanRuntimeTextures clean;
	const std::filesystem::path assets = BellowsTests::GetTestOutputDirectory() / "RuntimeTextureScripts";
	std::filesystem::remove_all(assets);
	std::filesystem::create_directories(assets);
	AssetManager::SetAssetDirectory(assets);
	ScriptEngine::ResetErrorCount();

	std::string output;
	REQUIRE(ScriptEngine::ExecuteSource(
		"t = bellows.Texture('Canvas', 4, 2, (1, 1, 1, 1))\n"
		"t.set_pixel(0, 0, (1, 0, 0, 1))\n"
		"t.fill_rect(2, 0, 9, 9, (0, 0, 1, 0.5))\n"
		"print(t.name, t.path, t.width, t.height, repr(t))\n"
		"print([round(c, 3) for c in t.get_pixel(0, 0)], [round(c, 3) for c in t.get_pixel(3, 1)], [round(c, 3) for c in t.get_pixel(1, 1)])\n"
		"print(bellows.Texture.find('Canvas').path, bellows.Texture.find('Nothing'), bellows.Texture.find('Canvas') == t, len({t, bellows.Texture.find('Canvas')}))\n"
		"t.save('Textures/Canvas.png')\n", output));
	INFO(output);
	CHECK(output.find("Canvas Runtime/Textures/Canvas.png 4 2 Texture('Canvas')") != std::string::npos);
	// 0.5 is kept to 8 bits: 128 of 255.
	CHECK(output.find("[1.0, 0.0, 0.0, 1.0] [0.0, 0.0, 1.0, 0.502] [1.0, 1.0, 1.0, 1.0]") != std::string::npos);
	CHECK(output.find("Runtime/Textures/Canvas.png None True 1") != std::string::npos);

	// The saved file has exactly the pixels set.
	const Buffer bytes = FileSystem::ReadBinaryFile(assets / "Textures" / "Canvas.png");
	REQUIRE(bytes.Size() > 0);
	const std::optional<DecodedImage> saved = Texture2D::Decode(bytes.Data(), bytes.Size(), "Canvas.png");
	REQUIRE(saved);
	REQUIRE(saved->Width == 4);
	REQUIRE(saved->Height == 2);
	const uint8_t* pixels = saved->GetPixels8();
	CHECK(glm::u8vec4(pixels[0], pixels[1], pixels[2], pixels[3]) == c_Red);
	const uint8_t* lastPixel = pixels + (1 * 4 + 3) * 4;
	CHECK(glm::u8vec4(lastPixel[0], lastPixel[1], lastPixel[2], lastPixel[3]) == glm::u8vec4(0, 0, 255, 128));

	// Mistakes are reported in words.
	for (const char* bad : {
		"t.set_pixel(4, 0, (1, 0, 0, 1))",
		"t.get_pixel(0, -1)",
		"bellows.Texture('Canvas', 8, 8)",
		"bellows.Texture('Big', 5000, 8)",
		"bellows.Texture('a/b', 8, 8)",
		"t.save('Textures/Canvas.jpg')",
		"t.save('Runtime/Textures/Other.png')",
		"t.save('../Canvas.png')",
		"t.save('Textures/../../Canvas.png')",
		"t.save('/tmp/Canvas.png')" })
	{
		CAPTURE(bad);
		REQUIRE(ScriptEngine::ExecuteSource(std::string("try:\n    ") + bad + "\nexcept ValueError as e:\n    print('REFUSED', e)\n", output));
		CHECK(output.find("REFUSED") != std::string::npos);
	}
	REQUIRE(ScriptEngine::ExecuteSource("try:\n    t.set_pixel(4, 0, (1, 0, 0, 1))\nexcept ValueError as e:\n    print(e)\n", output));
	CHECK(output.find("(4, 0) is outside the texture 'Canvas', whose pixels go from (0, 0) to (3, 1)") != std::string::npos);

	// remove() frees the name.
	REQUIRE(ScriptEngine::ExecuteSource("t.remove()\nprint(bellows.Texture.find('Canvas'))\nbellows.Texture('Canvas', 8, 8)\n", output));
	CHECK(output.find("None") != std::string::npos);
	CHECK(ScriptEngine::GetErrorCount() == 0);
}

TEST_CASE("[gpu] A material shows a script texture, and its changes from the next frame")
{
	CleanRuntimeTextures clean;
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();
	AssetManager::SetAssetDirectory(BellowsTests::GetTestOutputDirectory() / "RuntimeTextureRender");

	// Top half red, bottom half blue.
	std::string error;
	Ref<RuntimeTexture> texture = RuntimeTextures::Create("Screen", 16, 16, c_Blue, error);
	REQUIRE(texture);
	texture->FillRect(0, 0, 16, 8, c_Red);

	// An unlit square facing the camera, so the picture's colors are the texture's.
	Ref<Material> material = CreateRef<Material>("Screen");
	material->EditProperties().Unlit = true;
	material->AlbedoMapPath = texture->GetPath();
	material->SetAlbedoMap(AssetManager::GetMaterialTexture(texture->GetPath(), MaterialTextureUse::Color));
	REQUIRE(material->GetAlbedoMap());
	AssetManager::RegisterMaterial("Materials/Screen.bmat", material);

	Ref<Scene> scene = CreateRef<Scene>("Script texture");
	SceneRendererSettings& settings = scene->GetSettings().Rendering;
	settings.BloomEnabled = false;
	settings.FXAAEnabled = false;
	settings.Vignette = 0.0f;
	Entity screen = scene->CreateEntity("Screen");
	auto& meshRenderer = screen.AddComponent<MeshRendererComponent>();
	meshRenderer.MeshPath = "Builtin/Quad";
	meshRenderer.MaterialPath = "Materials/Screen.bmat";

	constexpr uint32_t width = 160, height = 160;
	SceneRenderer renderer;
	renderer.SetViewportSize(width, height);
	RenderCamera camera;
	camera.Position = glm::vec3(0.0f, 0.0f, 1.5f);
	camera.View = glm::lookAt(camera.Position, glm::vec3(0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
	camera.Projection = glm::perspective(glm::radians(45.0f), 1.0f, 0.1f, 10.0f);
	auto render = [&]()
	{
		for (int frame = 0; frame < 2; frame++)
			scene->OnRender(renderer, camera);
		return Renderer::ReadbackTexture(renderer.GetFinalImage());
	};
	const glm::ivec2 top(width / 2, height / 2 - 20), bottom(width / 2, height / 2 + 20);
	auto colorAt = [](const Image& image, glm::ivec2 at) { return glm::vec3(image.GetAverageColor(at.x - 2, at.y - 2, 5, 5)); };

	const Image first = render();
	REQUIRE(first.IsValid());
	first.SavePNG(BellowsTests::GetTestOutputDirectory() / "RuntimeTextureFirst.png");
	const glm::vec3 topColor = colorAt(first, top), bottomColor = colorAt(first, bottom);
	INFO("top ", topColor.r, " ", topColor.g, " ", topColor.b, "; bottom ", bottomColor.r, " ", bottomColor.g, " ", bottomColor.b);
	CHECK(topColor.r > 0.6f);
	CHECK(topColor.b < 0.2f);
	CHECK(bottomColor.b > 0.6f);
	CHECK(bottomColor.r < 0.2f);

	// A change shows on the next frame, through the same material.
	texture->Fill(glm::u8vec4(0, 255, 0, 255));
	const Image second = render();
	second.SavePNG(BellowsTests::GetTestOutputDirectory() / "RuntimeTextureChanged.png");
	const glm::vec3 green = colorAt(second, top);
	INFO("after: ", green.r, " ", green.g, " ", green.b);
	CHECK(green.g > 0.6f);
	CHECK(green.g > green.r + 0.4f);	// Tone mapping lifts the other channels of a bright green a little
	CHECK(RenderDevice::GetValidationErrorCount() == 0);
}

TEST_CASE("A camera that draws into a texture is saved with the scene, and is never the game's camera")
{
	Scene scene("Camera texture");
	Entity minimap = scene.CreateEntity("Minimap Camera");
	minimap.AddComponent<CameraComponent>().TargetTexture = "Minimap";
	CHECK_FALSE(scene.GetPrimaryCameraEntity());
	Entity player = scene.CreateEntity("Player Camera");
	auto& playerCamera = player.AddComponent<CameraComponent>();
	playerCamera.Primary = false;
	// Even an ordinary camera not marked Primary comes before one that draws into a texture.
	CHECK(scene.GetPrimaryCameraEntity() == player);

	const Json json = SceneSerializer::SerializeEntity(minimap);
	REQUIRE(json.contains("Camera"));
	CHECK(json["Camera"]["TargetTexture"] == "Minimap");
	CHECK_FALSE(SceneSerializer::SerializeEntity(player)["Camera"].contains("TargetTexture"));

	Scene loaded("Loaded");
	Entity copy = SceneSerializer::DeserializeEntityTree(loaded, SceneSerializer::SerializeEntityTree(minimap), true);
	REQUIRE(copy);
	CHECK(copy.GetComponent<CameraComponent>().TargetTexture == "Minimap");
}

TEST_CASE("[gpu] During play a camera draws its view into a texture, which a material shows, mips and all")
{
	CleanRuntimeTextures clean;
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();
	AssetManager::SetAssetDirectory(BellowsTests::GetTestOutputDirectory() / "CameraTextureRender");

	std::string error;
	Ref<RuntimeTexture> texture = RuntimeTextures::Create("Mirror", 64, 64, c_Clear, error);
	REQUIRE(texture);

	Ref<Scene> scene = CreateRef<Scene>("Camera texture");
	SceneRendererSettings& settings = scene->GetSettings().Rendering;
	settings.BloomEnabled = false;
	settings.FXAAEnabled = false;
	settings.Vignette = 0.0f;

	// Far off to the side, a red cube fills the view of a camera that draws into the texture.
	Ref<Material> red = CreateRef<Material>("Red");
	red->EditProperties().Unlit = true;
	red->EditProperties().AlbedoColor = glm::vec4(1.0f, 0.0f, 0.0f, 1.0f);
	AssetManager::RegisterMaterial("Materials/Red.bmat", red);
	Entity cube = scene->CreateEntity("Red Cube");
	cube.GetTransform().Translation = { 100.0f, 0.0f, 0.0f };
	cube.GetTransform().Scale = glm::vec3(4.0f);
	auto& cubeRenderer = cube.AddComponent<MeshRendererComponent>();
	cubeRenderer.MeshPath = "Builtin/Cube";
	cubeRenderer.MaterialPath = "Materials/Red.bmat";
	Entity mirrorCamera = scene->CreateEntity("Mirror Camera");
	mirrorCamera.GetTransform().Translation = { 100.0f, 0.0f, 4.0f };
	mirrorCamera.AddComponent<CameraComponent>().TargetTexture = "Mirror";

	// In the game's view: a screen showing the texture, near, and a small copy far away (its low mips).
	Ref<Material> screenMaterial = CreateRef<Material>("Screen");
	screenMaterial->EditProperties().Unlit = true;
	screenMaterial->AlbedoMapPath = texture->GetPath();
	screenMaterial->SetAlbedoMap(AssetManager::GetMaterialTexture(texture->GetPath(), MaterialTextureUse::Color));
	AssetManager::RegisterMaterial("Materials/Screen.bmat", screenMaterial);
	Entity screen = scene->CreateEntity("Screen");
	screen.GetTransform().Translation = { -0.3f, 0.0f, 0.0f };
	screen.GetTransform().Scale = glm::vec3(0.5f);
	auto& screenRenderer = screen.AddComponent<MeshRendererComponent>();
	screenRenderer.MeshPath = "Builtin/Quad";
	screenRenderer.MaterialPath = "Materials/Screen.bmat";
	Entity farScreen = scene->CreateEntity("Far Screen");
	farScreen.GetTransform().Translation = { 0.35f, 0.0f, 0.0f };
	farScreen.GetTransform().Scale = glm::vec3(0.05f);
	auto& farRenderer = farScreen.AddComponent<MeshRendererComponent>();
	farRenderer.MeshPath = "Builtin/Quad";
	farRenderer.MaterialPath = "Materials/Screen.bmat";

	scene->OnRuntimeStart();
	constexpr uint32_t width = 160, height = 160;
	SceneRenderer renderer;
	renderer.SetViewportSize(width, height);
	RenderCamera camera;
	camera.Position = glm::vec3(0.0f, 0.0f, 1.5f);
	camera.View = glm::lookAt(camera.Position, glm::vec3(0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
	camera.Projection = glm::perspective(glm::radians(45.0f), 1.0f, 0.1f, 500.0f);
	for (int frame = 0; frame < 3; frame++)
		scene->OnRender(renderer, camera);
	const Image image = Renderer::ReadbackTexture(renderer.GetFinalImage());
	REQUIRE(image.IsValid());
	image.SavePNG(BellowsTests::GetTestOutputDirectory() / "CameraTexture.png");

	// The screen shows the red cube; the tiny far copy, read from the smallest mips, is red too.
	auto pixelAt = [&](const glm::vec3& world)
	{
		const glm::vec4 clip = camera.Projection * camera.View * glm::vec4(world, 1.0f);
		return glm::ivec2(static_cast<int>((clip.x / clip.w * 0.5f + 0.5f) * width), static_cast<int>((0.5f - clip.y / clip.w * 0.5f) * height));
	};
	const glm::ivec2 screenPixel = pixelAt({ -0.3f, 0.0f, 0.0f });
	const glm::vec3 middle = glm::vec3(image.GetAverageColor(screenPixel.x - 5, screenPixel.y - 5, 11, 11));
	INFO("screen ", middle.r, " ", middle.g, " ", middle.b);
	CHECK(middle.r > 0.6f);
	CHECK(middle.g < 0.2f);
	// Before the camera drew, the texture was clear; mips left as they were would show it here.
	const glm::ivec2 farPixel = pixelAt({ 0.35f, 0.0f, 0.0f });
	const glm::vec3 far = glm::vec3(image.GetAverageColor(farPixel.x - 1, farPixel.y - 1, 3, 3));
	INFO("far ", far.r, " ", far.g, " ", far.b);
	CHECK(far.r > 0.5f);
	CHECK(far.g < 0.25f);

	// Read back only when asked: the middle of the camera's view is the cube's red.
	CHECK(texture->IsDrawnOnGpu());
	const glm::u8vec4 pixel = texture->GetPixel(32, 32);
	CHECK_FALSE(texture->IsDrawnOnGpu());
	CHECK(pixel.r > 200);
	CHECK(pixel.g < 40);
	texture->ToImage().SavePNG(BellowsTests::GetTestOutputDirectory() / "CameraTextureReadback.png");

	// A camera that stops drawing into it leaves the last picture; no renderer is kept for it.
	mirrorCamera.GetComponent<CameraComponent>().TargetTexture.clear();
	scene->OnRender(renderer, camera);
	CHECK_FALSE(texture->IsDrawnOnGpu());
	CHECK(texture->GetPixel(32, 32) == pixel);
	scene->OnRuntimeStop();
	CHECK(RenderDevice::GetValidationErrorCount() == 0);
}

TEST_CASE("save() and create_file() take only paths inside the project's assets")
{
	using Bellows::Scripting::Detail::RequireProjectPath;
	for (const char* inside : { "Textures/Canvas.png", "Canvas.png", "Models/Rocks/Big.glb", "Tiles/..Forest.btileset", "Maps/a..b/World.bterrain", "./Canvas.png", "Textures//Canvas.png", "My Maps/World.bterrain" })
	{
		CAPTURE(inside);
		CHECK(RequireProjectPath(inside, "A file") == inside);
	}
	for (const char* outside : { "", "../Canvas.png", "Textures/../../Canvas.png", "Textures/..", "/tmp/Canvas.png",
		"\\\\server\\Canvas.png", "C:/Canvas.png", "C:Canvas.png", "Textures\\..\\..\\Canvas.png",
		"Textures/.. /Canvas.png", "Textures/.../Canvas.png", "Textures/ /Canvas.png" })
	{
		CAPTURE(outside);
		CHECK_THROWS_AS(RequireProjectPath(outside, "A file"), Bellows::Scripting::ScriptValueError);
	}
}
