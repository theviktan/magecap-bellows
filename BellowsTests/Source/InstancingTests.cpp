#include <doctest/doctest.h>

#include "TestUtilities.h"

#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Core/Application.h"
#include "Bellows/Math/Math.h"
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

#include <cmath>
#include <string>
#include <vector>

using namespace Bellows;

namespace {

	constexpr uint32_t c_Width = 320, c_Height = 180;

	// A scene without bloom, FXAA or vignette, so a pixel's color is its surface's.
	Ref<Scene> MakePlainScene(const char* name)
	{
		Ref<Scene> scene = CreateRef<Scene>(name);
		SceneRendererSettings& settings = scene->GetSettings().Rendering;
		settings.BloomEnabled = false;
		settings.FXAAEnabled = false;
		settings.Vignette = 0.0f;
		return scene;
	}

	struct View
	{
		RenderCamera Camera;

		View(const glm::vec3& position, const glm::vec3& target, float fieldOfView = 45.0f)
		{
			Camera.Position = position;
			Camera.View = glm::lookAt(position, target, glm::vec3(0.0f, 1.0f, 0.0f));
			// The shadow cascades are placed from NearClip and FarClip, so they match the projection.
			Camera.NearClip = 0.1f;
			Camera.FarClip = 200.0f;
			Camera.Projection = Math::PerspectiveProjection(glm::radians(fieldOfView), static_cast<float>(c_Width) / c_Height, Camera.NearClip, Camera.FarClip);
		}

		glm::ivec2 PixelAt(const glm::vec3& world) const
		{
			const glm::vec4 clip = Camera.Projection * Camera.View * glm::vec4(world, 1.0f);
			const glm::vec2 ndc = glm::vec2(clip) / clip.w;
			return { static_cast<int>((ndc.x * 0.5f + 0.5f) * c_Width), static_cast<int>((0.5f - ndc.y * 0.5f) * c_Height) };
		}
	};

	Image Render(Scene& scene, SceneRenderer& renderer, const View& view)
	{
		for (int frame = 0; frame < 2; frame++)
			scene.OnRender(renderer, view.Camera);
		return Renderer::ReadbackTexture(renderer.GetFinalImage());
	}

	glm::vec3 ColorAt(const Image& image, glm::ivec2 at)
	{
		return glm::vec3(image.GetAverageColor(at.x - 1, at.y - 1, 3, 3));
	}

}

TEST_CASE("[gpu] Copies of a mesh draw as one instanced batch, each with its own entity ID, place and shading")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();

	// Twenty cubes in a row of separate entities, seen from the front; one is mirrored (a negative scale).
	Ref<Scene> scene = MakePlainScene("Instancing");
	Entity sun = scene->CreateEntity("Sun");
	sun.AddComponent<DirectionalLightComponent>().Intensity = 3.0f;
	sun.GetTransform().SetRotationEuler(glm::radians(glm::vec3(-30.0f, 20.0f, 0.0f)));
	std::vector<Entity> cubes;
	for (int i = 0; i < 20; i++)
	{
		Entity cube = scene->CreateEntity("Cube " + std::to_string(i));
		cube.GetTransform().Translation = { -9.5f + static_cast<float>(i), 0.0f, 0.0f };
		cube.GetTransform().Scale = glm::vec3(0.8f);
		cube.AddComponent<MeshRendererComponent>().MeshPath = "Builtin/Cube";
		cubes.push_back(cube);
	}
	const int mirrored = 12;
	cubes[mirrored].GetTransform().Scale.x = -0.8f;

	SceneRenderer renderer;
	renderer.SetViewportSize(c_Width, c_Height);
	const View view({ 0.0f, 0.0f, 22.0f }, { 0.0f, 0.0f, 0.0f });
	const Image image = Render(*scene, renderer, view);
	REQUIRE(image.IsValid());
	image.SavePNG(BellowsTests::GetTestOutputDirectory() / "InstancedCubes.png");

	// One batch for the 19 that wind the same way and one for the mirrored cube, each drawn by the prepass
	// and the opaque pass: 4 draw calls in place of 40. Every cube is drawn.
	const SceneRendererStatistics stats = renderer.GetStatistics();
	CHECK(stats.DrawCalls == 4);
	CHECK(stats.Triangles == 2u * 20u * 12u);		// Counted in each of the two passes

	// Each copy keeps its own entity ID in the picking image, and its front face is lit like the others:
	// the mirrored one's normals point the right way.
	const glm::vec3 reference = ColorAt(image, view.PixelAt(cubes[3].GetTransform().Translation));
	for (int i = 0; i < 20; i++)
	{
		const glm::ivec2 at = view.PixelAt(cubes[i].GetTransform().Translation);
		CAPTURE(i);
		CHECK(renderer.ReadEntityID(at.x, at.y) == cubes[i].GetRenderID());
		const glm::vec3 color = ColorAt(image, at);
		CHECK(glm::length(color - reference) < 0.04f);
	}
	CHECK(reference.r > 0.1f);		// Lit, not black
	CHECK(RenderDevice::GetValidationErrorCount() == 0);
}

