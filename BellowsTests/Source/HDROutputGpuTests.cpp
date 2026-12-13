#include <doctest/doctest.h>

#include "TestUtilities.h"

#include "Bellows/Core/Application.h"
#include "Bellows/Math/Math.h"
#include "Bellows/Renderer/Blitter.h"
#include "Bellows/Renderer/HDROutput.h"
#include "Bellows/Renderer/Material.h"
#include "Bellows/Renderer/RenderDevice.h"
#include "Bellows/Renderer/Renderer.h"
#include "Bellows/Renderer/SceneRenderer.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace Bellows;

namespace {

	constexpr uint32_t c_Size = 64;

	float SRGBToLinear(float value)
	{
		return value <= 0.04045f ? value / 12.92f : std::pow((value + 0.055f) / 1.055f, 2.4f);
	}

	struct Frame
	{
		glm::vec4 Middle { 0.0f };		// the glowing floor
		glm::vec4 Corner { 0.0f };		// a white UI rectangle over it
		float Brightest = 0.0f;
	};

	// A floor glowing white at 'glow' fills the view, with no other light, and a white UI rectangle in
	// the top-left corner.
	Frame Render(float glow, Tonemapper tonemapper, const HDR::DisplayOutput& output)
	{
		SceneRenderer renderer;
		renderer.SetViewportSize(c_Size, c_Size);
		renderer.SetDisplayOutput(output);
		SceneRendererSettings& settings = renderer.GetSettings();
		settings.SSAOEnabled = false;
		settings.FXAAEnabled = true;
		settings.BloomEnabled = false;
		settings.Vignette = 0.0f;
		settings.ToneMapper = tonemapper;

		Ref<Material> glowing = CreateRef<Material>("Glow");
		glowing->EditProperties().AlbedoColor = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
		glowing->EditProperties().EmissiveColor = glm::vec3(1.0f);
		glowing->EditProperties().EmissiveIntensity = glow;

		RenderCamera camera;
		camera.Position = glm::vec3(0.0f, 2.0f, 0.0f);
		camera.View = glm::lookAt(camera.Position, glm::vec3(0.0f), glm::vec3(0.0f, 0.0f, -1.0f));
		camera.Projection = Math::PerspectiveProjection(glm::radians(50.0f), 1.0f, 0.1f, 100.0f);
		renderer.BeginScene(camera);
		EnvironmentSettings environment;
		environment.Intensity = 0.0f;
		environment.AmbientColor = glm::vec3(0.0f);
		renderer.SetEnvironment(environment);
		renderer.SubmitMesh(Renderer::GetPrimitiveMesh(PrimitiveMesh::Plane), glm::scale(glm::mat4(1.0f), glm::vec3(10.0f)), 1, glowing);
		UIRectStyle white;
		white.Color = glm::vec4(1.0f);
		renderer.SubmitUIRect(glm::vec2(0.0f), glm::vec2(12.0f), white);
		renderer.EndScene();

		REQUIRE(renderer.GetFinalImage()->getDesc().format == nvrhi::Format::RGBA16_FLOAT);
		const std::vector<glm::vec4> pixels = Renderer::ReadbackTextureFloat(renderer.GetFinalImage());
		REQUIRE(pixels.size() == static_cast<size_t>(c_Size) * c_Size);
		Frame frame;
		frame.Middle = pixels[static_cast<size_t>(c_Size / 2) * c_Size + c_Size / 2];
		frame.Corner = pixels[static_cast<size_t>(4) * c_Size + 4];
		for (const glm::vec4& pixel : pixels)
			frame.Brightest = std::max({ frame.Brightest, pixel.r, pixel.g, pixel.b });
		return frame;
	}

	// The scene brightness that gives this SDR output (linear), by halving: every tonemapper rises.
	float SceneBrightnessFor(uint32_t tonemapper, float output)
	{
		float low = 0.0f, high = 1.0f;
		while (HDR::TonemapGray(tonemapper, high) < output && high < 1e6f)
			high *= 2.0f;
		for (int i = 0; i < 60; i++)
		{
			const float middle = 0.5f * (low + high);
			(HDR::TonemapGray(tonemapper, middle) < output ? low : high) = middle;
		}
		return 0.5f * (low + high);
	}

}

