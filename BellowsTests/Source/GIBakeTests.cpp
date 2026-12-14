#include <doctest/doctest.h>

#include "TestUtilities.h"

#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Core/Application.h"
#include "Bellows/Math/Math.h"
#include "Bellows/Renderer/Material.h"
#include "Bellows/Renderer/RenderDevice.h"
#include "Bellows/Renderer/Renderer.h"
#include "Bellows/Renderer/SceneRenderer.h"
#include "Bellows/Scene/Components.h"
#include "Bellows/Scene/Entity.h"
#include "Bellows/Scene/GIBake.h"
#include "Bellows/Scene/Scene.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/packing.hpp>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

using namespace Bellows;

namespace {

	Entity AddBox(Scene& scene, const std::string& name, const glm::vec3& center, const glm::vec3& size, const glm::vec4* color = nullptr)
	{
		Entity entity = scene.CreateEntity(name);
		entity.GetComponent<TransformComponent>().Translation = center;
		entity.GetComponent<TransformComponent>().Scale = size;
		MeshRendererComponent& renderer = entity.AddComponent<MeshRendererComponent>();
		renderer.MeshPath = "Builtin/Cube";
		if (color)
			renderer.MaterialColors.push_back({ "Default", *color });
		return entity;
	}

	// A closed room 8 m across and 3 m high (walls 0.2 m thick) with a red wall at -X and a doorway in
	// the +Z wall, under a sky, with the sun shining down through the doorway onto the floor. Its GI
	// Volume's probes are 1.6 m apart: the outer ones sit inside the walls, floor and ceiling.
	Ref<Scene> MakeRoom(uint32_t bounces)
	{
		Ref<Scene> scene = CreateRef<Scene>("Room");
		SceneRendererSettings& settings = scene->GetSettings().Rendering;
		settings.BloomEnabled = false;
		settings.FXAAEnabled = false;
		settings.SSAOEnabled = false;
		settings.Vignette = 0.0f;

		const glm::vec4 white(0.8f, 0.8f, 0.8f, 1.0f);
		const glm::vec4 red(0.9f, 0.05f, 0.05f, 1.0f);
		AddBox(*scene, "Floor", { 0.0f, -0.1f, 0.0f }, { 8.2f, 0.2f, 8.2f }, &white);
		AddBox(*scene, "Ceiling", { 0.0f, 3.1f, 0.0f }, { 8.2f, 0.2f, 8.2f }, &white);
		AddBox(*scene, "Red Wall", { -4.0f, 1.5f, 0.0f }, { 0.2f, 3.0f, 8.2f }, &red);
		AddBox(*scene, "Right Wall", { 4.0f, 1.5f, 0.0f }, { 0.2f, 3.0f, 8.2f }, &white);
		AddBox(*scene, "Back Wall", { 0.0f, 1.5f, -4.0f }, { 8.2f, 3.0f, 0.2f }, &white);
		AddBox(*scene, "Front Left", { -2.75f, 1.5f, 4.0f }, { 2.5f, 3.0f, 0.2f }, &white);
		AddBox(*scene, "Front Right", { 2.75f, 1.5f, 4.0f }, { 2.5f, 3.0f, 0.2f }, &white);

		Entity sun = scene->CreateEntity("Sun");
		sun.GetComponent<TransformComponent>().SetRotationEuler(glm::radians(glm::vec3(-37.0f, 0.0f, 0.0f)));
		sun.AddComponent<DirectionalLightComponent>().Intensity = 4.0f;
		scene->CreateEntity("Sky").AddComponent<SkyLightComponent>();

		Entity volume = scene->CreateEntity("GI Volume");
		volume.GetComponent<TransformComponent>().Translation = glm::vec3(0.0f, 1.5f, 0.0f);
		GIVolumeComponent& gi = volume.AddComponent<GIVolumeComponent>();
		gi.Size = glm::vec3(8.0f, 3.2f, 8.0f);
		gi.ProbeSpacing = 1.6f;
		gi.Bounces = bounces;
		return scene;
	}

