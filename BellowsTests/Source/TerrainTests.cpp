#include <doctest/doctest.h>

#include "TestUtilities.h"

#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Core/Application.h"
#include "Bellows/Math/Math.h"
#include "Bellows/Physics/PhysicsWorld.h"
#include "Bellows/Renderer/Image.h"
#include "Bellows/Renderer/RenderDevice.h"
#include "Bellows/Renderer/Renderer.h"
#include "Bellows/Renderer/SceneRenderer.h"
#include "Bellows/Renderer/TerrainRenderData.h"
#include "Bellows/Scene/Components.h"
#include "Bellows/Scene/Entity.h"
#include "Bellows/Scene/Scene.h"
#include "Bellows/Scene/SceneSerializer.h"
#include "Bellows/Scene/TerrainData.h"
#include "Bellows/Scripting/ScriptEngine.h"

#include <glm/gtc/matrix_transform.hpp>

#include <cmath>
#include <cstring>
#include <filesystem>
#include <string>

using namespace Bellows;

namespace {

	int WeightSum(const TerrainData& data, uint32_t x, uint32_t z)
	{
		int sum = 0;
		for (uint32_t layer = 0; layer < TerrainData::c_MaxLayers; layer++)
			sum += data.GetWeight(x, z, layer);
		return sum;
	}

	// A step of the running scene, 60 a second.
	void Run(Scene& scene, int frames)
	{
		for (int i = 0; i < frames; i++)
			scene.OnUpdateRuntime(Timestep(1.0f / 60.0f));
	}

}

TEST_CASE("Terrain data: brushes raise, smooth, flatten, paint and cut holes, and heights between samples follow the triangles")
{
	TerrainData data(64);
	CHECK(data.GetResolution() == 64);
	CHECK(data.GetSampleCount() == 65);
	CHECK(data.GetHeight(10, 10) == 0.0f);
	CHECK(data.GetWeight(10, 10, 0) == 255);
	CHECK(TerrainData(3).GetResolution() == TerrainData::c_MinResolution);

	// Raise: all of it at the center, less outwards, none at and past the radius.
	const uint64_t before = data.GetVersion();
	const TerrainRegion raised = data.ApplyBrush(TerrainBrush::Raise, { 32.0f, 32.0f }, 8.0f, 4.0f);
	CHECK(data.GetHeight(32, 32) == doctest::Approx(4.0f));
	CHECK(data.GetHeight(36, 32) > 0.5f);
	CHECK(data.GetHeight(36, 32) < 4.0f);
	CHECK(data.GetHeight(40, 32) == 0.0f);
	CHECK(data.GetHeight(20, 20) == 0.0f);
	CHECK(raised.MinX == 24);
	CHECK(raised.MaxX == 40);
	// Whoever mirrors the data (the renderer, physics) asks what changed since the version it last saw.
	CHECK(data.GetVersion() == before + 1);
	const TerrainRegion since = data.GetChangesSince(before);
	CHECK(since.MinX == raised.MinX);
	CHECK(since.MaxZ == raised.MaxZ);
	CHECK(data.GetChangesSince(data.GetVersion()).IsEmpty());
	TerrainData history(16);
	const uint64_t old = history.GetVersion();
	for (int i = 0; i < 100; i++)
		history.SetHeight(1, 1, static_cast<float>(i));
	const TerrainRegion tooOld = history.GetChangesSince(old);
	CHECK(tooOld.MinX == 0);
	CHECK(tooOld.MaxX == 16);
	CHECK(history.GetChangesSince(history.GetVersion() - 2).MaxX == 1);

	// Smooth pulls the peak down; flatten brings ground to a height.
	const float peak = data.GetHeight(32, 32);
	data.ApplyBrush(TerrainBrush::Smooth, { 32.0f, 32.0f }, 4.0f, 1.0f);
	CHECK(data.GetHeight(32, 32) < peak);
	data.ApplyBrush(TerrainBrush::Flatten, { 32.0f, 32.0f }, 20.0f, 1.0f, 2.0f);
	CHECK(data.GetHeight(32, 32) == doctest::Approx(2.0f));
	data.ApplyBrush(TerrainBrush::Lower, { 10.0f, 10.0f }, 3.0f, 1.0f);
	CHECK(data.GetHeight(10, 10) == doctest::Approx(-1.0f));
	// Off the grid, and numbers that aren't ordinary, change nothing.
	CHECK(data.ApplyBrush(TerrainBrush::Raise, { -50.0f, -50.0f }, 5.0f, 1.0f).IsEmpty());
	CHECK(data.ApplyBrush(TerrainBrush::Raise, { 5.0f, 5.0f }, NAN, 1.0f).IsEmpty());

	// Painting moves weight to the layer; weights always add up to 255.
	data.Paint(3, { 50.0f, 50.0f }, 6.0f, 1.0f);
	CHECK(data.GetWeight(50, 50, 3) == 255);
	CHECK(data.GetWeight(50, 50, 0) == 0);
	CHECK(data.GetWeight(53, 50, 3) > 0);
	CHECK(data.GetWeight(53, 50, 0) > 0);
	for (uint32_t x = 40; x <= 60; x++)
		CHECK(WeightSum(data, x, 50) == 255);
	data.Paint(5, { 50.0f, 50.0f }, 6.0f, 0.5f);
	CHECK(WeightSum(data, 50, 50) == 255);
	CHECK(data.GetWeight(50, 50, 5) == doctest::Approx(128).epsilon(0.01));

	// Holes are cells whose centers lie in the radius.
	CHECK_FALSE(data.HasHoles());
	data.SetHoles({ 20.0f, 40.0f }, 1.0f, true);
	CHECK(data.IsHole(19, 39));
	CHECK(data.IsHole(20, 40));
	CHECK_FALSE(data.IsHole(22, 40));
	CHECK(data.HasHoles());
	data.SetHoles({ 20.0f, 40.0f }, 1.0f, false);
	CHECK_FALSE(data.HasHoles());

	// Between samples, along the (x, z) to (x + 1, z + 1) diagonal the physics height field uses.
	TerrainData slope(16);
	slope.SetHeight(1, 0, 1.0f);
	CHECK(slope.SampleHeight(0.5f, 0.0f) == doctest::Approx(0.5f));
	CHECK(slope.SampleHeight(0.75f, 0.25f) == doctest::Approx(0.5f));
	CHECK(slope.SampleHeight(0.25f, 0.75f) == doctest::Approx(0.0f));
	CHECK(slope.SampleHeight(-5.0f, 0.0f) == 0.0f);
}