TEST_CASE("[gpu] HDR output: shadows and midtones are the SDR picture, highlights go on to the peak")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();

	HDR::DisplayOutput hdr;
	hdr.HDR = true;
	hdr.PeakNits = 1000.0f;
	hdr.UINits = 200.0f;
	const float peak = hdr.PeakNits / hdr.UINits;

	for (Tonemapper tonemapper : { Tonemapper::ACES, Tonemapper::AgX, Tonemapper::Reinhard })
	{
		const uint32_t mapper = static_cast<uint32_t>(tonemapper);
		const HDR::HighlightCurve curve = HDR::ComputeHighlightCurve(mapper, hdr.PeakNits, hdr.UINits);
		for (float glow : { 0.02f, 0.1f, 0.3f, 1.0f, 2.0f, 6.0f, 40.0f, 1000.0f })
		{
			const Frame sdrFrame = Render(glow, tonemapper, HDR::DisplayOutput {});
			const Frame hdrFrame = Render(glow, tonemapper, hdr);
			const float sdr = SRGBToLinear(sdrFrame.Middle.g);
			const float lit = SRGBToLinear(hdrFrame.Middle.g);
			INFO("tonemapper " << mapper << ", glow " << glow << ": SDR " << sdr << ", HDR " << lit << " (UI white = 1)");

			// SDR never goes past UI white; UI white is 1.0 in both.
			CHECK(sdrFrame.Brightest <= 1.0f + 1e-3f);
			CHECK(sdrFrame.Corner.g == doctest::Approx(1.0f).epsilon(0.01));
			CHECK(hdrFrame.Corner.g == doctest::Approx(1.0f).epsilon(0.01));
			// Nothing past the peak.
			CHECK(SRGBToLinear(hdrFrame.Brightest) <= peak * 1.01f);

			if (sdr < curve.Knee * 0.97f)
			{
				// Below the knee the two pictures are the same, give or take the dither.
				CHECK(std::abs(hdrFrame.Middle.g - sdrFrame.Middle.g) < 2.5f / 255.0f);
			}
			else if (sdr < 0.98f)
			{
				// Above it, the shader lifts the pixel as HDR::ApplyHighlightCurve lifts a gray.
				const float expected = HDR::ApplyHighlightCurve(curve, mapper, SceneBrightnessFor(mapper, sdr));
				CHECK(lit == doctest::Approx(expected).epsilon(0.03));
				CHECK(lit > sdr);
			}
			if (glow >= 1000.0f)
				CHECK(lit == doctest::Approx(peak).epsilon(0.05));
		}
	}
	CHECK(RenderDevice::GetValidationErrorCount() == 0);
}

TEST_CASE("[gpu] HDR output: a lower peak keeps highlights lower")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();

	HDR::DisplayOutput bright { true, 1000.0f, 200.0f };
	HDR::DisplayOutput dim { true, 400.0f, 200.0f };
	const float atBright = SRGBToLinear(Render(20.0f, Tonemapper::ACES, bright).Middle.g);
	const float atDim = SRGBToLinear(Render(20.0f, Tonemapper::ACES, dim).Middle.g);
	INFO("1000-nit peak: " << atBright << ", 400-nit peak: " << atDim);
	CHECK(atBright > atDim * 1.5f);
	CHECK(atDim <= 2.0f * 1.01f);
	CHECK(RenderDevice::GetValidationErrorCount() == 0);
}

