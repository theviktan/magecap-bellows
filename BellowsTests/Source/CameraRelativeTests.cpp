#include <doctest/doctest.h>

#include "TestUtilities.h"

#include "Bellows/Core/Application.h"
#include "Bellows/Math/Math.h"
#include "Bellows/Renderer/Image.h"
#include "Bellows/Renderer/RenderDevice.h"
#include "Bellows/Renderer/Renderer.h"
#include "Bellows/Renderer/SceneRenderer.h"
#include "Bellows/Scene/Components.h"
#include "Bellows/Scene/Entity.h"
#include "Bellows/Scene/Scene.h"

#include <glm/gtc/matrix_transform.hpp>

#include <cmath>
#include <string>

using namespace Bellows;

namespace {

	constexpr uint32_t c_Width = 320, c_Height = 180;

	// A small town block placed around 'origin': houses (instanced), a ground, a lamp and the sun, seen
	// from a camera 15 m away. Everything moves with 'origin', so the picture should be the same anywhere.
	Image RenderBlock(const glm::vec3& origin, uint32_t* centerID = nullptr)
	{
		Ref<Scene> scene = CreateRef<Scene>("Far block");
		SceneRendererSettings& settings = scene->GetSettings().Rendering;
		settings.BloomEnabled = false;
		settings.FXAAEnabled = false;
		settings.Vignette = 0.0f;
		settings.SSAOEnabled = false;
		Entity sun = scene->CreateEntity("Sun");
		sun.AddComponent<DirectionalLightComponent>().Intensity = 3.0f;
		sun.GetTransform().SetRotationEuler(glm::radians(glm::vec3(-50.0f, 150.0f, 0.0f)));
		Entity lamp = scene->CreateEntity("Lamp");
		lamp.GetTransform().Translation = origin + glm::vec3(-3.0f, 2.0f, 3.0f);
		auto& light = lamp.AddComponent<PointLightComponent>();
		light.Color = { 1.0f, 0.5f, 0.2f };
		light.Intensity = 20.0f;
		Entity ground = scene->CreateEntity("Ground");
		ground.GetTransform().Translation = origin;
		ground.GetTransform().Scale = glm::vec3(40.0f);
		ground.AddComponent<MeshRendererComponent>().MeshPath = "Builtin/Plane";
		Entity houses = scene->CreateEntity("Houses");
		houses.GetTransform().Translation = origin;
		auto& instances = houses.AddComponent<MeshInstancesComponent>();
		for (int x = -2; x <= 2; x++)
			for (int z = -2; z <= 0; z++)
				instances.Instances.push_back({ { 3.0f * x, 1.0f, 3.0f * z }, { 0.0f, 0.3f * (x + z), 0.0f }, { 1.6f, 2.0f, 1.6f } });

		RenderCamera camera;
		camera.Position = origin + glm::vec3(0.0f, 7.0f, 13.0f);
		camera.View = glm::lookAt(camera.Position, origin + glm::vec3(0.0f, 1.0f, -2.0f), glm::vec3(0.0f, 1.0f, 0.0f));
		camera.NearClip = 0.1f;
		camera.FarClip = 300.0f;
		camera.Projection = Math::PerspectiveProjection(glm::radians(50.0f), static_cast<float>(c_Width) / c_Height, camera.NearClip, camera.FarClip);

		SceneRenderer renderer;
		renderer.SetViewportSize(c_Width, c_Height);
		for (int frame = 0; frame < 2; frame++)
			scene->OnRender(renderer, camera);
		if (centerID)
			*centerID = renderer.ReadEntityID(c_Width / 2, c_Height / 2) == houses.GetRenderID() ? 1u : 0u;
		return Renderer::ReadbackTexture(renderer.GetFinalImage());
	}

	// How much two pictures differ: the mean over every pixel, and how many pixels are clearly different.
	struct Difference
	{
		float Mean = 0.0f;
		int ChangedPixels = 0;
	};

	Difference Compare(const Image& a, const Image& b)
	{
		Difference difference;
		double total = 0.0;
		for (uint32_t y = 0; y < c_Height; y++)
		{
			for (uint32_t x = 0; x < c_Width; x++)
			{
				const glm::vec3 ca = glm::vec3(a.GetAverageColor(static_cast<int>(x), static_cast<int>(y), 1, 1));
				const glm::vec3 cb = glm::vec3(b.GetAverageColor(static_cast<int>(x), static_cast<int>(y), 1, 1));
				const float d = std::max({ std::abs(ca.r - cb.r), std::abs(ca.g - cb.g), std::abs(ca.b - cb.b) });
				total += d;
				if (d > 0.1f)
					difference.ChangedPixels++;
			}
		}
		difference.Mean = static_cast<float>(total / (c_Width * c_Height));
		return difference;
	}

}

TEST_CASE("[gpu] A town block 10 km from the origin draws as it does at the origin: shapes, shadows and light hold still")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();

	uint32_t nearID = 0, farID = 0;
	const Image nearImage = RenderBlock(glm::vec3(0.0f), &nearID);
	const Image farImage = RenderBlock(glm::vec3(10000.0f, 0.0f, -10000.0f), &farID);
	REQUIRE(nearImage.IsValid());
	REQUIRE(farImage.IsValid());
	nearImage.SavePNG(BellowsTests::GetTestOutputDirectory() / "TownBlockAtOrigin.png");
	farImage.SavePNG(BellowsTests::GetTestOutputDirectory() / "TownBlock10km.png");

	// Float positions out there are good to about a millimeter, so the two pictures differ by at most an
	// edge pixel here and there: no shaking vertices, no shadow acne, no light swimming.
	const Difference difference = Compare(nearImage, farImage);
	INFO("mean difference ", difference.Mean, ", changed pixels ", difference.ChangedPixels);
	CHECK(difference.Mean < 0.003f);
	CHECK(difference.ChangedPixels < 40);
	CHECK(nearID == 1u);
	CHECK(farID == 1u);
	CHECK(RenderDevice::GetValidationErrorCount() == 0);
}
