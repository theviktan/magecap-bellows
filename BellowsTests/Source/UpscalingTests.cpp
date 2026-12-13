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

using namespace Bellows;

namespace {

	constexpr uint32_t c_Size = 128;

	struct Look
	{
		float Scale = 1.0f;
		bool TAA = false;
		float Sharpness = 0.0f;
		int Frames = 1;
		uint32_t Size = c_Size;
		// The white box sits at 'BoxFrom' for the first 'MoveAfter' frames, then at 'BoxAt'.
		glm::vec3 BoxAt = glm::vec3(0.0f, 0.3f, 0.0f);
		glm::vec3 BoxFrom = glm::vec3(0.0f, 0.3f, 0.0f);
		int MoveAfter = 0;
	};

	// A tilted white box with a striped red one behind it, over a dark floor, under the sun.
	Image Render(const Look& look, const std::string& name, uint32_t* pickedBox = nullptr)
	{
		SceneRenderer renderer;
		renderer.SetViewportSize(look.Size, look.Size);
		SceneRendererSettings& settings = renderer.GetSettings();
		settings.SSAOEnabled = false;
		settings.FXAAEnabled = false;
		settings.Vignette = 0.0f;
		settings.BloomIntensity = 0.0f;
		settings.TAAEnabled = look.TAA;
		settings.RenderScale = look.Scale;
		settings.Sharpness = look.Sharpness;

		Ref<Material> red = CreateRef<Material>("Red");
		red->EditProperties().AlbedoColor = glm::vec4(0.9f, 0.1f, 0.1f, 1.0f);
		RenderCamera camera;
		camera.Position = glm::vec3(0.0f, 1.0f, 4.0f);
		camera.View = glm::lookAt(camera.Position, glm::vec3(0.0f, 0.3f, 0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
		camera.Projection = Math::PerspectiveProjection(glm::radians(50.0f), 1.0f, 0.1f, 100.0f);
		for (int frame = 0; frame < look.Frames; frame++)
		{
			renderer.BeginScene(camera);
			renderer.SetEnvironment(EnvironmentSettings {});
			DirectionalLightData sun;
			sun.Direction = glm::normalize(glm::vec3(-0.4f, -1.0f, -0.3f));
			sun.Intensity = 3.0f;
			sun.CastShadows = false;
			renderer.SubmitDirectionalLight(sun);
			renderer.SubmitMesh(Renderer::GetPrimitiveMesh(PrimitiveMesh::Cube),
				glm::rotate(glm::translate(glm::mat4(1.0f), frame < look.MoveAfter ? look.BoxFrom : look.BoxAt), glm::radians(27.0f), glm::vec3(0.2f, 1.0f, 0.4f)), 7);
			for (int i = 0; i < 6; i++)
				renderer.SubmitMesh(Renderer::GetPrimitiveMesh(PrimitiveMesh::Cube),
					glm::scale(glm::translate(glm::mat4(1.0f), glm::vec3(-1.25f + 0.5f * static_cast<float>(i), 0.6f, -1.5f)), glm::vec3(0.08f, 1.2f, 0.1f)),
					20, red);
			renderer.SubmitMesh(Renderer::GetPrimitiveMesh(PrimitiveMesh::Plane), glm::scale(glm::mat4(1.0f), glm::vec3(10.0f)), 30);
			renderer.EndScene();
		}
		if (pickedBox)
		{
			// The white box's middle, in the view's pixels.
			glm::vec2 screen(0.0f);
			REQUIRE(Math::WorldToScreenPoint(look.BoxAt, camera.Projection * camera.View, glm::vec2(static_cast<float>(look.Size)), screen));
			*pickedBox = renderer.ReadEntityID(static_cast<uint32_t>(screen.x), static_cast<uint32_t>(screen.y));
		}
		Image image = Renderer::ReadbackTexture(renderer.GetFinalImage());
		image.SavePNG(BellowsTests::GetTestOutputDirectory() / name);
		return image;
	}

	// How far 'image' is from 'reference' on average (0 to 255, the three channels' mean).
	float MeanDifference(const Image& image, const Image& reference)
	{
		REQUIRE(image.Width == reference.Width);
		REQUIRE(image.Height == reference.Height);
		double sum = 0.0;
		for (uint32_t y = 0; y < image.Height; y++)
			for (uint32_t x = 0; x < image.Width; x++)
			{
				const glm::vec4 a(image.GetPixel(x, y)), b(reference.GetPixel(x, y));
				sum += (std::abs(a.r - b.r) + std::abs(a.g - b.g) + std::abs(a.b - b.b)) / 3.0;
			}
		return static_cast<float>(sum / (static_cast<double>(image.Width) * image.Height));
	}

	// The mean brightness step across the edges (the neighboring pixels 'edges' differs by more than 6 at):
	// higher is crisper.
	float Crispness(const Image& image, const Image& edges)
	{
		const auto step = [](const Image& from, uint32_t x, uint32_t y)
		{
			return std::abs(static_cast<float>(from.GetPixel(x, y).g) - static_cast<float>(from.GetPixel(x - 1, y).g));
		};
		double sum = 0.0;
		uint32_t count = 0;
		for (uint32_t y = 0; y < image.Height; y++)
			for (uint32_t x = 1; x < image.Width; x++)
				if (step(edges, x, y) > 6.0f)
				{
					sum += step(image, x, y);
					count++;
				}
		REQUIRE(count > 0);
		return static_cast<float>(sum / count);
	}

}

TEST_CASE("[gpu] Upscaling draws the scene smaller and brings it to the view's size; TAA rebuilds its detail")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();

	// The view's own picture, supersampled four times each way, as the goal.
	Look supersampled;
	supersampled.Size = c_Size * 4;
	const Image reference = Render(supersampled, "Upscale_Reference.png").Resized(c_Size, c_Size);

	uint32_t nativePick = 0, halfPick = 0;
	Look native;
	const Image nativeImage = Render(native, "Upscale_Native.png", &nativePick);
	Look half;
	half.Scale = 0.5f;
	const Image halfImage = Render(half, "Upscale_Half.png", &halfPick);
	REQUIRE(halfImage.Width == c_Size);
	REQUIRE(halfImage.Height == c_Size);
	// Picking still finds the box, in the view's pixels.
	CHECK(nativePick == 7u);
	CHECK(halfPick == 7u);

	Look temporal;
	temporal.Scale = 0.5f;
	temporal.TAA = true;
	temporal.Frames = 48;
	const Image rebuilt = Render(temporal, "Upscale_HalfTAA.png");

	const float nativeOff = MeanDifference(nativeImage, reference);
	const float halfOff = MeanDifference(halfImage, reference);
	const float rebuiltOff = MeanDifference(rebuilt, reference);
	INFO("mean difference from the supersampled picture: native " << nativeOff << ", half size " << halfOff << ", half size with TAA " << rebuiltOff);
	// Half the pixels each way looks a little further off than full size, but close.
	CHECK(halfOff < 12.0f);
	// TAA, over the frames, rebuilds the detail: closer than the half-size picture alone, as close as full size.
	CHECK(rebuiltOff < halfOff * 0.8f);
	CHECK(rebuiltOff < nativeOff * 1.1f);
	CHECK(RenderDevice::GetValidationErrorCount() == 0);
}

TEST_CASE("[gpu] Sharpening crisps an upscaled picture, and the presets' scales all draw")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();

