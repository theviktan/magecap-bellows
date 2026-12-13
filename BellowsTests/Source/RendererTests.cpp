#include <doctest/doctest.h>

#include "TestUtilities.h"

#include "Bellows/Asset/MeshImporter.h"
#include "Bellows/Math/Math.h"
#include "Bellows/Renderer/Environment.h"
#include "Bellows/Renderer/Mesh.h"
#include "Bellows/Renderer/RenderDevice.h"
#include "Bellows/Renderer/Renderer.h"
#include "Bellows/Renderer/SceneRenderer.h"
#include "Bellows/Renderer/Texture.h"

#include <glm/gtc/matrix_transform.hpp>

#include <functional>

using namespace Bellows;

namespace {

	RenderCamera MakeCamera(const glm::vec3& position, const glm::vec3& target, float aspect)
	{
		RenderCamera camera;
		camera.Position = position;
		camera.View = glm::lookAt(position, target, glm::vec3(0.0f, 1.0f, 0.0f));
		camera.NearClip = 0.1f;
		camera.FarClip = 200.0f;
		camera.Projection = Math::PerspectiveProjection(glm::radians(50.0f), aspect, camera.NearClip, camera.FarClip);
		return camera;
	}

}

TEST_CASE("[gpu] Renderer initializes with all shared resources")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	CHECK(Renderer::IsInitialized());
	CHECK(Renderer::GetBRDFLut() != nullptr);
	CHECK(Renderer::GetWhiteTexture() != nullptr);
	CHECK(Renderer::GetShader("PBR.frag") != nullptr);
	CHECK(RenderDevice::GetValidationErrorCount() == 0);
}

TEST_CASE("[gpu] SceneRenderer renders a lit, shadowed cube")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();

	SceneRenderer renderer;
	renderer.SetViewportSize(320, 180);

	Ref<Environment> environment = Environment::CreateProcedural(ProceduralSkySettings {}, EnvironmentQuality { 64, 16, 32, 32 });
	REQUIRE(environment);

	Ref<Material> red = CreateRef<Material>("Red");
	red->EditProperties().AlbedoColor = glm::vec4(0.8f, 0.05f, 0.05f, 1.0f);
	red->EditProperties().Roughness = 0.4f;

	for (int frame = 0; frame < 2; frame++)
	{
		renderer.BeginScene(MakeCamera(glm::vec3(2.5f, 2.0f, 3.5f), glm::vec3(0.0f, 0.3f, 0.0f), 320.0f / 180.0f));
		EnvironmentSettings settings;
		settings.EnvironmentMap = environment;
		renderer.SetEnvironment(settings);
		DirectionalLightData sun;
		sun.Direction = glm::normalize(glm::vec3(-0.4f, -1.0f, -0.3f));
		sun.Intensity = 3.0f;
		renderer.SubmitDirectionalLight(sun);
		renderer.SubmitMesh(Renderer::GetPrimitiveMesh(PrimitiveMesh::Cube), glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.5f, 0.0f)), 7, red);
		renderer.SubmitMesh(Renderer::GetPrimitiveMesh(PrimitiveMesh::Plane), glm::scale(glm::mat4(1.0f), glm::vec3(10.0f)), 8);
		renderer.EndScene();
	}

	Image image = Renderer::ReadbackTexture(renderer.GetFinalImage());
	REQUIRE(image.IsValid());
	image.SavePNG(BellowsTests::GetTestOutputDirectory() / "SceneRenderer_Cube.png");

	// The cube sits in the middle of the frame and must be clearly red.
	const glm::vec4 center = image.GetAverageColor(150, 80, 20, 20);
	CHECK(center.r > 0.25f);
	CHECK(center.r > center.g * 2.0f);
	CHECK(center.r > center.b * 2.0f);

	// The top of the frame shows the sky (blue-ish, not black).
	const glm::vec4 sky = image.GetAverageColor(0, 0, 320, 10);
	CHECK(sky.b > 0.2f);

	// Entity picking reads back the submitted IDs.
	CHECK(renderer.ReadEntityID(160, 90) == 7u);
	CHECK(renderer.ReadEntityID(10, 170) == 8u);

	CHECK(renderer.GetStatistics().DrawCalls > 0);
	CHECK(RenderDevice::GetValidationErrorCount() == 0);
}

