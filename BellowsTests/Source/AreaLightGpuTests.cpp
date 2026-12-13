#include <doctest/doctest.h>

#include "TestUtilities.h"

#include "Bellows/Core/Application.h"
#include "Bellows/Math/Math.h"
#include "Bellows/Renderer/Image.h"
#include "Bellows/Renderer/Material.h"
#include "Bellows/Renderer/RenderDevice.h"
#include "Bellows/Renderer/Renderer.h"
#include "Bellows/Renderer/SceneRenderer.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <string>
#include <vector>

using namespace Bellows;

namespace {

	constexpr uint32_t c_Size = 256;

	const RenderCamera& Camera()
	{
		static const RenderCamera camera = []
		{
			RenderCamera c;
			c.Position = glm::vec3(0.0f, 4.0f, 6.0f);
			c.View = glm::lookAt(c.Position, glm::vec3(0.0f, 0.0f, 0.5f), glm::vec3(0.0f, 1.0f, 0.0f));
			c.NearClip = 0.1f;
			c.FarClip = 100.0f;
			c.Projection = Math::PerspectiveProjection(glm::radians(50.0f), 1.0f, c.NearClip, c.FarClip);
			return c;
		}();
		return camera;
	}

	// A light 2 m over the floor, facing down (Up x Right = -Y).
	AreaLightData Overhead(AreaLightShape shape)
	{
		AreaLightData light;
		light.Geometry.Shape = shape;
		light.Geometry.Center = glm::vec3(0.0f, 2.0f, 0.0f);
		light.Geometry.Right = glm::vec3(1.0f, 0.0f, 0.0f);
		light.Geometry.Up = glm::vec3(0.0f, 0.0f, -1.0f);
		light.Geometry.Width = 1.0f;
		light.Geometry.Height = 1.0f;
		light.Geometry.Radius = 0.3f;
		light.Geometry.Length = 1.0f;
		light.Intensity = 12.0f;
		light.Range = 12.0f;
		return light;
	}

	struct Setup
	{
		std::vector<AreaLightData> Lights;
		bool Blocker = false;			// A box hanging between the light and the floor
		float FloorRoughness = 0.7f;
		float FloorMetallic = 0.0f;
		bool Shadows = true;
	};

