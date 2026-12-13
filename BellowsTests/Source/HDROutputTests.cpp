#include "Bellows/Renderer/HDROutput.h"
#include "Bellows/Renderer/RenderDevice.h"

#include <doctest/doctest.h>
#include <vulkan/vulkan_core.h>

#include <cmath>

using namespace Bellows;

TEST_CASE("HDR output: the PQ curve matches SMPTE ST 2084")
{
	// Reference signals for a few brightnesses (ITU-R BT.2100 tables).
	CHECK(HDR::EncodePQ(0.0f) == doctest::Approx(0.0f).epsilon(1e-4));
	CHECK(HDR::EncodePQ(100.0f) == doctest::Approx(0.5081f).epsilon(1e-3));
	CHECK(HDR::EncodePQ(203.0f) == doctest::Approx(0.5806f).epsilon(1e-3));
	CHECK(HDR::EncodePQ(1000.0f) == doctest::Approx(0.7518f).epsilon(1e-3));
	CHECK(HDR::EncodePQ(10000.0f) == doctest::Approx(1.0f).epsilon(1e-4));
	CHECK(HDR::EncodePQ(20000.0f) == doctest::Approx(1.0f).epsilon(1e-4));

	for (float nits : { 0.05f, 1.0f, 80.0f, 200.0f, 600.0f, 4000.0f })
		CHECK(HDR::DecodePQ(HDR::EncodePQ(nits)) == doctest::Approx(nits).epsilon(1e-3));
}

TEST_CASE("HDR output: Rec. 709 to Rec. 2020 keeps white and grays")
{
	const glm::vec3 white = HDR::Rec709ToRec2020(glm::vec3(1.0f));
	CHECK(white.r == doctest::Approx(1.0f).epsilon(1e-4));
	CHECK(white.g == doctest::Approx(1.0f).epsilon(1e-4));
	CHECK(white.b == doctest::Approx(1.0f).epsilon(1e-4));

	// Pure sRGB red sits inside Rec. 2020, so it needs some of all three of its primaries.
	const glm::vec3 red = HDR::Rec709ToRec2020(glm::vec3(1.0f, 0.0f, 0.0f));
	CHECK(red.r == doctest::Approx(0.6274f).epsilon(1e-3));
	CHECK(red.g > 0.0f);
	CHECK(red.b > 0.0f);
}

TEST_CASE("HDR output: UI white is sent at the UI brightness")
{
	// 1.0 in the frame is UI white; with a UI brightness of 200 nits the screen is told 200 nits.
	const glm::vec3 signal = HDR::EncodeHDR10(glm::vec3(1.0f), 200.0f, 1000.0f);
	CHECK(HDR::DecodePQ(signal.r) == doctest::Approx(200.0f).epsilon(1e-3));
	CHECK(HDR::DecodePQ(signal.g) == doctest::Approx(200.0f).epsilon(1e-3));
	CHECK(HDR::DecodePQ(signal.b) == doctest::Approx(200.0f).epsilon(1e-3));

	// Mid-gray as sRGB (0.5) is about 21.4% of UI white's light.
	const glm::vec3 gray = HDR::EncodeHDR10(glm::vec3(0.5f), 200.0f, 1000.0f);
	CHECK(HDR::DecodePQ(gray.g) == doctest::Approx(200.0f * 0.2140f).epsilon(2e-3));

	// A highlight brighter than the peak is held at the peak.
	const glm::vec3 bright = HDR::EncodeHDR10(glm::vec3(3.0f), 200.0f, 1000.0f);
	CHECK(HDR::DecodePQ(bright.g) == doctest::Approx(1000.0f).epsilon(1e-3));

	// Black stays black, and negative values (which a 16-bit image can hold) are black too.
	const glm::vec3 black = HDR::EncodeHDR10(glm::vec3(-0.2f, 0.0f, 0.0f), 200.0f, 1000.0f);
	CHECK(HDR::DecodePQ(black.r) < 1e-3f);
}

TEST_CASE("HDR output: brightness settings are kept in their ranges")
{
	CHECK(HDR::ClampPeakNits(50.0f) == HDR::c_MinPeakNits);
	CHECK(HDR::ClampPeakNits(50000.0f) == HDR::c_MaxPeakNits);
	CHECK(HDR::ClampPeakNits(NAN) == HDR::c_DefaultPeakNits);
	CHECK(HDR::ClampPeakNits(1500.0f) == 1500.0f);

	CHECK(HDR::ClampUINits(10.0f, 1000.0f) == HDR::c_MinUINits);
	CHECK(HDR::ClampUINits(900.0f, 1000.0f) == HDR::c_MaxUINits);
	CHECK(HDR::ClampUINits(NAN, 1000.0f) == HDR::c_DefaultUINits);
	// UI white is never brighter than the brightest highlight.
	CHECK(HDR::ClampUINits(480.0f, 400.0f) == 400.0f);
}