TEST_CASE("[gpu] A mirrored mesh (a negative scale) shows its outside, lit as the unmirrored one")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();

	Ref<Environment> environment = Environment::CreateProcedural(ProceduralSkySettings {}, EnvironmentQuality { 64, 16, 32, 32 });
	REQUIRE(environment);
	Ref<Material> red = CreateRef<Material>("Red");
	red->EditProperties().AlbedoColor = glm::vec4(0.8f, 0.05f, 0.05f, 1.0f);

	// The cube and floor are symmetric about x = 0, so mirroring them in x changes nothing a viewer
	// can see, as long as their triangles are seen from the right side.
	auto render = [&](float mirror, SceneRenderer& renderer)
	{
		renderer.SetViewportSize(320, 180);
		for (int frame = 0; frame < 2; frame++)
		{
			renderer.BeginScene(MakeCamera(glm::vec3(2.5f, 2.0f, 3.5f), glm::vec3(0.0f, 0.3f, 0.0f), 320.0f / 180.0f));
			EnvironmentSettings settings;
			settings.EnvironmentMap = environment;
			renderer.SetEnvironment(settings);
			DirectionalLightData sun;
			sun.Direction = glm::normalize(glm::vec3(-0.4f, -1.0f, -0.3f));
			sun.Intensity = 3.0f;
			renderer.SubmitDirectionalLight(sun);
			const glm::mat4 flip = glm::scale(glm::mat4(1.0f), glm::vec3(mirror, 1.0f, 1.0f));
			renderer.SubmitMesh(Renderer::GetPrimitiveMesh(PrimitiveMesh::Cube), glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.5f, 0.0f)) * flip, 7, red);
			renderer.SubmitMesh(Renderer::GetPrimitiveMesh(PrimitiveMesh::Plane), glm::scale(glm::mat4(1.0f), glm::vec3(10.0f)) * flip, 8);
			renderer.EndScene();
		}
		return Renderer::ReadbackTexture(renderer.GetFinalImage());
	};

	SceneRenderer plainRenderer, mirroredRenderer;
	const Image plain = render(1.0f, plainRenderer);
	const Image mirrored = render(-1.0f, mirroredRenderer);
	REQUIRE(plain.IsValid());
	REQUIRE(mirrored.IsValid());
	mirrored.SavePNG(BellowsTests::GetTestOutputDirectory() / "SceneRenderer_MirroredCube.png");

	CHECK(mirroredRenderer.ReadEntityID(160, 90) == 7u);
	CHECK(mirroredRenderer.ReadEntityID(10, 170) == 8u);		// The floor isn't culled away
	for (const glm::ivec2& at : { glm::ivec2(150, 80), glm::ivec2(120, 60), glm::ivec2(180, 100), glm::ivec2(10, 160) })
	{
		const glm::vec4 a = plain.GetAverageColor(at.x, at.y, 12, 12);
		const glm::vec4 b = mirrored.GetAverageColor(at.x, at.y, 12, 12);
		INFO("at ", at.x, ", ", at.y, ": ", a.r, " ", a.g, " ", a.b, " against ", b.r, " ", b.g, " ", b.b);
		CHECK(glm::length(glm::vec3(a) - glm::vec3(b)) < 0.03f);
	}
	CHECK(RenderDevice::GetValidationErrorCount() == 0);
}

TEST_CASE("[gpu] An unlit material shows its color whatever the light; a lit one changes with it")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();

	Ref<Material> lit = CreateRef<Material>("Lit");
	lit->EditProperties().AlbedoColor = glm::vec4(0.1f, 0.5f, 0.1f, 1.0f);
	Ref<Material> unlit = CreateRef<Material>("Unlit");
	unlit->EditProperties().AlbedoColor = glm::vec4(0.1f, 0.5f, 0.1f, 1.0f);
	unlit->EditProperties().Unlit = true;

	// The unlit cube (left) and the lit one (right), seen from the front so both show a top and a side.
	auto render = [&](float sunIntensity, SceneRenderer& renderer)
	{
		renderer.SetViewportSize(320, 180);
		// Vignette and bloom change a color by where it is on screen; off, so one flat color reads the same everywhere.
		renderer.GetSettings().Vignette = 0.0f;
		renderer.GetSettings().BloomEnabled = false;
		for (int frame = 0; frame < 2; frame++)
		{
			renderer.BeginScene(MakeCamera(glm::vec3(0.0f, 2.2f, 4.0f), glm::vec3(0.0f, 0.4f, 0.0f), 320.0f / 180.0f));
			DirectionalLightData sun;
			sun.Direction = glm::normalize(glm::vec3(-0.3f, -1.0f, -0.4f));
			sun.Intensity = sunIntensity;
			renderer.SubmitDirectionalLight(sun);
			renderer.SubmitMesh(Renderer::GetPrimitiveMesh(PrimitiveMesh::Cube), glm::translate(glm::mat4(1.0f), glm::vec3(-0.9f, 0.5f, 0.0f)), 1, unlit);
			renderer.SubmitMesh(Renderer::GetPrimitiveMesh(PrimitiveMesh::Cube), glm::translate(glm::mat4(1.0f), glm::vec3(0.9f, 0.5f, 0.0f)), 2, lit);
			renderer.EndScene();
		}
		return Renderer::ReadbackTexture(renderer.GetFinalImage());
	};

	SceneRenderer dimRenderer, brightRenderer;
	const Image dim = render(0.5f, dimRenderer);
	const Image bright = render(6.0f, brightRenderer);
	REQUIRE(dim.IsValid());
	REQUIRE(bright.IsValid());
	bright.SavePNG(BellowsTests::GetTestOutputDirectory() / "SceneRenderer_Unlit.png");

	// Find each cube's top and front in the picture: 6 rows in from its highest or lowest green row, in
	// the middle of that row (an edge pixel blends with the gray background). The unlit cube is in the
	// left half, the lit one in the right. One readback, not a GPU read per pixel.
	auto isGreen = [&](uint32_t x, uint32_t y) { const glm::u8vec4 pixel = bright.GetPixel(x, y); return pixel.g > pixel.r + 30 && pixel.g > pixel.b + 30; };
	auto find = [&](uint32_t fromX, uint32_t toX, bool top)
	{
		for (int step = 0; step < 180; step++)
		{
			const int y = top ? step : 179 - step;
			uint32_t first = toX, last = 0;
			for (uint32_t x = fromX; x < toX; x++)
			{
				if (isGreen(x, static_cast<uint32_t>(y)))
				{
					first = std::min(first, x);
					last = x;
				}
			}
			if (first < toX)
				return glm::ivec2(static_cast<int>((first + last) / 2), y + (top ? 6 : -6));
		}
		return glm::ivec2(-1);
	};
	const glm::ivec2 unlitTop = find(0, 160, true);
	const glm::ivec2 unlitFront = find(0, 160, false);
	const glm::ivec2 litTop = find(160, 320, true);
	REQUIRE(unlitTop.x >= 0);
	REQUIRE(unlitFront.x >= 0);
	REQUIRE(litTop.x >= 0);
	CHECK(brightRenderer.ReadEntityID(unlitTop.x, unlitTop.y) == 1u);
	CHECK(brightRenderer.ReadEntityID(unlitFront.x, unlitFront.y) == 1u);
	CHECK(brightRenderer.ReadEntityID(litTop.x, litTop.y) == 2u);

	auto color = [](const Image& image, glm::ivec2 at) { return glm::vec3(image.GetAverageColor(at.x - 2, at.y - 2, 4, 4)); };
	// Unlit: the same under both suns, and its top and front are one flat color.
	INFO("unlit top ", color(dim, unlitTop).g, " / ", color(bright, unlitTop).g, ", front ", color(bright, unlitFront).g);
	CHECK(glm::length(color(dim, unlitTop) - color(bright, unlitTop)) < 0.01f);
	CHECK(glm::length(color(bright, unlitTop) - color(bright, unlitFront)) < 0.01f);
	CHECK(color(bright, unlitTop).g > color(bright, unlitTop).r + 0.1f);	// Green, as its albedo
	// Lit: the bright sun makes its top much brighter.
	INFO("lit top ", color(dim, litTop).g, " / ", color(bright, litTop).g);
	CHECK(color(bright, litTop).g > color(dim, litTop).g + 0.1f);
	CHECK(RenderDevice::GetValidationErrorCount() == 0);
}