TEST_CASE("[gpu] Instanced copies cast shadows")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();

	// Three slabs above a ground in the sun, drawn as one instanced batch; the same picture with and
	// without their shadows shows where they fall.
	Ref<Scene> scene = MakePlainScene("Instanced shadows");
	Entity sun = scene->CreateEntity("Sun");
	sun.AddComponent<DirectionalLightComponent>().Intensity = 3.0f;
	// Turned to shine towards the camera, so the shadows fall in front of the slabs, where it sees them.
	sun.GetTransform().SetRotationEuler(glm::radians(glm::vec3(-50.0f, 160.0f, 0.0f)));
	Entity ground = scene->CreateEntity("Ground");
	ground.GetTransform().Scale = glm::vec3(30.0f);
	ground.AddComponent<MeshRendererComponent>().MeshPath = "Builtin/Plane";
	Entity slabs = scene->CreateEntity("Slabs");
	auto& instances = slabs.AddComponent<MeshInstancesComponent>();
	for (float x : { -4.0f, 0.0f, 4.0f })
		instances.Instances.push_back({ { x, 2.0f, 0.0f }, glm::vec3(0.0f), { 2.0f, 0.2f, 2.0f } });

	SceneRenderer renderer;
	renderer.SetViewportSize(c_Width, c_Height);
	const View view({ 0.0f, 14.0f, 12.0f }, { 0.0f, 0.0f, 0.0f });
	const Image shadowed = Render(*scene, renderer, view);
	REQUIRE(shadowed.IsValid());
	shadowed.SavePNG(BellowsTests::GetTestOutputDirectory() / "InstancedShadows.png");
	CHECK(renderer.GetStatistics().ShadowDrawCalls >= 2);		// The ground and the slabs' batch, per cascade

	instances.CastShadows = false;
	const Image unshadowed = Render(*scene, renderer, view);
	REQUIRE(unshadowed.IsValid());

	// Ground pixels the slabs darken: three slab-sized shadows' worth, not a stray edge.
	int darkened = 0;
	for (uint32_t y = 0; y < c_Height; y++)
	{
		for (uint32_t x = 0; x < c_Width; x++)
		{
			const glm::vec3 with = glm::vec3(shadowed.GetAverageColor(static_cast<int>(x), static_cast<int>(y), 1, 1));
			const glm::vec3 without = glm::vec3(unshadowed.GetAverageColor(static_cast<int>(x), static_cast<int>(y), 1, 1));
			if (with.r < without.r - 0.15f)
				darkened++;
		}
	}
	INFO("darkened pixels: ", darkened);
	CHECK(darkened > 600);
	CHECK(RenderDevice::GetValidationErrorCount() == 0);
}