	Look soft;
	soft.Scale = 0.5f;
	Look sharp = soft;
	sharp.Sharpness = 1.0f;
	const Image softImage = Render(soft, "Upscale_Soft.png");
	const float softEdges = Crispness(softImage, softImage);
	const float sharpEdges = Crispness(Render(sharp, "Upscale_Sharp.png"), softImage);
	INFO("crispness: unsharpened " << softEdges << ", sharpened " << sharpEdges);
	// It steepens edges where they bend (it can't steepen an even ramp, and doesn't overshoot), so the
	// gain on a picture brought up from half size is modest but always there.
	CHECK(sharpEdges > softEdges * 1.05f);

	// Sharpness does nothing at full size without TAA.
	Look full;
	Look fullSharp;
	fullSharp.Sharpness = 1.0f;
	CHECK(MeanDifference(Render(full, "Upscale_FullPlain.png"), Render(fullSharp, "Upscale_FullSharp.png")) == 0.0f);

	for (float scale : { 0.667f, 0.58f })
	{
		Look look;
		look.Scale = scale;
		look.TAA = true;
		look.Frames = 4;
		const Image image = Render(look, "Upscale_" + std::to_string(static_cast<int>(scale * 100.0f)) + ".png");
		CHECK(image.Width == c_Size);
	}
	CHECK(RenderDevice::GetValidationErrorCount() == 0);
}

TEST_CASE("[gpu] Upscaling with TAA leaves no trail behind something that moves")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();

	// The box settles on the left for a second's worth of frames, then jumps right; a third of a second
	// later the picture should be the same as one where the box was always on the right.
	Look moved;
	moved.Scale = 0.5f;
	moved.TAA = true;
	moved.BoxFrom = glm::vec3(-0.9f, 0.3f, 0.0f);
	moved.BoxAt = glm::vec3(0.9f, 0.3f, 0.0f);
	moved.MoveAfter = 30;
	moved.Frames = 40;
	Look still = moved;
	still.MoveAfter = 0;
	const Image movedImage = Render(moved, "Upscale_Moved.png");
	const Image stillImage = Render(still, "Upscale_Still.png");

	// A trail is a pale patch where the box used to be; edges that came back into view settle over a few
	// more frames, so single pixels on them may still be a little off. Count the pixels in the left half
	// that are clearly off, and the patch they'd make.
	int clearlyOff = 0;
	for (uint32_t y = 0; y < c_Size; y++)
		for (uint32_t x = 0; x < c_Size / 2; x++)
		{
			const glm::vec4 a(movedImage.GetPixel(x, y)), b(stillImage.GetPixel(x, y));
			if ((std::abs(a.r - b.r) + std::abs(a.g - b.g) + std::abs(a.b - b.b)) / 3.0f > 12.0f)
				clearlyOff++;
		}
	const float meanOff = MeanDifference(movedImage, stillImage);
	INFO("where the box was: " << clearlyOff << " pixels clearly off; whole picture mean " << meanOff);
	CHECK(clearlyOff < 60);
	CHECK(meanOff < 1.0f);
	CHECK(RenderDevice::GetValidationErrorCount() == 0);
}