TEST_CASE("[gpu] A pixelated material keeps each texture pixel sharp; a smooth one blends them")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();

	// A 2x2 palette (red, green / blue, white) as the glow of a black floor, so lighting can't color it.
	const uint8_t pixels[] = { 255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 255, 255 };
	const Ref<Texture2D> palette = Texture2D::CreateFromRGBA8(2, 2, pixels, TextureColorSpace::Linear, "Palette");
	REQUIRE(palette);

	auto render = [&](TextureFilter filter)
	{
		Ref<Material> material = CreateRef<Material>("Palette");
		material->EditProperties().AlbedoColor = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
		material->EditProperties().EmissiveColor = glm::vec3(1.0f);
		material->EditProperties().Filter = filter;
		material->SetEmissiveMap(palette);

		SceneRenderer renderer;
		renderer.SetViewportSize(320, 320);
		SceneRendererSettings& settings = renderer.GetSettings();
		settings.BloomEnabled = false;
		settings.SSAOEnabled = false;
		settings.FXAAEnabled = false;
		settings.Vignette = 0.0f;
		for (int frame = 0; frame < 2; frame++)
		{
			// Straight down at a 2 m floor that fills the view.
			RenderCamera camera;
			camera.Position = glm::vec3(0.0f, 5.0f, 0.0f);
			camera.View = glm::lookAt(camera.Position, glm::vec3(0.0f), glm::vec3(0.0f, 0.0f, -1.0f));
			camera.NearClip = 0.1f;
			camera.FarClip = 20.0f;
			camera.Projection = Math::OrthographicProjection(-1.0f, 1.0f, -1.0f, 1.0f, camera.NearClip, camera.FarClip);
			renderer.BeginScene(camera);
			renderer.SubmitMesh(Renderer::GetPrimitiveMesh(PrimitiveMesh::Plane), glm::scale(glm::mat4(1.0f), glm::vec3(2.0f)), 1, material);
			renderer.EndScene();
		}
		return Renderer::ReadbackTexture(renderer.GetFinalImage());
	};

	const Image pixelated = render(TextureFilter::Nearest);
	const Image smooth = render(TextureFilter::Linear);
	REQUIRE(pixelated.IsValid());
	REQUIRE(smooth.IsValid());
	pixelated.SavePNG(BellowsTests::GetTestOutputDirectory() / "SceneRenderer_Pixelated.png");
	smooth.SavePNG(BellowsTests::GetTestOutputDirectory() / "SceneRenderer_Smooth.png");

	// Pixelated: a spot just beside the middle is the same color as its cell's middle.
	const glm::vec4 cellMiddle = pixelated.GetAverageColor(70, 70, 20, 20);
	const glm::vec4 nearEdge = pixelated.GetAverageColor(150, 70, 6, 20);
	INFO("pixelated: middle ", cellMiddle.r, " ", cellMiddle.g, " ", cellMiddle.b, ", by the edge ", nearEdge.r, " ", nearEdge.g, " ", nearEdge.b);
	CHECK(glm::length(glm::vec3(cellMiddle) - glm::vec3(nearEdge)) < 0.02f);
	CHECK(glm::length(glm::vec3(cellMiddle)) > 0.3f);
	// Across the edge, the next cell starts at once.
	CHECK(glm::length(glm::vec3(pixelated.GetAverageColor(164, 70, 6, 20)) - glm::vec3(nearEdge)) > 0.3f);

	// Smooth: the same spot is already blending toward the next cell.
	const glm::vec4 smoothEdge = smooth.GetAverageColor(150, 70, 6, 20);
	INFO("smooth by the edge ", smoothEdge.r, " ", smoothEdge.g, " ", smoothEdge.b);
	CHECK(glm::length(glm::vec3(smooth.GetAverageColor(70, 70, 20, 20)) - glm::vec3(smoothEdge)) > 0.05f);
	CHECK(RenderDevice::GetValidationErrorCount() == 0);
}