	struct FloorLight
	{
		glm::vec3 NearRedWall { 0.0f };		// A shaded corner beside the red wall
		glm::vec3 FarCorner { 0.0f };		// The shaded corner across the room
	};

	// The light (before exposure) on the floor at two shaded corners, seen from just under the ceiling.
	FloorLight MeasureFloor(const Ref<Scene>& scene)
	{
		SceneRenderer renderer;
		renderer.SetViewportSize(96, 96);
		RenderCamera camera;
		camera.Position = glm::vec3(0.0f, 2.8f, 0.0f);
		camera.View = glm::lookAt(camera.Position, glm::vec3(0.0f), glm::vec3(0.0f, 0.0f, -1.0f));
		camera.Projection = Math::PerspectiveProjection(glm::radians(110.0f), 1.0f, 0.05f, 100.0f);
		camera.NearClip = 0.05f;
		camera.FarClip = 100.0f;
		for (int frame = 0; frame < 2; frame++)
			scene->OnRender(renderer, camera);
		const std::vector<glm::vec4> pixels = Renderer::ReadbackTextureFloat(renderer.GetHDRImage());
		REQUIRE(pixels.size() == 96u * 96u);

		auto at = [&](const glm::vec3& point)
		{
			glm::vec2 screen(0.0f);
			REQUIRE(Math::WorldToScreenPoint(point, camera.Projection * camera.View, glm::vec2(96.0f), screen));
			// A few pixels averaged, so one pixel's shadow edge or dither doesn't decide it.
			glm::vec3 sum(0.0f);
			int count = 0;
			for (int dy = -1; dy <= 1; dy++)
				for (int dx = -1; dx <= 1; dx++)
				{
					const int x = std::clamp(static_cast<int>(screen.x) + dx, 0, 95);
					const int y = std::clamp(static_cast<int>(screen.y) + dy, 0, 95);
					sum += glm::vec3(pixels[static_cast<size_t>(y) * 96 + x]);
					count++;
				}
			return sum / static_cast<float>(count);
		};
		FloorLight light;
		light.NearRedWall = at(glm::vec3(-3.4f, 0.0f, -3.0f));
		light.FarCorner = at(glm::vec3(3.4f, 0.0f, -3.0f));
		return light;
	}

	Ref<LightProbeData> Bake(const Ref<Scene>& scene)
	{
		std::string error;
		Scope<GIBake> bake = GIBake::Start(scene, error);
		INFO(error);
		REQUIRE(bake);
		float last = -1.0f;
		while (!bake->Step(4))
		{
			CHECK(bake->GetProgress() >= last);
			last = bake->GetProgress();
		}
		CHECK(bake->GetStatus() == "Done");
		return bake->GetResult();
	}

	float Brightness(const glm::vec3& color) { return color.r * 0.2126f + color.g * 0.7152f + color.b * 0.0722f; }

}