TEST_CASE("Mesh Instances keep their copies through saving, loading and duplicating, and skip damaged ones")
{
	Ref<Scene> scene = CreateRef<Scene>("Saved instances");
	Entity trees = scene->CreateEntity("Trees");
	trees.GetTransform().Translation = { 5.0f, 0.0f, 0.0f };
	auto& instances = trees.AddComponent<MeshInstancesComponent>();
	instances.MeshPath = "Builtin/Cone";
	instances.MaterialPath = "Materials/Leaves.bmat";
	instances.CastShadows = false;
	for (int i = 0; i < 100; i++)
		instances.Instances.push_back({ { static_cast<float>(i), 0.0f, -static_cast<float>(i) }, { 0.0f, 0.1f * i, 0.0f }, { 1.0f, 1.0f + 0.01f * i, 1.0f } });

	const Json saved = SceneSerializer::SerializeToJson(*scene);
	Ref<Scene> loaded = CreateRef<Scene>();
	REQUIRE(SceneSerializer::DeserializeFromJson(*loaded, saved));
	Entity loadedTrees = loaded->FindEntityByName("Trees");
	REQUIRE(loadedTrees);
	REQUIRE(loadedTrees.HasComponent<MeshInstancesComponent>());
	const auto& copy = loadedTrees.GetComponent<MeshInstancesComponent>();
	CHECK(copy.MeshPath == "Builtin/Cone");
	CHECK(copy.MaterialPath == "Materials/Leaves.bmat");
	CHECK_FALSE(copy.CastShadows);
	CHECK(copy.Visible);
	CHECK(copy.Instances == instances.Instances);

	// A copied entity (Duplicate, Scene::Copy for play) has its own list.
	Entity duplicate = scene->DuplicateEntity(trees);
	duplicate.GetComponent<MeshInstancesComponent>().Instances.pop_back();
	CHECK(trees.GetComponent<MeshInstancesComponent>().Instances.size() == 100);

	// Entries that aren't nine numbers are skipped; the good ones load.
	Json damaged = saved;
	bool found = false;
	for (Json& entity : damaged["Entities"])
	{
		if (!entity.contains("MeshInstances"))
			continue;
		entity["MeshInstances"]["Instances"] = Json::parse(R"([[1,2,3,0,0,0,1,1,1],[1,2,3],"rock",[1,2,3,0,0,0,1,1,"x"],null,[4,5,6,0,0,0,2,2,2]])");
		found = true;
	}
	REQUIRE(found);
	Ref<Scene> damagedScene = CreateRef<Scene>();
	REQUIRE(SceneSerializer::DeserializeFromJson(*damagedScene, damaged));
	Entity rocks = damagedScene->FindEntityByName("Trees");
	REQUIRE(rocks);
	const auto& rockInstances = rocks.GetComponent<MeshInstancesComponent>().Instances;
	REQUIRE(rockInstances.size() == 2);
	CHECK(rockInstances[0].Position == glm::vec3(1.0f, 2.0f, 3.0f));
	CHECK(rockInstances[1].Scale == glm::vec3(2.0f));
}