TEST_CASE("[gpu] Directional light casts shadows onto the ground")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();

	// Top-down camera; the sun comes from +X so the cube's shadow falls towards -X.
	auto render = [](bool shadows)
	{
		SceneRenderer renderer;
		renderer.SetViewportSize(256, 256);
		renderer.GetSettings().ShadowsEnabled = shadows;
		renderer.GetSettings().SSAOEnabled = false;
		renderer.GetSettings().Vignette = 0.0f;
		for (int frame = 0; frame < 2; frame++)
		{
			renderer.BeginScene(MakeCamera(glm::vec3(0.0f, 12.0f, 0.01f), glm::vec3(0.0f), 1.0f));
			renderer.SetEnvironment(EnvironmentSettings {});
			DirectionalLightData sun;
			sun.Direction = glm::normalize(glm::vec3(-1.0f, -1.0f, 0.0f));
			sun.Intensity = 3.0f;
			renderer.SubmitDirectionalLight(sun);
			renderer.SubmitMesh(Renderer::GetPrimitiveMesh(PrimitiveMesh::Cube), glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.5f, 0.0f)), 1);
			renderer.SubmitMesh(Renderer::GetPrimitiveMesh(PrimitiveMesh::Plane), glm::scale(glm::mat4(1.0f), glm::vec3(10.0f)), 2);
			renderer.EndScene();
		}
		return Renderer::ReadbackTexture(renderer.GetFinalImage());
	};

	const Image lit = render(false);
	const Image shadowed = render(true);
	REQUIRE(lit.IsValid());
	REQUIRE(shadowed.IsValid());
	shadowed.SavePNG(BellowsTests::GetTestOutputDirectory() / "SceneRenderer_Shadow.png");

	const RenderCamera camera = MakeCamera(glm::vec3(0.0f, 12.0f, 0.01f), glm::vec3(0.0f), 1.0f);
	auto groundBrightness = [&camera](const Image& image, float worldX)
	{
		glm::vec2 screen(0.0f);
		REQUIRE(Math::WorldToScreenPoint(glm::vec3(worldX, 0.0f, 0.0f), camera.Projection * camera.View, glm::vec2(256.0f), screen));
		return image.GetAverageColor(static_cast<uint32_t>(screen.x) - 4, static_cast<uint32_t>(screen.y) - 4, 8, 8).g;
	};

	// World x = -1 on the ground lies in the cube's shadow; x = +2.5 is in full sunlight.
	const float litValue = groundBrightness(lit, -1.0f);
	const float shadowValue = groundBrightness(shadowed, -1.0f);
	INFO("unshadowed " << litValue << ", shadowed " << shadowValue);
	CHECK(shadowValue < litValue * 0.7f);
	CHECK(groundBrightness(shadowed, 2.5f) == doctest::Approx(groundBrightness(lit, 2.5f)).epsilon(0.05));
	CHECK(RenderDevice::GetValidationErrorCount() == 0);
}

TEST_CASE("[gpu] MageCap Foundry's starter house renders cleanly: textures, glass and glow")
{
	// The Forge export copied into BellowsTests/Data (see ModelImportTests.cpp). This checks the frame is
	// clean under validation and fills the view; SceneRenderer_FoundryHouse.png is for a person to look at.
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();
	const Ref<Mesh> house = MeshImporter::ImportGLTF(BellowsTests::GetSourceDirectory() / "BellowsTests" / "Data" / "FoundryStarterHouse.glb");
	REQUIRE(house);

	auto render = [&](bool withHouse, SceneRenderer& renderer)
	{
		renderer.SetViewportSize(480, 270);
		for (int frame = 0; frame < 2; frame++)
		{
			renderer.BeginScene(MakeCamera(glm::vec3(-1.0f, 7.0f, -8.0f), glm::vec3(0.5f, 0.3f, 0.5f), 480.0f / 270.0f));	// From behind, where the floor is
			DirectionalLightData sun;
			sun.Direction = glm::normalize(glm::vec3(-0.4f, -1.0f, -0.6f));
			sun.Intensity = 3.0f;
			renderer.SubmitDirectionalLight(sun);
			if (withHouse)
				renderer.SubmitMesh(house, glm::mat4(1.0f), 5);
			// The ground sits just under the house, whose floor is at height 0.
			renderer.SubmitMesh(Renderer::GetPrimitiveMesh(PrimitiveMesh::Plane),
				glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, -0.02f, 0.0f)) * glm::scale(glm::mat4(1.0f), glm::vec3(20.0f)), 6);
			renderer.EndScene();
		}
		return Renderer::ReadbackTexture(renderer.GetFinalImage());
	};
	SceneRenderer houseRenderer, emptyRenderer;
	const Image image = render(true, houseRenderer);
	const Image empty = render(false, emptyRenderer);
	REQUIRE(image.IsValid());
	REQUIRE(empty.IsValid());
	image.SavePNG(BellowsTests::GetTestOutputDirectory() / "SceneRenderer_FoundryHouse.png");

	// The house (and its shadows) changes a good part of the view, from the shapes to the walls.
	int changed = 0;
	uint32_t left = image.Width, right = 0;
	for (uint32_t y = 0; y < image.Height; y++)
	{
		for (uint32_t x = 0; x < image.Width; x++)
		{
			if (glm::length(image.GetPixelNormalized(x, y) - empty.GetPixelNormalized(x, y)) < 0.05f)
				continue;
			changed++;
			left = std::min(left, x);
			right = std::max(right, x);
		}
	}
	INFO("changed pixels ", changed, ", from x ", left, " to ", right);
	CHECK(changed > 12000);		// Of 129,600
	CHECK(right - left > 240);
	CHECK(houseRenderer.ReadEntityID(240, 135) == 5u);
	CHECK(RenderDevice::GetValidationErrorCount() == 0);
}