TEST_CASE("Terrain files keep heights, paint and holes, and damaged ones are refused with a reason")
{
	TerrainData data(32);
	data.ApplyBrush(TerrainBrush::Raise, { 16.0f, 16.0f }, 6.0f, 3.5f);
	data.Paint(2, { 8.0f, 8.0f }, 4.0f, 1.0f);
	data.SetHoles({ 25.0f, 25.0f }, 1.5f, true);

	const std::vector<uint8_t> bytes = data.Serialize();
	std::string error;
	Ref<TerrainData> loaded = TerrainData::Deserialize(bytes, error);
	REQUIRE(loaded);
	CHECK(error.empty());
	CHECK(loaded->GetResolution() == 32);
	CHECK(loaded->GetHeights() == data.GetHeights());
	CHECK(loaded->GetWeights() == data.GetWeights());
	CHECK(loaded->IsHole(25, 25));
	CHECK(loaded->Serialize() == bytes);

	std::vector<uint8_t> cut(bytes.begin(), bytes.end() - 10);
	CHECK_FALSE(TerrainData::Deserialize(cut, error));
	CHECK(error.find("cut short") != std::string::npos);
	std::vector<uint8_t> wrong = bytes;
	wrong[0] = 'X';
	CHECK_FALSE(TerrainData::Deserialize(wrong, error));
	CHECK(error == "it is not a terrain file");
	std::vector<uint8_t> nan = bytes;
	const float bad = NAN;
	std::memcpy(nan.data() + 16, &bad, sizeof(bad));
	CHECK_FALSE(TerrainData::Deserialize(nan, error));
	CHECK(error == "some of its heights are damaged");
	std::vector<uint8_t> huge = bytes;
	const uint32_t resolution = 1u << 30;
	std::memcpy(huge.data() + 8, &resolution, sizeof(resolution));
	CHECK_FALSE(TerrainData::Deserialize(huge, error));
	CHECK(error == "its size is damaged");
}