TEST_CASE("[gpu] GI bake: probes inside walls are found and left out")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	Ref<Scene> scene = MakeRoom(1);

	// Load the meshes, then ask from inside a wall, the room's middle and outside.
	SceneRenderer renderer;
	renderer.SetViewportSize(8, 8);
	scene->OnRender(renderer, RenderCamera {});
	const BakeGeometry geometry(*scene);
	CHECK(geometry.GetMeshCount() == 7);
	CHECK(geometry.BackfaceShare(glm::vec3(-4.0f, 1.5f, 0.0f), 2.4f) > 0.9f);		// in the red wall
	CHECK(geometry.BackfaceShare(glm::vec3(0.0f, -0.1f, 0.0f), 2.4f) > 0.9f);		// in the floor
	CHECK(geometry.BackfaceShare(glm::vec3(0.0f, 1.5f, 0.0f), 2.4f) == 0.0f);		// the room's middle
	CHECK(geometry.BackfaceShare(glm::vec3(0.0f, 1.5f, 12.0f), 2.4f) == 0.0f);		// outside in front
	CHECK(geometry.BackfaceShare(glm::vec3(0.0f, 1.5f, 0.0f), 0.0f) == 0.0f);

	const Ref<LightProbeData> baked = Bake(scene);
	REQUIRE(baked);
	REQUIRE(baked->Grids.size() == 1);
	const LightProbeGrid& grid = baked->Grids[0];
	CHECK(grid.Counts == glm::uvec3(6, 3, 6));
	// Only the middle layer is in the open: the inner 4 by 4, and the two in the doorway.
	CHECK(grid.Valid[grid.Index(2, 1, 2)] == 1);
	CHECK(grid.Valid[grid.Index(0, 1, 2)] == 0);		// in the red wall
	CHECK(grid.Valid[grid.Index(2, 0, 2)] == 0);		// in the floor
	CHECK(grid.Valid[grid.Index(2, 2, 2)] == 0);		// in the ceiling
	CHECK(grid.Valid[grid.Index(2, 1, 5)] == 1);		// in the doorway
	CHECK(grid.Valid[grid.Index(0, 1, 5)] == 0);		// in the front wall
	const size_t valid = static_cast<size_t>(std::count(grid.Valid.begin(), grid.Valid.end(), uint8_t(1)));
	CHECK(valid == 18);

	// Probes inside walls aren't captured; probes in the open have ordinary light.
	for (size_t i = 0; i < grid.Probes.size(); i++)
	{
		const glm::vec3 up = SH::Irradiance(grid.Probes[i], glm::vec3(0.0f, 1.0f, 0.0f));
		CHECK(std::isfinite(up.r + up.g + up.b));
		if (!grid.Valid[i])
			CHECK(grid.Probes[i] == ProbeSH {});
		else
			CHECK(grid.Probes[i].C0.g > 0.0f);
	}
	// The scene the bake started from keeps the GI it had (none) until the result is given to it.
	CHECK(scene->GetLightProbes() == nullptr);
	CHECK(RenderDevice::GetValidationErrorCount() == 0);
}

TEST_CASE("[gpu] GI bake: indoors is darker than the open sky, the red wall bleeds red, and bounces add light")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();

	Ref<Scene> scene = MakeRoom(1);
	const FloorLight unbaked = MeasureFloor(scene);
	scene->SetLightProbes(Bake(scene));
	const FloorLight oneBounce = MeasureFloor(scene);

	Ref<Scene> twice = MakeRoom(2);
	twice->SetLightProbes(Bake(twice));
	const FloorLight twoBounces = MeasureFloor(twice);

	auto describe = [](const char* name, const FloorLight& light)
	{
		return std::string(name) + ": by the red wall (" + std::to_string(light.NearRedWall.r) + ", " + std::to_string(light.NearRedWall.g)
			+ ", " + std::to_string(light.NearRedWall.b) + "), far corner (" + std::to_string(light.FarCorner.r) + ", "
			+ std::to_string(light.FarCorner.g) + ", " + std::to_string(light.FarCorner.b) + ")";
	};
	INFO(describe("sky only", unbaked));
	INFO(describe("1 bounce", oneBounce));
	INFO(describe("2 bounces", twoBounces));

	// Without probes the closed room's shaded floor is lit as if the whole sky shone on it.
	CHECK(Brightness(oneBounce.FarCorner) < 0.7f * Brightness(unbaked.FarCorner));
	CHECK(Brightness(oneBounce.NearRedWall) < 0.7f * Brightness(unbaked.NearRedWall));
	// But some light still gets in, through the doorway and off the sunlit floor.
	CHECK(Brightness(oneBounce.FarCorner) > 0.0f);

	// Red light off the red wall: nothing lights the wall straight on (the sun runs along it), so it only
	// shows from the second bounce, when the light off the sunlit floor has reached the wall and come back.
	// Then the floor beside it is redder than across the room, and far redder than under the sky alone.
	const auto redness = [](const glm::vec3& color) { return color.r / std::max(color.g, 1e-5f); };
	CHECK(redness(twoBounces.NearRedWall) > 1.06f * redness(twoBounces.FarCorner));
	CHECK(redness(twoBounces.NearRedWall) > 1.3f * redness(unbaked.NearRedWall));

	// A second bounce carries more light into the shade.
	CHECK(Brightness(twoBounces.FarCorner) > 2.0f * Brightness(oneBounce.FarCorner));
	CHECK(Brightness(twoBounces.NearRedWall) > 2.0f * Brightness(oneBounce.NearRedWall));
	CHECK(RenderDevice::GetValidationErrorCount() == 0);
}