TEST_CASE("[gpu] Contact shadows darken the ground where a small thing meets it, which the shadow map misses")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();

	// An 8 cm cube on the ground, the sun from +X at 45 degrees, and one coarse cascade (16 cm texels)
	// that can't show its shadow: it falls toward -X, out to about x = -0.12.
	const RenderCamera camera = MakeCamera(glm::vec3(0.0f, 0.9f, 0.9f), glm::vec3(0.0f), 1.0f);
	auto render = [&camera](bool contact)
	{
		SceneRenderer renderer;
		renderer.SetViewportSize(256, 256);
		SceneRendererSettings& settings = renderer.GetSettings();
		settings.SSAOEnabled = false;
		settings.FXAAEnabled = false;
		settings.Vignette = 0.0f;
		settings.ShadowMapSize = 1024;
		settings.CascadeCount = 1;
		settings.ContactShadowsEnabled = contact;
		for (int frame = 0; frame < 2; frame++)
		{
			renderer.BeginScene(camera);
			renderer.SetEnvironment(EnvironmentSettings {});
			DirectionalLightData sun;
			sun.Direction = glm::normalize(glm::vec3(-1.0f, -1.0f, 0.0f));
			sun.Intensity = 3.0f;
			renderer.SubmitDirectionalLight(sun);
			renderer.SubmitMesh(Renderer::GetPrimitiveMesh(PrimitiveMesh::Cube),
				glm::scale(glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.04f, 0.0f)), glm::vec3(0.08f)), 1);
			renderer.SubmitMesh(Renderer::GetPrimitiveMesh(PrimitiveMesh::Plane), glm::scale(glm::mat4(1.0f), glm::vec3(10.0f)), 2);
			renderer.EndScene();
		}
		return Renderer::ReadbackTexture(renderer.GetFinalImage());
	};

	const Image without = render(false);
	const Image with = render(true);
	REQUIRE(without.IsValid());
	REQUIRE(with.IsValid());
	without.SavePNG(BellowsTests::GetTestOutputDirectory() / "ContactShadows_Off.png");
	with.SavePNG(BellowsTests::GetTestOutputDirectory() / "ContactShadows_On.png");

	auto ground = [&camera](const Image& image, float worldX)
	{
		glm::vec2 screen(0.0f);
		REQUIRE(Math::WorldToScreenPoint(glm::vec3(worldX, 0.0f, 0.0f), camera.Projection * camera.View, glm::vec2(256.0f), screen));
		return image.GetAverageColor(static_cast<uint32_t>(screen.x) - 2, static_cast<uint32_t>(screen.y) - 2, 4, 4).g;
	};
	// Beside the cube on the shadow side: lit without contact shadows, dark with them.
	const float off = ground(without, -0.07f);
	const float on = ground(with, -0.07f);
	INFO("off " << off << ", on " << on);
	CHECK(on < off * 0.75f);
	// On the sunny side and far away, the same.
	CHECK(ground(with, 0.1f) == doctest::Approx(ground(without, 0.1f)).epsilon(0.03));
	CHECK(ground(with, -0.4f) == doctest::Approx(ground(without, -0.4f)).epsilon(0.03));
	// They only ever take light away.
	uint32_t brighter = 0;
	for (uint32_t y = 0; y < 256; y++)
		for (uint32_t x = 0; x < 256; x++)
			brighter += with.GetPixel(x, y).g > without.GetPixel(x, y).g + 2 ? 1 : 0;
	CHECK(brighter == 0);
	CHECK(RenderDevice::GetValidationErrorCount() == 0);
}