TEST_CASE("Terrain components keep their file, size and layers through saving and loading")
{
	Ref<Scene> scene = CreateRef<Scene>("Saved terrain");
	Entity ground = scene->CreateEntity("Ground");
	auto& terrain = ground.AddComponent<TerrainComponent>();
	terrain.TerrainPath = "Terrains/Valley.bterrain";
	terrain.Size = 512.0f;
	terrain.Collision = false;
	terrain.Layers.push_back({ "Textures/Rock.png", "Textures/RockNormal.png", { 0.5f, 0.5f, 0.5f }, 8.0f, 0.7f, 0.0f, 1.5f });

	const Json saved = SceneSerializer::SerializeToJson(*scene);
	Ref<Scene> loaded = CreateRef<Scene>();
	REQUIRE(SceneSerializer::DeserializeFromJson(*loaded, saved));
	Entity loadedGround = loaded->FindEntityByName("Ground");
	REQUIRE(loadedGround);
	REQUIRE(loadedGround.HasComponent<TerrainComponent>());
	const auto& copy = loadedGround.GetComponent<TerrainComponent>();
	CHECK(copy.TerrainPath == "Terrains/Valley.bterrain");
	CHECK(copy.Size == 512.0f);
	CHECK_FALSE(copy.Collision);
	CHECK(copy.CastShadows);
	CHECK(copy.Layers == terrain.Layers);

	// Sizes past the limits are held to them; more than eight layers keep the first eight.
	Json damaged = saved;
	for (Json& entity : damaged["Entities"])
	{
		if (!entity.contains("Terrain"))
			continue;
		entity["Terrain"]["Size"] = 1e9;
		Json layers = Json::array();
		for (int i = 0; i < 12; i++)
			layers.push_back({ { "TileSize", -3.0 } });
		entity["Terrain"]["Layers"] = layers;
	}
	Ref<Scene> damagedScene = CreateRef<Scene>();
	REQUIRE(SceneSerializer::DeserializeFromJson(*damagedScene, damaged));
	Entity heldGround = damagedScene->FindEntityByName("Ground");
	REQUIRE(heldGround);
	const auto& held = heldGround.GetComponent<TerrainComponent>();
	CHECK(held.Size == TerrainComponent::MaxSize);
	CHECK(held.Layers.size() == TerrainComponent::MaxLayers);
	CHECK(held.Layers[0].TileSize > 0.0f);
}

TEST_CASE("Bodies land on a terrain's hills, fall through its holes, and play changes a copy, not the file")
{
	const std::filesystem::path folder = BellowsTests::GetTestOutputDirectory() / "TerrainProject";
	std::filesystem::create_directories(folder / "Terrains");
	AssetManager::SetAssetDirectory(folder);
	{
		Ref<TerrainData> hill = CreateRef<TerrainData>(64);
		// A 64 m square, one meter a cell: a hill 6 m high at the middle, and a hole at (-20, -20).
		hill->ApplyBrush(TerrainBrush::Raise, { 32.0f, 32.0f }, 20.0f, 6.0f);
		hill->SetHoles({ 12.0f, 12.0f }, 3.0f, true);
		REQUIRE(AssetManager::SaveTerrain(hill, "Terrains/Hill.bterrain"));
		AssetManager::Invalidate("Terrains/Hill.bterrain");
	}

	Ref<Scene> scene = CreateRef<Scene>("Hill");
	Entity ground = scene->CreateEntity("Ground");
	auto& terrain = ground.AddComponent<TerrainComponent>();
	terrain.TerrainPath = "Terrains/Hill.bterrain";
	terrain.Size = 64.0f;
	auto addBall = [&](const char* name, const glm::vec3& position)
	{
		Entity ball = scene->CreateEntity(name);
		ball.GetTransform().Translation = position;
		ball.AddComponent<RigidBodyComponent>().Type = RigidBodyType::Dynamic;
		ball.AddComponent<SphereColliderComponent>().Radius = 0.5f;
		return ball;
	};
	Entity onTop = addBall("On top", { 0.0f, 12.0f, 0.0f });
	Entity onFlat = addBall("On flat", { 25.0f, 5.0f, 25.0f });
	Entity inHole = addBall("In hole", { -20.0f, 5.0f, -20.0f });

	scene->OnRuntimeStart();
	Run(*scene, 180);
	const float top = scene->GetWorldTransform(onTop)[3].y;
	const float flat = scene->GetWorldTransform(onFlat)[3].y;
	const float fallen = scene->GetWorldTransform(inHole)[3].y;
	INFO("top ", top, " flat ", flat, " hole ", fallen);
	CHECK(top == doctest::Approx(6.5f).epsilon(0.03));
	CHECK(flat == doctest::Approx(0.5f).epsilon(0.05));
	CHECK(fallen < -5.0f);

	// A ray straight down finds the ground where the terrain says it is.
	RaycastHit hit;
	REQUIRE(scene->GetPhysicsWorld()->Raycast({ 4.0f, 50.0f, -3.0f }, { 0.0f, -1.0f, 0.0f }, 100.0f, hit));
	CHECK(hit.Entity == ground.GetUUID());
	TerrainData* playing = scene->GetTerrainData(ground);
	const float expected = playing->SampleHeight(36.0f, 29.0f);
	CHECK(hit.Point.y == doctest::Approx(expected).epsilon(0.01));

	// Play changes its own copy: the file's data, shared with the edited scene, stays as it was.
	TerrainData* edited = scene->GetEditableTerrainData(ground);
	CHECK(edited != playing);
	edited->ApplyBrush(TerrainBrush::Raise, { 32.0f, 32.0f }, 4.0f, 10.0f);
	CHECK(AssetManager::GetTerrain("Terrains/Hill.bterrain")->GetHeight(32, 32) == doctest::Approx(6.0f));
	// The body follows: a ball dropped on the new peak lands on it.
	Entity onPeak = addBall("On peak", { 0.0f, 30.0f, 0.0f });
	Run(*scene, 180);
	CHECK(scene->GetWorldTransform(onPeak)[3].y == doctest::Approx(16.5f).epsilon(0.03));

	scene->OnRuntimeStop();
	AssetManager::Invalidate("Terrains/Hill.bterrain");
	AssetManager::SetAssetDirectory({});
}