namespace {

	// A closed room 8 m across in every direction (inside -4 to 4), each side its own color, lit by a point
	// light in the middle, with a Reflection Probe filling it and looking from the middle. A white marker
	// sits high on the +X wall, towards +Z.
	Ref<Scene> MakeColorRoom()
	{
		Ref<Scene> scene = CreateRef<Scene>("Color room");
		SceneRendererSettings& settings = scene->GetSettings().Rendering;
		settings.BloomEnabled = false;
		settings.FXAAEnabled = false;
		settings.SSAOEnabled = false;
		settings.SSREnabled = false;
		settings.TAAEnabled = false;
		settings.Vignette = 0.0f;

		const glm::vec4 red(0.9f, 0.05f, 0.05f, 1.0f), green(0.05f, 0.9f, 0.05f, 1.0f), blue(0.05f, 0.05f, 0.9f, 1.0f);
		const glm::vec4 yellow(0.9f, 0.9f, 0.05f, 1.0f), magenta(0.9f, 0.05f, 0.9f, 1.0f), cyan(0.05f, 0.9f, 0.9f, 1.0f);
		const glm::vec4 white(1.0f);
		AddBox(*scene, "+X", { 4.1f, 0.0f, 0.0f }, { 0.2f, 8.4f, 8.4f }, &red);
		AddBox(*scene, "-X", { -4.1f, 0.0f, 0.0f }, { 0.2f, 8.4f, 8.4f }, &green);
		AddBox(*scene, "+Y", { 0.0f, 4.1f, 0.0f }, { 8.4f, 0.2f, 8.4f }, &blue);
		AddBox(*scene, "-Y", { 0.0f, -4.1f, 0.0f }, { 8.4f, 0.2f, 8.4f }, &yellow);
		AddBox(*scene, "+Z", { 0.0f, 0.0f, 4.1f }, { 8.4f, 8.4f, 0.2f }, &magenta);
		AddBox(*scene, "-Z", { 0.0f, 0.0f, -4.1f }, { 8.4f, 8.4f, 0.2f }, &cyan);
		AddBox(*scene, "Marker", { 3.95f, 2.5f, 2.5f }, { 0.1f, 1.5f, 1.5f }, &white);

		Entity light = scene->CreateEntity("Light");
		PointLightComponent& point = light.AddComponent<PointLightComponent>();
		point.Intensity = 30.0f;
		point.Range = 20.0f;

		Entity probe = scene->CreateEntity("Reflection Probe");
		probe.AddComponent<ReflectionProbeComponent>().Size = glm::vec3(8.0f);
		return scene;
	}

	glm::vec3 FaceAverage(const ReflectionProbeCapture& capture, uint32_t face, uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1)
	{
		glm::vec3 sum(0.0f);
		for (uint32_t y = y0; y < y1; y++)
			for (uint32_t x = x0; x < x1; x++)
			{
				const uint16_t* texel = capture.Faces.data() + ((static_cast<size_t>(face) * capture.Size + y) * capture.Size + x) * 4;
				sum += glm::vec3(glm::unpackHalf1x16(texel[0]), glm::unpackHalf1x16(texel[1]), glm::unpackHalf1x16(texel[2]));
			}
		return sum / static_cast<float>((x1 - x0) * (y1 - y0));
	}