	Image Render(const Setup& setup, const std::string& name)
	{
		SceneRenderer renderer;
		renderer.SetViewportSize(c_Size, c_Size);
		SceneRendererSettings& settings = renderer.GetSettings();
		settings.SSAOEnabled = false;
		settings.FXAAEnabled = false;
		settings.Vignette = 0.0f;
		settings.BloomIntensity = 0.0f;
		settings.ShadowsEnabled = setup.Shadows;
		// No tone curve, so brightnesses compare as light does (At undoes the sRGB encoding).
		settings.ToneMapper = Tonemapper::None;

		Ref<Material> floor = CreateRef<Material>("Floor");
		floor->EditProperties().AlbedoColor = glm::vec4(0.8f, 0.8f, 0.8f, 1.0f);
		floor->EditProperties().Roughness = setup.FloorRoughness;
		floor->EditProperties().Metallic = setup.FloorMetallic;

		// Two frames: the first makes the area shadow map.
		for (int frame = 0; frame < 2; frame++)
		{
			renderer.BeginScene(Camera());
			EnvironmentSettings environment;
			environment.AmbientColor = glm::vec3(0.0f);
			renderer.SetEnvironment(environment);
			for (const AreaLightData& light : setup.Lights)
				renderer.SubmitAreaLight(light);
			renderer.SubmitMesh(Renderer::GetPrimitiveMesh(PrimitiveMesh::Plane), glm::scale(glm::mat4(1.0f), glm::vec3(12.0f)), 1, floor);
			if (setup.Blocker)
				renderer.SubmitMesh(Renderer::GetPrimitiveMesh(PrimitiveMesh::Cube),
					glm::scale(glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 1.0f, 0.0f)), glm::vec3(0.5f, 0.1f, 0.5f)), 2);
			renderer.EndScene();
		}
		Image image = Renderer::ReadbackTexture(renderer.GetFinalImage());
		image.SavePNG(BellowsTests::GetTestOutputDirectory() / name);
		return image;
	}

	glm::vec2 OnScreen(const glm::vec3& world)
	{
		glm::vec2 screen(0.0f);
		REQUIRE(Math::WorldToScreenPoint(world, Camera().Projection * Camera().View, glm::vec2(static_cast<float>(c_Size)), screen));
		REQUIRE(screen.x >= 2.0f);
		REQUIRE(screen.y >= 2.0f);
		REQUIRE(screen.x <= c_Size - 3.0f);
		REQUIRE(screen.y <= c_Size - 3.0f);
		return screen;
	}

	// The light the floor reflects around a point on it (linear, 0 to 1).
	float At(const Image& image, const glm::vec3& world)
	{
		const glm::vec2 screen = OnScreen(world);
		const glm::vec4 c = image.GetAverageColor(static_cast<uint32_t>(screen.x) - 2, static_cast<uint32_t>(screen.y) - 2, 4, 4);
		const auto linear = [](float v) { return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f); };
		return (linear(c.r) + linear(c.g) + linear(c.b)) / 3.0f;
	}

	// The box round the pixels at least 'share' as bright as the brightest one.
	glm::vec2 BrightSize(const Image& image, float share)
	{
		float brightest = 0.0f;
		for (uint32_t y = 0; y < c_Size; y++)
			for (uint32_t x = 0; x < c_Size; x++)
				brightest = std::max(brightest, static_cast<float>(image.GetPixel(x, y).g));
		glm::vec2 low(static_cast<float>(c_Size)), high(0.0f);
		for (uint32_t y = 0; y < c_Size; y++)
			for (uint32_t x = 0; x < c_Size; x++)
				if (static_cast<float>(image.GetPixel(x, y).g) >= brightest * share)
				{
					low = glm::min(low, glm::vec2(static_cast<float>(x), static_cast<float>(y)));
					high = glm::max(high, glm::vec2(static_cast<float>(x), static_cast<float>(y)));
				}
		return high - low + 1.0f;
	}

}

TEST_CASE("[gpu] Area lights light the floor below them, only forward when one-sided, both ways when two-sided")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();

	// Values are read before INFO, which mustn't run a REQUIRE while it reports.
	const glm::vec3 below(0.0f), aside(2.5f, 0.0f, 0.0f);
	Setup down;
	down.Lights = { Overhead(AreaLightShape::Rectangle) };
	const Image lit = Render(down, "AreaLight_Down.png");
	const float litBelow = At(lit, below), litAside = At(lit, aside);
	INFO("below " << litBelow << ", aside " << litAside);
	CHECK(litBelow > 0.1f);
	CHECK(litAside < litBelow * 0.6f);

	Setup up = down;
	up.Lights[0].Geometry.Up = glm::vec3(0.0f, 0.0f, 1.0f);	// Facing the sky
	const Image dark = Render(up, "AreaLight_Up.png");
	CHECK(At(dark, below) < 0.02f);

	up.Lights[0].Geometry.TwoSided = true;
	const Image both = Render(up, "AreaLight_TwoSided.png");
	CHECK(At(both, below) == doctest::Approx(litBelow).epsilon(0.03));

	// Every shape lights the floor below it.
	for (AreaLightShape shape : { AreaLightShape::Disk, AreaLightShape::Sphere, AreaLightShape::Tube })
	{
		Setup one;
		one.Lights = { Overhead(shape) };
		const Image image = Render(one, std::string("AreaLight_") + AreaLightShapeName(shape) + ".png");
		const float shapeBelow = At(image, below), shapeAside = At(image, aside);
		INFO(AreaLightShapeName(shape) << ": below " << shapeBelow << ", aside " << shapeAside);
		CHECK(shapeBelow > 0.05f);
		CHECK(shapeAside < shapeBelow);
	}
	CHECK(RenderDevice::GetValidationErrorCount() == 0);
}