TEST_CASE("Scripts add, place, read and remove Mesh Instances copies, with clear errors")
{
	REQUIRE(ScriptEngine::IsInitialized());
	ScriptEngine::ResetErrorCount();
	Ref<Scene> scene = CreateRef<Scene>("Scripted instances");
	Entity city = scene->CreateEntity("City");
	city.AddComponent<MeshInstancesComponent>();
	scene->OnRuntimeStart();
	ScriptEngine::SetContextScene(scene.get());

	std::string output;
	REQUIRE(ScriptEngine::ExecuteSource(
		"m = bellows.find_entity('City').get_component(bellows.MeshInstances)\n"
		"for i in range(10):\n"
		"    m.add_instance(bellows.Vec3(i * 8, 0, 0))\n"
		"k = m.add_instance(bellows.Vec3(1, 2, 3), bellows.Vec3(0, 90, 0), bellows.Vec3(2, 2, 2))\n"
		"print('COUNT', m.instance_count, k)\n"
		"print('ROT', round(m.instance_rotation(k).y, 3), 'SCALE', m.instance_scale(k).x)\n"
		"m.set_instance(0, bellows.Vec3(-5, 0, 0))\n"
		"print('POS', m.instance_position(0).x)\n"
		"m.remove_instance(1)\n"
		"print('AFTER', m.instance_count, m.instance_position(1).x)\n", output));
	INFO(output);
	CHECK(output.find("COUNT 11 10") != std::string::npos);
	CHECK(output.find("ROT 90.0 SCALE 2.0") != std::string::npos);
	CHECK(output.find("POS -5.0") != std::string::npos);
	CHECK(output.find("AFTER 10 16.0") != std::string::npos);

	// Out of range, and numbers that aren't ordinary, say what's wrong.
	REQUIRE(ScriptEngine::ExecuteSource(
		"try:\n"
		"    m.instance_position(99)\n"
		"except ValueError as e:\n"
		"    print('ERR', e)\n"
		"try:\n"
		"    m.add_instance(bellows.Vec3(float('nan'), 0, 0))\n"
		"except ValueError as e:\n"
		"    print('NAN', e)\n"
		"m.clear_instances()\n"
		"print('CLEARED', m.instance_count)\n", output));
	CHECK(output.find("ERR MeshInstances has no copy 99; it has 10 (0 to 9)") != std::string::npos);
	CHECK(output.find("NAN MeshInstances.add_instance needs ordinary numbers") != std::string::npos);
	CHECK(output.find("CLEARED 0") != std::string::npos);
	CHECK(ScriptEngine::GetErrorCount() == 0);

	scene->OnRuntimeStop();
	ScriptEngine::SetContextScene(nullptr);
}

TEST_CASE("[gpu] A thousand Mesh Instances copies draw in a few batches, culled one by one and picked as their entity")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();

	// A 40 by 25 grid of cubes 2 m apart, the camera looking at one corner of it from above.
	Ref<Scene> scene = MakePlainScene("A thousand copies");
	Entity sun = scene->CreateEntity("Sun");
	sun.AddComponent<DirectionalLightComponent>().Intensity = 3.0f;
	sun.GetTransform().SetRotationEuler(glm::radians(glm::vec3(-60.0f, 30.0f, 0.0f)));
	Entity blocks = scene->CreateEntity("Blocks");
	auto& instances = blocks.AddComponent<MeshInstancesComponent>();
	for (int z = 0; z < 25; z++)
		for (int x = 0; x < 40; x++)
			instances.Instances.push_back({ { 2.0f * x, 0.0f, -2.0f * z }, glm::vec3(0.0f), glm::vec3(1.0f) });

	SceneRenderer renderer;
	renderer.SetViewportSize(c_Width, c_Height);
	const View whole({ 39.0f, 60.0f, 20.0f }, { 39.0f, 0.0f, -24.0f }, 60.0f);
	Image image = Render(*scene, renderer, whole);
	REQUIRE(image.IsValid());
	image.SavePNG(BellowsTests::GetTestOutputDirectory() / "ThousandCopies.png");

	SceneRendererStatistics stats = renderer.GetStatistics();
	CHECK(stats.Meshes == 1000);
	CHECK(stats.DrawCalls == 2);					// One batch, in the prepass and the opaque pass
	CHECK(stats.Triangles == 2u * 1000u * 12u);		// All of them in view, in each of the two passes
	const glm::ivec2 corner = whole.PixelAt({ 0.0f, 0.5f, 0.0f });
	CHECK(renderer.ReadEntityID(corner.x, corner.y) == blocks.GetRenderID());

	// Close to one corner, most copies are outside the view and aren't drawn.
	const View close({ 0.0f, 6.0f, 6.0f }, { 0.0f, 0.0f, 0.0f });
	image = Render(*scene, renderer, close);
	stats = renderer.GetStatistics();
	CHECK(stats.DrawCalls == 2);
	CHECK(stats.Triangles < 2u * 200u * 12u);
	CHECK(stats.Triangles > 0u);
	CHECK(RenderDevice::GetValidationErrorCount() == 0);
}