TEST_CASE("[gpu] Fog hides far things more than near ones, lies low when it thins with height, and covers the sky")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();

	// Level, at 2 m: a near cube 4 m away, and far ones 60 m away at the camera's height and below the fog.
	const RenderCamera camera = MakeCamera(glm::vec3(0.0f, 2.0f, 0.0f), glm::vec3(0.0f, 2.0f, -10.0f), 1.0f);
	const glm::vec3 nearCube(-1.2f, 2.0f, -4.0f), farHigh(8.0f, 2.0f, -60.0f), farLow(-8.0f, -6.0f, -60.0f);
	auto render = [&camera, &nearCube, &farHigh, &farLow](auto setFog)
	{
		SceneRenderer renderer;
		renderer.SetViewportSize(256, 256);
		SceneRendererSettings& settings = renderer.GetSettings();
		settings.SSAOEnabled = false;
		settings.Vignette = 0.0f;
		settings.FogColor = glm::vec3(1.0f, 0.0f, 0.0f);
		setFog(settings);
		renderer.BeginScene(camera);
		renderer.SetEnvironment(EnvironmentSettings {});
		DirectionalLightData sun;
		sun.Direction = glm::normalize(glm::vec3(-0.3f, -1.0f, -0.4f));
		sun.Intensity = 3.0f;
		renderer.SubmitDirectionalLight(sun);
		const Ref<Mesh> cube = Renderer::GetPrimitiveMesh(PrimitiveMesh::Cube);
		renderer.SubmitMesh(cube, glm::translate(glm::mat4(1.0f), nearCube), 1);
		renderer.SubmitMesh(cube, glm::scale(glm::translate(glm::mat4(1.0f), farHigh), glm::vec3(6.0f)), 2);
		renderer.SubmitMesh(cube, glm::scale(glm::translate(glm::mat4(1.0f), farLow), glm::vec3(6.0f)), 3);
		renderer.EndScene();
		return Renderer::ReadbackTexture(renderer.GetFinalImage());
	};
	auto at = [&camera](const Image& image, const glm::vec3& world)
	{
		glm::vec2 screen(0.0f);
		REQUIRE(Math::WorldToScreenPoint(world, camera.Projection * camera.View, glm::vec2(256.0f), screen));
		REQUIRE(screen.x >= 2.0f);
		REQUIRE(screen.y >= 2.0f);
		REQUIRE(screen.x <= 252.0f);
		REQUIRE(screen.y <= 252.0f);
		return image.GetAverageColor(static_cast<uint32_t>(screen.x) - 2, static_cast<uint32_t>(screen.y) - 2, 4, 4);
	};
	auto redness = [](const glm::vec4& color) { return color.r - 0.5f * (color.g + color.b); };
	// Up and to the right, clear of the cubes (Fog_Off.png).
	const glm::vec3 sky = camera.Position + glm::vec3(5.0f, 6.0f, -22.0f);

	const Image off = render([](SceneRendererSettings&) {});
	// Thick everywhere: 60 m is 95% hidden, 4 m 18%.
	const Image even = render([](SceneRendererSettings& s) { s.FogEnabled = true; s.FogDensity = 0.05f; });
	// Thick below 0 m, thinning fast above it: little fog at the camera's height.
	const Image low = render([](SceneRendererSettings& s) { s.FogEnabled = true; s.FogDensity = 0.3f; s.FogHeightFalloff = 2.0f; });
	const Image clearSky = render([](SceneRendererSettings& s) { s.FogEnabled = true; s.FogDensity = 0.05f; s.FogSky = 0.0f; });
	off.SavePNG(BellowsTests::GetTestOutputDirectory() / "Fog_Off.png");
	even.SavePNG(BellowsTests::GetTestOutputDirectory() / "Fog_Even.png");
	low.SavePNG(BellowsTests::GetTestOutputDirectory() / "Fog_Low.png");

	// Without fog, nothing is red.
	CHECK(std::abs(redness(at(off, nearCube))) < 0.05f);
	CHECK(std::abs(redness(at(off, farHigh))) < 0.05f);

	// Even fog: the far cube is nearly the fog's red, the near one only a little.
	INFO("near " << redness(at(even, nearCube)) << ", far " << redness(at(even, farHigh)));
	CHECK(redness(at(even, farHigh)) > 0.6f);
	CHECK(redness(at(even, nearCube)) > 0.02f);
	CHECK(redness(at(even, nearCube)) < 0.35f);
	// The sky is covered, unless Sky is 0.
	CHECK(redness(at(even, sky)) > 0.6f);
	CHECK(at(clearSky, sky).r == doctest::Approx(at(off, sky).r).epsilon(0.02));

	// Low fog: the far cube down in it is hidden far more than the one at the camera's height.
	INFO("low fog: high " << redness(at(low, farHigh)) << ", low " << redness(at(low, farLow)));
	CHECK(redness(at(low, farLow)) > 0.6f);
	CHECK(redness(at(low, farHigh)) < 0.4f);
	CHECK(redness(at(low, farLow)) > redness(at(low, farHigh)) + 0.3f);
	CHECK(RenderDevice::GetValidationErrorCount() == 0);
}