	// The light (before exposure) at 'point', as a camera at 'from' sees it: three pixels by three.
	glm::vec3 SeenAt(const Ref<Scene>& scene, const glm::vec3& from, const glm::vec3& point)
	{
		SceneRenderer renderer;
		renderer.SetViewportSize(96, 96);
		RenderCamera camera;
		camera.Position = from;
		camera.View = glm::lookAt(from, point, std::abs(glm::normalize(point - from).y) > 0.99f ? glm::vec3(0, 0, -1) : glm::vec3(0, 1, 0));
		camera.Projection = Math::PerspectiveProjection(glm::radians(40.0f), 1.0f, 0.05f, 100.0f);
		camera.NearClip = 0.05f;
		camera.FarClip = 100.0f;
		for (int frame = 0; frame < 2; frame++)
			scene->OnRender(renderer, camera);
		const std::vector<glm::vec4> pixels = Renderer::ReadbackTextureFloat(renderer.GetHDRImage());
		REQUIRE(pixels.size() == 96u * 96u);
		glm::vec3 sum(0.0f);
		for (int dy = -1; dy <= 1; dy++)
			for (int dx = -1; dx <= 1; dx++)
				sum += glm::vec3(pixels[static_cast<size_t>(48 + dy) * 96 + static_cast<size_t>(48 + dx)]);
		return sum / 9.0f;
	}

}

TEST_CASE("[gpu] Reflection probe bake: each face of its view sees the wall that way, the right way round")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();
	Ref<Scene> scene = MakeColorRoom();

	// Without a GI Volume, Bake GI bakes just the Reflection Probe.
	std::string error;
	Scope<GIBake> bake = GIBake::Start(scene, error);
	INFO(error);
	REQUIRE(bake);
	CHECK(bake->GetReflectionProbeCount() == 1);
	CHECK(bake->GetStatus() == "Reflections: probe 1 of 1");
	while (!bake->Step(4))
		;
	const Ref<LightProbeData> result = bake->GetResult();
	REQUIRE(result);
	CHECK(result->Grids.empty());
	REQUIRE(result->ReflectionProbes.size() == 1);
	const ReflectionProbeCapture& capture = result->ReflectionProbes[0];
	CHECK(capture.Size == ReflectionProbeComponent::c_Resolution);
	CHECK(capture.Position == glm::vec3(0.0f));
	REQUIRE(capture.Faces.size() == capture.GetValueCount());

	// Each face's middle shows its wall's color: +X red, -X green, +Y blue, -Y yellow, +Z magenta, -Z cyan.
	const uint32_t size = capture.Size, quarter = size / 4;
	const glm::vec3 expected[6] = { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 }, { 1, 1, 0 }, { 1, 0, 1 }, { 0, 1, 1 } };
	for (uint32_t face = 0; face < 6; face++)
	{
		const glm::vec3 seen = FaceAverage(capture, face, quarter, quarter, size - quarter, size - quarter);
		INFO("face ", face, ": ", seen.r, " ", seen.g, " ", seen.b);
		CHECK(seen.r + seen.g + seen.b > 0.05f);
		for (int c = 0; c < 3; c++)
		{
			if (expected[face][c] > 0.5f)
				CHECK(seen[c] > 4.0f * std::min(std::min(seen.r, seen.g), seen.b));
			else
				CHECK(seen[c] < 0.3f * std::max(std::max(seen.r, seen.g), seen.b));
		}
	}

	// The white marker (high on the +X wall, towards +Z) is at the top left of the +X face, as the GPU
	// reads cube maps (+X's left is +Z): there, green is as strong as red; at the top right it isn't.
	const glm::vec3 topLeft = FaceAverage(capture, 0, size / 8, size / 8, size / 4, size / 4);
	const glm::vec3 topRight = FaceAverage(capture, 0, size - size / 4, size / 8, size - size / 8, size / 4);
	const glm::vec3 bottomLeft = FaceAverage(capture, 0, size / 8, size - size / 4, size / 4, size - size / 8);
	INFO("+X face: top left ", topLeft.r, " ", topLeft.g, "; top right ", topRight.r, " ", topRight.g, "; bottom left ", bottomLeft.r, " ", bottomLeft.g);
	CHECK(topLeft.g > 0.6f * topLeft.r);
	CHECK(topRight.g < 0.2f * topRight.r);
	CHECK(bottomLeft.g < 0.2f * bottomLeft.r);
	CHECK(RenderDevice::GetValidationErrorCount() == 0);
}