TEST_CASE("Scripts read, sculpt, paint and lay out terrains, with clear errors")
{
	REQUIRE(ScriptEngine::IsInitialized());
	ScriptEngine::ResetErrorCount();
	Ref<Scene> scene = CreateRef<Scene>("Scripted terrain");
	Entity ground = scene->CreateEntity("Ground");
	ground.GetTransform().Translation = { 100.0f, 2.0f, 0.0f };
	ground.AddComponent<TerrainComponent>().Size = 128.0f;
	scene->OnRuntimeStart();
	ScriptEngine::SetContextScene(scene.get());

	std::string output;
	const bool ran = ScriptEngine::ExecuteSource(
		"t = bellows.find_entity('Ground').get_component(bellows.Terrain)\n"
		"print('RES', t.resolution, 'SIZE', t.size, 'LAYERS', t.layer_count)\n"
		"print('FLAT', t.height_at(bellows.Vec3(100, 50, 0)))\n"
		"t.sculpt(bellows.Vec3(100, 0, 0), 10, 3)\n"
		"print('UP', round(t.height_at(bellows.Vec3(100, 0, 0)), 3))\n"
		"t.flatten(bellows.Vec3(130, 0, 20), 6, 4)\n"
		"print('FLAT4', round(t.height_at(bellows.Vec3(130, 0, 20)), 3))\n"
		"n = t.normal_at(bellows.Vec3(105, 0, 0))\n"
		"print('NORMAL', n.x > 0, n.y > 0.5)\n"
		"rock = t.add_layer('', (0.5, 0.5, 0.5), 8)\n"
		"t.paint(rock, bellows.Vec3(80, 0, -10), 5)\n"
		"print('LAYER', rock, t.layer_count, t.layer_tile_size(rock))\n"
		"t.set_grid_height(0, 0, 7.5)\n"
		"print('GRID', t.grid_height(0, 0))\n"
		"t.set_hole(bellows.Vec3(140, 0, -40), 4)\n", output);
	INFO(output);
	REQUIRE(ran);
	CHECK(output.find("RES 256 SIZE 128.0 LAYERS 1") != std::string::npos);
	CHECK(output.find("FLAT 2.0") != std::string::npos);
	CHECK(output.find("UP 5.0") != std::string::npos);
	CHECK(output.find("FLAT4 4.0") != std::string::npos);
	CHECK(output.find("NORMAL True True") != std::string::npos);
	CHECK(output.find("LAYER 1 2 8.0") != std::string::npos);
	CHECK(output.find("GRID 7.5") != std::string::npos);
	TerrainData* data = scene->GetTerrainData(ground);
	CHECK(data->GetWeight(128 - 40, 128 - 20, 1) == 255);
	CHECK(data->HasHoles());

	REQUIRE(ScriptEngine::ExecuteSource(
		"for call in (lambda: t.paint(5, bellows.Vec3(0, 0, 0), 1), lambda: t.grid_height(300, 0),\n"
		"             lambda: t.save(), lambda: setattr(t, 'terrain', 'Ground.png'), lambda: setattr(t, 'size', 0)):\n"
		"    try:\n"
		"        call()\n"
		"    except ValueError as e:\n"
		"        print('ERR', e)\n", output));
	CHECK(output.find("ERR Terrain has no layer 5; it has 2 (0 to 1)") != std::string::npos);
	CHECK(output.find("ERR Terrain column is from 0 to 256, not 300") != std::string::npos);
	CHECK(output.find("ERR A Terrain can't be saved while the game runs") != std::string::npos);
	CHECK(output.find("ERR A Terrain reads a .bterrain file, not 'Ground.png'") != std::string::npos);
	CHECK(output.find("ERR A Terrain's size is from 1 to 100000 meters") != std::string::npos);
	CHECK(ScriptEngine::GetErrorCount() == 0);

	scene->OnRuntimeStop();
	ScriptEngine::SetContextScene(nullptr);
}