TEST_CASE("[gpu] Screen-space reflections show a red cube in a mirror floor, and leave rough floors and the sky alone")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();

	Ref<Environment> environment = Environment::CreateProcedural(ProceduralSkySettings {}, EnvironmentQuality { 64, 16, 32, 32 });
	REQUIRE(environment);
	Ref<Material> red = CreateRef<Material>("Red");
	red->EditProperties().AlbedoColor = glm::vec4(0.9f, 0.05f, 0.05f, 1.0f);
	red->EditProperties().Roughness = 0.6f;

	const RenderCamera camera = MakeCamera(glm::vec3(0.0f, 1.5f, 5.0f), glm::vec3(0.0f, 0.3f, 0.0f), 1.0f);
	auto render = [&](bool reflections, float floorRoughness, const char* name)
	{
		SceneRenderer renderer;
		renderer.SetViewportSize(256, 256);
		SceneRendererSettings& settings = renderer.GetSettings();
		settings.SSAOEnabled = false;
		settings.Vignette = 0.0f;
		settings.BloomIntensity = 0.0f;
		settings.SSREnabled = reflections;
		Ref<Material> floor = CreateRef<Material>("Floor");
		floor->EditProperties().AlbedoColor = glm::vec4(0.95f, 0.95f, 0.95f, 1.0f);
		floor->EditProperties().Metallic = 1.0f;
		floor->EditProperties().Roughness = floorRoughness;
		renderer.BeginScene(camera);
		EnvironmentSettings environmentSettings;
		environmentSettings.EnvironmentMap = environment;
		renderer.SetEnvironment(environmentSettings);
		DirectionalLightData sun;
		sun.Direction = glm::normalize(glm::vec3(-0.4f, -1.0f, -0.3f));
		sun.Intensity = 3.0f;
		sun.CastShadows = false;
		renderer.SubmitDirectionalLight(sun);
		renderer.SubmitMesh(Renderer::GetPrimitiveMesh(PrimitiveMesh::Cube), glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.5f, 0.0f)), 1, red);
		renderer.SubmitMesh(Renderer::GetPrimitiveMesh(PrimitiveMesh::Plane), glm::scale(glm::mat4(1.0f), glm::vec3(10.0f)), 2, floor);
		renderer.EndScene();
		Image image = Renderer::ReadbackTexture(renderer.GetFinalImage());
		image.SavePNG(BellowsTests::GetTestOutputDirectory() / name);
		return image;
	};
	auto at = [&camera](const Image& image, const glm::vec3& world)
	{
		glm::vec2 screen(0.0f);
		REQUIRE(Math::WorldToScreenPoint(world, camera.Projection * camera.View, glm::vec2(256.0f), screen));
		REQUIRE(screen.x >= 2.0f);
		REQUIRE(screen.y >= 2.0f);
		REQUIRE(screen.x <= 252.0f);
		REQUIRE(screen.y <= 252.0f);
		return image.GetAverageColor(static_cast<uint32_t>(screen.x) - 2, static_cast<uint32_t>(screen.y) - 2, 4, 4);
	};
	auto redness = [](const glm::vec4& color) { return color.r - 0.5f * (color.g + color.b); };

	const Image mirrorOff = render(false, 0.02f, "SSR_MirrorOff.png");
	const Image mirrorOn = render(true, 0.02f, "SSR_MirrorOn.png");
	const Image roughOff = render(false, 0.8f, "SSR_RoughOff.png");
	const Image roughOn = render(true, 0.8f, "SSR_RoughOn.png");

	// The floor in front of the cube mirrors the cube's front face (the camera reflected in the floor,
	// through the face's middle, crosses the floor here).
	const glm::vec3 inMirror(0.0f, 0.0f, 1.62f);
	// Off to the side, the floor mirrors only the sky.
	const glm::vec3 skyInMirror(1.1f, 0.0f, 1.62f);
	INFO("mirror: off " << redness(at(mirrorOff, inMirror)) << ", on " << redness(at(mirrorOn, inMirror)));
	CHECK(redness(at(mirrorOff, inMirror)) < 0.05f);
	CHECK(redness(at(mirrorOn, inMirror)) > 0.25f);
	const glm::vec4 sideOff = at(mirrorOff, skyInMirror), sideOn = at(mirrorOn, skyInMirror);
	CHECK(sideOn.r == doctest::Approx(sideOff.r).epsilon(0.03));
	CHECK(sideOn.b == doctest::Approx(sideOff.b).epsilon(0.03));
	// The cube itself is the same.
	CHECK(redness(at(mirrorOn, glm::vec3(0.0f, 0.5f, 0.5f))) == doctest::Approx(redness(at(mirrorOff, glm::vec3(0.0f, 0.5f, 0.5f)))).epsilon(0.02));

	// A floor rougher than Max Roughness keeps the sky's reflection: the pictures match.
	uint32_t changed = 0;
	for (uint32_t y = 0; y < 256; y++)
		for (uint32_t x = 0; x < 256; x++)
		{
			const glm::ivec4 a(roughOff.GetPixel(x, y)), b(roughOn.GetPixel(x, y));
			changed += std::abs(a.r - b.r) + std::abs(a.g - b.g) + std::abs(a.b - b.b) > 3 ? 1u : 0u;
		}
	CHECK(changed == 0);
	CHECK(RenderDevice::GetValidationErrorCount() == 0);
}

namespace {

	// A tilted white box over a dark floor and the plain sky, from 'camera', at 'size' pixels square;
	// with TAA, after 'frames' frames. 'boxAt' places the box each frame (frame number in).
	Image RenderTemporalScene(const RenderCamera& camera, uint32_t size, bool taa, int frames, const std::function<glm::vec3(int)>& boxAt)
	{
		SceneRenderer renderer;
		renderer.SetViewportSize(size, size);
		SceneRendererSettings& settings = renderer.GetSettings();
		settings.SSAOEnabled = false;
		settings.FXAAEnabled = false;
		settings.Vignette = 0.0f;
		settings.BloomIntensity = 0.0f;
		settings.TAAEnabled = taa;
		for (int frame = 0; frame < frames; frame++)
		{
			renderer.BeginScene(camera);
			renderer.SetEnvironment(EnvironmentSettings {});
			DirectionalLightData sun;
			sun.Direction = glm::normalize(glm::vec3(-0.4f, -1.0f, -0.3f));
			sun.Intensity = 3.0f;
			sun.CastShadows = false;
			renderer.SubmitDirectionalLight(sun);
			const glm::mat4 box = glm::rotate(glm::translate(glm::mat4(1.0f), boxAt(frame)), glm::radians(27.0f), glm::vec3(0.2f, 1.0f, 0.4f));
			renderer.SubmitMesh(Renderer::GetPrimitiveMesh(PrimitiveMesh::Cube), box, 1);
			renderer.EndScene();
		}
		return Renderer::ReadbackTexture(renderer.GetFinalImage());
	}