TEST_CASE("HDR output: highlights keep the tonemapper's look and roll off to the peak")
{
	for (uint32_t tonemapper = 0; tonemapper < 4; tonemapper++)
	{
		for (float peakNits : { 400.0f, 1000.0f, 4000.0f })
		{
			const float uiNits = 200.0f;
			const HDR::HighlightCurve curve = HDR::ComputeHighlightCurve(tonemapper, peakNits, uiNits);
			INFO("tonemapper " << tonemapper << ", peak " << peakNits << " nits");
			CHECK(curve.Peak == doctest::Approx(peakNits / uiNits));
			CHECK(HDR::TonemapGray(tonemapper, curve.KneeInput) == doctest::Approx(curve.Knee).epsilon(1e-3));
			CHECK(curve.Slope > 0.0f);

			// Shadows and midtones are exactly the SDR picture.
			for (float x : { 0.0f, 0.02f, 0.18f, curve.KneeInput * 0.9f })
				CHECK(HDR::ApplyHighlightCurve(curve, tonemapper, x) == HDR::TonemapGray(tonemapper, x));

			// No jump or kink at the knee: just past it, the value and slope carry on.
			const float step = curve.KneeInput * 1e-3f;
			const float before = HDR::ApplyHighlightCurve(curve, tonemapper, curve.KneeInput - step);
			const float after = HDR::ApplyHighlightCurve(curve, tonemapper, curve.KneeInput + step);
			CHECK((after - before) / (2.0f * step) == doctest::Approx(curve.Slope).epsilon(0.02));

			// Always brighter for a brighter scene, never past the peak, and near it for the sun.
			float last = 0.0f;
			for (float x = 0.0f; x < 2000.0f; x = x * 1.25f + 0.01f)
			{
				const float y = HDR::ApplyHighlightCurve(curve, tonemapper, x);
				CHECK(y >= last - 1e-6f);
				CHECK(y <= curve.Peak + 1e-5f);
				last = y;
			}
			CHECK(HDR::ApplyHighlightCurve(curve, tonemapper, 2000.0f) > curve.Peak * 0.95f);
			// Highlights go past UI white, which SDR can't show.
			CHECK(HDR::ApplyHighlightCurve(curve, tonemapper, 8.0f) > 1.0f);
		}
	}
}

TEST_CASE("HDR output: a peak barely above UI white still rolls off smoothly")
{
	const HDR::HighlightCurve curve = HDR::ComputeHighlightCurve(0, 400.0f, 400.0f);
	CHECK(curve.Peak == doctest::Approx(1.0f));
	CHECK(curve.Knee == doctest::Approx(0.6f));
	CHECK(HDR::ApplyHighlightCurve(curve, 0, 1000.0f) <= 1.0f + 1e-5f);
}

TEST_CASE("HDR output: the swapchain takes HDR10 only when it's asked for and offered")
{
	using Formats = std::vector<std::pair<uint32_t, uint32_t>>;
	const auto pair = [](VkFormat format, VkColorSpaceKHR space) { return std::make_pair(static_cast<uint32_t>(format), static_cast<uint32_t>(space)); };
	const Formats hdrScreen = {
		pair(VK_FORMAT_B8G8R8A8_SRGB, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR),
		pair(VK_FORMAT_B8G8R8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR),
		pair(VK_FORMAT_R16G16B16A16_SFLOAT, VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT),
		pair(VK_FORMAT_A2B10G10R10_UNORM_PACK32, VK_COLOR_SPACE_HDR10_ST2084_EXT),
	};
	const Formats sdrScreen = {
		pair(VK_FORMAT_B8G8R8A8_SRGB, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR),
		pair(VK_FORMAT_B8G8R8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR),
		// The right format in the wrong color space isn't HDR10.
		pair(VK_FORMAT_A2B10G10R10_UNORM_PACK32, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR),
	};

	SurfaceFormatChoice choice = RenderDevice::ChooseSurfaceFormat(hdrScreen, true);
	CHECK(choice.HDR);
	CHECK(choice.Index == 3);

	// HDR off: 8-bit sRGB, even on an HDR screen.
	choice = RenderDevice::ChooseSurfaceFormat(hdrScreen, false);
	CHECK_FALSE(choice.HDR);
	CHECK(choice.Index == 1);

	// HDR on, but the screen doesn't take it: SDR.
	choice = RenderDevice::ChooseSurfaceFormat(sdrScreen, true);
	CHECK_FALSE(choice.HDR);
	CHECK(choice.Index == 1);

	// Nothing familiar: the first format, as before.
	choice = RenderDevice::ChooseSurfaceFormat({ pair(VK_FORMAT_R16G16B16A16_SFLOAT, VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT) }, true);
	CHECK_FALSE(choice.HDR);
	CHECK(choice.Index == 0);
}