TEST_CASE("[gpu] A terrain draws its hills, painted layers and holes, casts shadows, and picks as its entity")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();
	constexpr uint32_t width = 320, height = 200;

	Ref<Scene> scene = CreateRef<Scene>("Rendered terrain");
	SceneRendererSettings& settings = scene->GetSettings().Rendering;
	settings.BloomEnabled = false;
	settings.FXAAEnabled = false;
	settings.Vignette = 0.0f;
	Entity sun = scene->CreateEntity("Sun");
	sun.AddComponent<DirectionalLightComponent>().Intensity = 3.0f;
	sun.GetTransform().SetRotationEuler(glm::radians(glm::vec3(-35.0f, 120.0f, 0.0f)));
	Entity ground = scene->CreateEntity("Ground");
	auto& terrain = ground.AddComponent<TerrainComponent>();
	terrain.Size = 64.0f;
	terrain.Layers = { TerrainLayer { {}, {}, { 0.2f, 0.6f, 0.2f } }, TerrainLayer { {}, {}, { 0.8f, 0.2f, 0.2f } } };
	// The scene's own flat terrain (no file), shaped here: a hill, a red stripe, a hole.
	TerrainData* data = scene->GetTerrainData(ground);
	REQUIRE(data);
	data->ApplyBrush(TerrainBrush::Raise, { 128.0f, 150.0f }, 40.0f, 8.0f);
	for (float x = 20.0f; x < 236.0f; x += 4.0f)
		data->Paint(1, { x, 200.0f }, 6.0f, 1.0f);
	data->SetHoles({ 60.0f, 220.0f }, 12.0f, true);

	RenderCamera camera;
	camera.Position = glm::vec3(0.0f, 30.0f, 45.0f);
	camera.View = glm::lookAt(camera.Position, glm::vec3(0.0f, 0.0f, 0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
	camera.NearClip = 0.1f;
	camera.FarClip = 300.0f;
	camera.Projection = Math::PerspectiveProjection(glm::radians(55.0f), static_cast<float>(width) / height, camera.NearClip, camera.FarClip);

	SceneRenderer renderer;
	renderer.SetViewportSize(width, height);
	for (int frame = 0; frame < 2; frame++)
		scene->OnRender(renderer, camera);
	const Image image = Renderer::ReadbackTexture(renderer.GetFinalImage());
	REQUIRE(image.IsValid());
	image.SavePNG(BellowsTests::GetTestOutputDirectory() / "Terrain.png");

	auto project = [&](const glm::vec3& point)
	{
		const glm::vec4 clip = camera.Projection * camera.View * glm::vec4(point, 1.0f);
		const glm::vec2 ndc = glm::vec2(clip) / clip.w;
		return glm::ivec2(static_cast<int>((ndc.x * 0.5f + 0.5f) * width), static_cast<int>((1.0f - (ndc.y * 0.5f + 0.5f)) * height));
	};
	const float cell = 64.0f / 256.0f;
	auto gridToWorld = [&](float x, float z) { return glm::vec3(x * cell - 32.0f, data->SampleHeight(x, z), z * cell - 32.0f); };

	// Green grass, the red stripe, and through the hole the sky behind.
	const glm::ivec2 grass = project(gridToWorld(200.0f, 180.0f));
	const glm::ivec2 stripe = project(gridToWorld(200.0f, 200.0f));
	const glm::vec3 grassColor = glm::vec3(image.GetAverageColor(grass.x - 1, grass.y - 1, 3, 3));
	const glm::vec3 stripeColor = glm::vec3(image.GetAverageColor(stripe.x - 1, stripe.y - 1, 3, 3));
	INFO("grass ", grassColor.r, " ", grassColor.g, " ", grassColor.b, " stripe ", stripeColor.r, " ", stripeColor.g, " ", stripeColor.b);
	CHECK(grassColor.g > grassColor.r * 1.5f);
	CHECK(stripeColor.r > stripeColor.g * 1.5f);
	CHECK(renderer.ReadEntityID(static_cast<uint32_t>(grass.x), static_cast<uint32_t>(grass.y)) == ground.GetRenderID());
	const glm::ivec2 hole = project(gridToWorld(60.0f, 220.0f));
	CHECK(renderer.ReadEntityID(static_cast<uint32_t>(hole.x), static_cast<uint32_t>(hole.y)) == 0u);
	// The hill casts a shadow on the far side from the sun, so its slopes differ in brightness.
	const glm::ivec2 sunSide = project(gridToWorld(110.0f, 150.0f));
	const glm::ivec2 shadeSide = project(gridToWorld(146.0f, 150.0f));
	const float sunLight = glm::length(glm::vec3(image.GetAverageColor(sunSide.x - 1, sunSide.y - 1, 3, 3)));
	const float shadeLight = glm::length(glm::vec3(image.GetAverageColor(shadeSide.x - 1, shadeSide.y - 1, 3, 3)));
	INFO("sun side ", sunLight, " shade side ", shadeLight);
	CHECK(std::abs(sunLight - shadeLight) > 0.1f);
	CHECK(RenderDevice::GetValidationErrorCount() == 0);
}

TEST_CASE("[gpu] Terrain layers show their images, repeated every tile size, and their normal maps shade the ground")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();
	constexpr uint32_t width = 256, height = 256;

	const std::filesystem::path folder = BellowsTests::GetTestOutputDirectory() / "TerrainLayers";
	AssetManager::SetAssetDirectory(folder);
	// A checker of blue and yellow squares, and a normal map that leans every surface one way.
	Image checker;
	checker.Width = checker.Height = 64;
	checker.Pixels.resize(64 * 64 * 4);
	Image tilted = checker;
	for (uint32_t y = 0; y < 64; y++)
	{
		for (uint32_t x = 0; x < 64; x++)
		{
			const bool blue = ((x / 32) + (y / 32)) % 2 == 0;
			uint8_t* pixel = &checker.Pixels[(y * 64 + x) * 4];
			pixel[0] = blue ? 30 : 230;
			pixel[1] = blue ? 60 : 210;
			pixel[2] = blue ? 220 : 40;
			pixel[3] = 255;
			uint8_t* normal = &tilted.Pixels[(y * 64 + x) * 4];
			normal[0] = 230;
			normal[1] = 128;
			normal[2] = 180;
			normal[3] = 255;
		}
	}
	REQUIRE(checker.SavePNG(folder / "Checker.png"));
	REQUIRE(tilted.SavePNG(folder / "Tilted.png"));

	auto render = [&](const std::string& normalMap)
	{
		Ref<Scene> scene = CreateRef<Scene>("Textured terrain");
		SceneRendererSettings& settings = scene->GetSettings().Rendering;
		settings.BloomEnabled = false;
		settings.FXAAEnabled = false;
		settings.Vignette = 0.0f;
		settings.SSAOEnabled = false;
		Entity sun = scene->CreateEntity("Sun");
		sun.AddComponent<DirectionalLightComponent>().Intensity = 3.0f;
		sun.GetTransform().SetRotationEuler(glm::radians(glm::vec3(-60.0f, 30.0f, 0.0f)));
		Entity ground = scene->CreateEntity("Ground");
		auto& terrain = ground.AddComponent<TerrainComponent>();
		terrain.Size = 16.0f;
		terrain.Layers = { TerrainLayer { "Checker.png", normalMap, glm::vec3(1.0f), 4.0f } };

		RenderCamera camera;
		camera.Position = glm::vec3(0.0f, 12.0f, 0.01f);
		camera.View = glm::lookAt(camera.Position, glm::vec3(0.0f), glm::vec3(0.0f, 0.0f, -1.0f));
		camera.NearClip = 0.1f;
		camera.FarClip = 100.0f;
		camera.Projection = Math::PerspectiveProjection(glm::radians(60.0f), 1.0f, camera.NearClip, camera.FarClip);
		SceneRenderer renderer;
		renderer.SetViewportSize(width, height);
		for (int frame = 0; frame < 2; frame++)
			scene->OnRender(renderer, camera);
		return Renderer::ReadbackTexture(renderer.GetFinalImage());
	};

	const Image flat = render("");
	const Image shaded = render("Tilted.png");
	REQUIRE(flat.IsValid());
	REQUIRE(shaded.IsValid());
	flat.SavePNG(BellowsTests::GetTestOutputDirectory() / "TerrainChecker.png");
	shaded.SavePNG(BellowsTests::GetTestOutputDirectory() / "TerrainCheckerNormalMap.png");

	// The 16 m square holds four repeats of the 4 m checker each way: eight squares across, both colors.
	int blueSquares = 0, yellowSquares = 0;
	for (int square = 0; square < 6; square++)
	{
		const int x = 40 + square * 32;
		const glm::vec3 color = glm::vec3(flat.GetAverageColor(x, 128, 3, 3));
		if (color.b > color.r * 1.5f)
			blueSquares++;
		else if (color.r > color.b * 1.5f)
			yellowSquares++;
	}
	CHECK(blueSquares >= 2);
	CHECK(yellowSquares >= 2);

	// The leaning normal map changes how light falls everywhere.
	const glm::vec3 before = glm::vec3(flat.GetAverageColor(96, 96, 64, 64));
	const glm::vec3 after = glm::vec3(shaded.GetAverageColor(96, 96, 64, 64));
	INFO("flat ", glm::length(before), " with the normal map ", glm::length(after));
	CHECK(std::abs(glm::length(before) - glm::length(after)) > 0.05f);
	CHECK(RenderDevice::GetValidationErrorCount() == 0);
	AssetManager::SetAssetDirectory({});
}