TEST_CASE("[gpu] HDR output: the HDR10 pass sends what HDR::EncodeHDR10 says")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();
	nvrhi::IDevice* device = Renderer::GetDevice();

	// A row of frame colors: black, grays, UI white, highlights, colors and a value past the peak.
	const std::vector<glm::vec4> colors = {
		{ 0.0f, 0.0f, 0.0f, 1.0f }, { 0.2f, 0.2f, 0.2f, 1.0f }, { 0.5f, 0.5f, 0.5f, 1.0f }, { 1.0f, 1.0f, 1.0f, 1.0f },
		{ 1.6f, 1.6f, 1.6f, 1.0f }, { 1.0f, 0.0f, 0.0f, 1.0f }, { 0.1f, 0.8f, 0.3f, 1.0f }, { 4.0f, 4.0f, 4.0f, 1.0f },
	};
	const uint32_t width = static_cast<uint32_t>(colors.size());

	nvrhi::TextureDesc sourceDesc;
	sourceDesc.width = width;
	sourceDesc.height = 1;
	sourceDesc.format = nvrhi::Format::RGBA32_FLOAT;
	sourceDesc.isShaderResource = true;
	sourceDesc.initialState = nvrhi::ResourceStates::ShaderResource;
	sourceDesc.keepInitialState = true;
	sourceDesc.debugName = "HDRTestSource";
	nvrhi::TextureHandle source = device->createTexture(sourceDesc);

	// RGBA32F instead of the screen's 10 bits, so the test reads exactly what the shader wrote.
	nvrhi::TextureDesc targetDesc = sourceDesc;
	targetDesc.isRenderTarget = true;
	targetDesc.initialState = nvrhi::ResourceStates::RenderTarget;
	targetDesc.debugName = "HDRTestTarget";
	targetDesc.setClearValue(nvrhi::Color(0.0f));
	nvrhi::TextureHandle target = device->createTexture(targetDesc);
	nvrhi::FramebufferHandle framebuffer = device->createFramebuffer(nvrhi::FramebufferDesc().addColorAttachment(target));

	Blitter blitter;
	const float uiNits = 180.0f, peakNits = 600.0f;
	Renderer::ExecuteImmediate([&](nvrhi::ICommandList* commandList)
	{
		commandList->writeTexture(source, 0, 0, colors.data(), width * sizeof(glm::vec4));
		blitter.EncodeHDR10(commandList, source, framebuffer, uiNits, peakNits);
	}, true);

	const std::vector<glm::vec4> signal = Renderer::ReadbackTextureFloat(target);
	REQUIRE(signal.size() == colors.size());
	for (size_t i = 0; i < colors.size(); i++)
	{
		const glm::vec3 expected = HDR::EncodeHDR10(glm::vec3(colors[i]), uiNits, peakNits);
		INFO("pixel " << i << ": shader " << signal[i].r << ", " << signal[i].g << ", " << signal[i].b
			<< "; expected " << expected.r << ", " << expected.g << ", " << expected.b);
		for (int c = 0; c < 3; c++)
			CHECK(signal[i][c] == doctest::Approx(expected[c]).epsilon(2e-3));
	}
	// UI white reaches the screen at the UI brightness, and the highlight past the peak at the peak.
	CHECK(HDR::DecodePQ(signal[3].g) == doctest::Approx(uiNits).epsilon(0.01));
	CHECK(HDR::DecodePQ(signal[7].g) == doctest::Approx(peakNits).epsilon(0.01));
	CHECK(RenderDevice::GetValidationErrorCount() == 0);
}

TEST_CASE("[gpu] HDR output: with no screen to show it, HDR stays off")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice& device = application.GetRenderDevice();
	REQUIRE(device.IsHeadless());

	device.SetHDR(true);
	CHECK(device.IsHDRRequested());
	CHECK_FALSE(device.IsHDRSupported());
	CHECK_FALSE(device.IsHDR());
	CHECK_FALSE(device.GetDisplayOutput().HDR);
	// The frame goes on being drawn straight into the back buffer.
	CHECK(device.GetCurrentFramebuffer() == device.GetSwapchainFramebuffer());

	device.SetHDRBrightness(20000.0f, 900.0f);
	CHECK(device.GetDisplayOutput().PeakNits == HDR::c_MaxPeakNits);
	CHECK(device.GetDisplayOutput().UINits == HDR::c_MaxUINits);
	device.SetHDR(false);
	device.SetHDRBrightness(HDR::c_DefaultPeakNits, HDR::c_DefaultUINits);
}