	// How far 'image' is from 'reference' (0 to 255 per channel, averaged over the three): the most at
	// any pixel, and how many pixels are off by more than 8.
	struct PictureDifference
	{
		float Most = 0.0f;
		uint32_t Off = 0;
	};
	PictureDifference ComparePictures(const Image& image, const Image& reference, uint32_t size)
	{
		PictureDifference difference;
		for (uint32_t y = 0; y < size; y++)
			for (uint32_t x = 0; x < size; x++)
			{
				const glm::vec4 a(image.GetPixel(x, y)), b(reference.GetPixel(x, y));
				const float d = (std::abs(a.r - b.r) + std::abs(a.g - b.g) + std::abs(a.b - b.b)) / 3.0f;
				difference.Most = std::max(difference.Most, d);
				difference.Off += d > 8.0f ? 1u : 0u;
			}
		return difference;
	}

}

TEST_CASE("[gpu] TAA smooths a still edge toward the supersampled picture, and a moving box leaves no ghost")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();
	constexpr uint32_t c_TemporalSize = 128;
	const RenderCamera camera = MakeCamera(glm::vec3(0.0f, 1.0f, 4.0f), glm::vec3(0.0f, 0.3f, 0.0f), 1.0f);
	const auto still = [](int) { return glm::vec3(0.0f, 0.3f, 0.0f); };

	// Still: 32 frames (four turns of the eight shifts) come much closer to a 4x4 supersampled picture
	// than one unsmoothed frame does: no pixel far off, and far fewer a little off.
	const Image reference = RenderTemporalScene(camera, c_TemporalSize * 4, false, 1, still).Resized(c_TemporalSize, c_TemporalSize);
	const Image plain = RenderTemporalScene(camera, c_TemporalSize, false, 1, still);
	const Image smoothed = RenderTemporalScene(camera, c_TemporalSize, true, 32, still);
	reference.SavePNG(BellowsTests::GetTestOutputDirectory() / "TAA_Reference.png");
	plain.SavePNG(BellowsTests::GetTestOutputDirectory() / "TAA_Off.png");
	smoothed.SavePNG(BellowsTests::GetTestOutputDirectory() / "TAA_Still.png");
	const PictureDifference plainError = ComparePictures(plain, reference, c_TemporalSize);
	const PictureDifference smoothedError = ComparePictures(smoothed, reference, c_TemporalSize);
	INFO("from the supersampled picture: no AA most " << plainError.Most << ", " << plainError.Off << " off; TAA most "
		<< smoothedError.Most << ", " << smoothedError.Off << " off");
	CHECK(smoothedError.Most < plainError.Most * 0.4f);
	CHECK(smoothedError.Off * 2 < plainError.Off);

	// Moving: the box slides 1.6 m left over 24 frames; at the end, TAA's picture is close to a still
	// picture of the box where it stopped, so no copy of it trails behind.
	const auto sliding = [](int frame) { return glm::vec3(0.8f - 1.6f * static_cast<float>(frame) / 23.0f, 0.3f, 0.0f); };
	const Image moved = RenderTemporalScene(camera, c_TemporalSize, true, 24, sliding);
	const Image stopped = RenderTemporalScene(camera, c_TemporalSize * 4, false, 1, [&](int) { return sliding(23); }).Resized(c_TemporalSize, c_TemporalSize);
	moved.SavePNG(BellowsTests::GetTestOutputDirectory() / "TAA_Moving.png");
	// Where the box was before (its right side, on the floor and sky), nothing of it is left.
	uint32_t ghostPixels = 0;
	for (uint32_t y = 0; y < c_TemporalSize; y++)
		for (uint32_t x = c_TemporalSize / 2 + 8; x < c_TemporalSize; x++)
		{
			const glm::vec4 a(moved.GetPixel(x, y)), b(stopped.GetPixel(x, y));
			ghostPixels += std::abs(a.r - b.r) + std::abs(a.g - b.g) + std::abs(a.b - b.b) > 3.0f * 24.0f ? 1u : 0u;
		}
	CHECK(ghostPixels == 0);
	// And it's where it stopped, not behind or ahead: the box's middle (where the picture differs from
	// the empty sky) is within this frame's sub-pixel shift (up to half a pixel each way) of the stopped
	// box's. Its edges show that shift while it moves, as every TAA's do, so they aren't compared pixel
	// by pixel.
	const Image sky = RenderTemporalScene(camera, c_TemporalSize, false, 1, [](int) { return glm::vec3(0.0f, -100.0f, 0.0f); });
	const auto middle = [&sky](const Image& image)
	{
		glm::dvec2 sum(0.0);
		double weight = 0.0;
		for (uint32_t y = 0; y < c_TemporalSize; y++)
			for (uint32_t x = 0; x < c_TemporalSize; x++)
			{
				const glm::vec4 a(image.GetPixel(x, y)), b(sky.GetPixel(x, y));
				// Only clearly the box: the sky's own small differences between pictures would pull the
				// middle toward the picture's.
				const double d = std::abs(a.r - b.r) + std::abs(a.g - b.g) + std::abs(a.b - b.b);
				const double w = d > 30.0 ? d : 0.0;
				sum += glm::dvec2(x, y) * w;
				weight += w;
			}
		return glm::vec2(sum / std::max(weight, 1.0));
	};
	const glm::vec2 movedMiddle = middle(moved), stoppedMiddle = middle(stopped);
	INFO("moving: ghost pixels " << ghostPixels << ", middle " << movedMiddle.x << ", " << movedMiddle.y << " against " << stoppedMiddle.x << ", " << stoppedMiddle.y);
	CHECK(glm::length(movedMiddle - stoppedMiddle) < 0.75f);
	CHECK(RenderDevice::GetValidationErrorCount() == 0);
}