TEST_CASE("[gpu] Two terrains that show the same file both redraw what changes in it")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	const std::filesystem::path folder = BellowsTests::GetTestOutputDirectory() / "SharedTerrain";
	std::filesystem::create_directories(folder);
	AssetManager::SetAssetDirectory(folder);
	REQUIRE(AssetManager::SaveTerrain(CreateRef<TerrainData>(64), "Shared.bterrain"));

	Ref<Scene> scene = CreateRef<Scene>("Shared terrain");
	Entity west = scene->CreateEntity("West");
	west.GetTransform().Translation.x = -40.0f;
	west.AddComponent<TerrainComponent>().TerrainPath = "Shared.bterrain";
	Entity east = scene->CreateEntity("East");
	east.GetTransform().Translation.x = 40.0f;
	east.AddComponent<TerrainComponent>().TerrainPath = "Shared.bterrain";

	RenderCamera camera;
	camera.Position = glm::vec3(0.0f, 80.0f, 80.0f);
	camera.View = glm::lookAt(camera.Position, glm::vec3(0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
	camera.Projection = Math::PerspectiveProjection(glm::radians(60.0f), 1.0f, camera.NearClip, camera.FarClip);
	SceneRenderer renderer;
	renderer.SetViewportSize(64, 64);
	scene->OnRender(renderer, camera);

	TerrainData* data = scene->GetTerrainData(west);
	REQUIRE(data == scene->GetTerrainData(east));
	data->ApplyBrush(TerrainBrush::Raise, { 32.0f, 32.0f }, 10.0f, 9.0f);
	scene->OnRender(renderer, camera);
	for (Entity terrain : { west, east })
	{
		float highest = 0.0f;
		for (const TerrainRenderData::Chunk& chunk : terrain.GetComponent<TerrainComponent>().RuntimeRender->GetChunks())
			highest = std::max(highest, chunk.Bounds.Max.y);
		INFO(terrain.GetName());
		CHECK(highest == doctest::Approx(9.0f));
	}
	AssetManager::Invalidate("Shared.bterrain");
	AssetManager::SetAssetDirectory({});
}