TEST_CASE("[gpu] Area lights cast shadows whose edges soften as the light grows, and none when told not to")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();

	const glm::vec3 below(0.0f);
	Setup open;
	open.Lights = { Overhead(AreaLightShape::Rectangle) };
	open.Lights[0].Geometry.Width = open.Lights[0].Geometry.Height = 0.2f;
	const Image unblocked = Render(open, "AreaShadow_Open.png");

	Setup blocked = open;
	blocked.Blocker = true;
	const Image shadowed = Render(blocked, "AreaShadow_Small.png");
	const float openBelow = At(unblocked, below), blockedBelow = At(shadowed, below);
	INFO("open " << openBelow << ", blocked " << blockedBelow);
	CHECK(blockedBelow < openBelow * 0.05f);

	Setup noShadows = blocked;
	noShadows.Lights[0].CastShadows = false;
	CHECK(At(Render(noShadows, "AreaShadow_Off.png"), below) == doctest::Approx(openBelow).epsilon(0.03));
	Setup shadowsOff = blocked;
	shadowsOff.Shadows = false;
	CHECK(At(Render(shadowsOff, "AreaShadow_SettingOff.png"), below) == doctest::Approx(openBelow).epsilon(0.03));

	// The same box under a big light: the light reaches round it (by its geometry, about half gets past at
	// the middle), and across the shadow's edge the floor brightens over a longer way.
	Setup big = blocked;
	big.Lights[0].Geometry.Width = big.Lights[0].Geometry.Height = 1.6f;
	const Image soft = Render(big, "AreaShadow_Big.png");
	auto edgeWidth = [](const Image& image, const Image& unshaded)
	{
		// From the shadow's middle outward along +X, in 2 cm steps: how far from a quarter of the open
		// floor's brightness to three quarters.
		float start = 0.0f, end = -1.0f;
		bool started = false;
		for (int step = 0; step <= 100; step++)
		{
			const glm::vec3 point(0.02f * static_cast<float>(step), 0.0f, 0.0f);
			const float share = At(image, point) / std::max(At(unshaded, point), 1e-3f);
			if (!started && share > 0.25f)
			{
				start = point.x;
				started = true;
			}
			if (end < 0.0f && share > 0.75f)
				end = point.x;
		}
		return end - start;
	};
	Setup bigOpen = big;
	bigOpen.Blocker = false;
	const Image bigUnblocked = Render(bigOpen, "AreaShadow_BigOpen.png");
	const float hard = edgeWidth(shadowed, unblocked), wide = edgeWidth(soft, bigUnblocked);
	const float bigMiddle = At(soft, below) / At(bigUnblocked, below);
	INFO("edge under the small light " << hard << " m, under the big one " << wide << " m; the big one's middle " << bigMiddle);
	CHECK(bigMiddle > 0.35f);
	CHECK(bigMiddle < 0.8f);
	CHECK(hard > 0.0f);
	CHECK(wide > hard * 2.0f);
	CHECK(RenderDevice::GetValidationErrorCount() == 0);
}

TEST_CASE("[gpu] An area light's highlight on a shiny floor takes its shape")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();

	// A long, thin rectangle across the view, then along it: the highlight's box turns with it.
	Setup across;
	across.Lights = { Overhead(AreaLightShape::Rectangle) };
	across.Lights[0].Geometry.Width = 2.0f;
	across.Lights[0].Geometry.Height = 0.15f;
	across.FloorRoughness = 0.15f;
	across.FloorMetallic = 1.0f;
	across.Shadows = false;
	Setup along = across;
	std::swap(along.Lights[0].Geometry.Width, along.Lights[0].Geometry.Height);
	const glm::vec2 wide = BrightSize(Render(across, "AreaHighlight_Across.png"), 0.8f);
	const glm::vec2 tall = BrightSize(Render(along, "AreaHighlight_Along.png"), 0.8f);
	INFO("across: " << wide.x << " by " << wide.y << ", along: " << tall.x << " by " << tall.y);
	CHECK(wide.x / wide.y > 2.0f * (tall.x / tall.y));
	CHECK(RenderDevice::GetValidationErrorCount() == 0);
}