TEST_CASE("[gpu] Reflection probes: a mirror inside one reflects the room, lined up with its walls by box projection")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();
	Ref<Scene> scene = MakeColorRoom();
	Ref<LightProbeData> baked = Bake(scene);
	REQUIRE(baked->ReflectionProbes.size() == 1);

	// A mirror on the floor near the +X wall, seen from above it at a slant.
	Ref<Material> mirror = CreateRef<Material>("Mirror");
	mirror->EditProperties().AlbedoColor = glm::vec4(1.0f);
	mirror->EditProperties().Metallic = 1.0f;
	mirror->EditProperties().Roughness = 0.0f;
	AssetManager::RegisterMaterial("Materials/TestMirror.bmat", mirror);
	Entity tile = AddBox(*scene, "Mirror", { 3.25f, -3.95f, 0.0f }, { 1.5f, 0.1f, 2.0f });
	tile.GetComponent<MeshRendererComponent>().MaterialPath = "Materials/TestMirror.bmat";
	const glm::vec3 point(3.5f, -3.9f, 0.0f), eye(3.0f, -1.0f, 0.0f);

	// The ray reflected at the mirror goes steeply up and a little towards +X: from the mirror it meets the
	// red +X wall half a meter on, but from the room's middle, where the probe looked, that direction
	// meets the blue ceiling. Box projection follows the ray from the mirror; without it, from the middle.
	scene->SetLightProbes(baked);
	const glm::vec3 projected = SeenAt(scene, eye, point);
	INFO("box projection: ", projected.r, " ", projected.g, " ", projected.b);
	CHECK(projected.r > 3.0f * projected.b);
	scene->GetRegistry().view<ReflectionProbeComponent>().each([](ReflectionProbeComponent& probe) { probe.BoxProjection = false; });
	const glm::vec3 distant = SeenAt(scene, eye, point);
	INFO("as if far away: ", distant.r, " ", distant.g, " ", distant.b);
	CHECK(distant.b > 3.0f * distant.r);

	// Without the probe the mirror has no sky to reflect (the room has none): nearly black.
	scene->SetLightProbes(nullptr);
	const glm::vec3 none = SeenAt(scene, eye, point);
	INFO("no probe: ", none.r, " ", none.g, " ", none.b);
	CHECK(none.r + none.g + none.b < 0.2f * (distant.r + distant.g + distant.b));
	AssetManager::Invalidate("Materials/TestMirror.bmat");
	CHECK(RenderDevice::GetValidationErrorCount() == 0);
}

TEST_CASE("[gpu] GI bake: a scene without a GI Volume or Reflection Probe says how to add one")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	Ref<Scene> scene = CreateRef<Scene>("Empty");
	scene->CreateEntity("Box").AddComponent<MeshRendererComponent>();
	std::string error;
	CHECK(GIBake::Start(scene, error) == nullptr);
	CHECK(error.find("GI Volume") != std::string::npos);
	CHECK(error.find("Reflection Probe") != std::string::npos);
	CHECK(GIBake::Start(nullptr, error) == nullptr);
}
