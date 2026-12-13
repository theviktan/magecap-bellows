#pragma once

#include <glm/glm.hpp>

#include <cstdint>

namespace Bellows {

	// HDR output (HDR10): what the screen is sent when a game or the editor runs with HDR on.
	//
	// The frame is built as usual and drawn, UI and all, into a 16-bit image whose values are sRGB-encoded
	// with 1.0 as "UI white" (UI Brightness, in nits); only the scene's highlights go above 1.0, up to the
	// peak brightness. The last pass turns that image into the HDR10 signal: linear light in nits, Rec. 2020
	// colors and the PQ curve (SMPTE ST 2084).
	namespace HDR {

		// What a renderer's finished frame is for. With HDR off (thumbnails, screenshots, SDR screens) the
		// frame is the usual 0 to 1 picture.
		struct DisplayOutput
		{
			bool HDR = false;
			float PeakNits = 1000.0f;
			float UINits = 200.0f;

			bool operator==(const DisplayOutput&) const = default;
		};

		constexpr float c_DefaultPeakNits = 1000.0f;
		constexpr float c_MinPeakNits = 400.0f;
		constexpr float c_MaxPeakNits = 10000.0f;
		constexpr float c_DefaultUINits = 200.0f;
		constexpr float c_MinUINits = 80.0f;
		constexpr float c_MaxUINits = 500.0f;

		// Peak brightness kept in its range; UI brightness kept in its range and never above the peak.
		// Values that aren't numbers fall back to the defaults.
		float ClampPeakNits(float nits);
		float ClampUINits(float nits, float peakNits);

		// The PQ curve: nits (0 to 10,000) to the signal (0 to 1), and back.
		float EncodePQ(float nits);
		float DecodePQ(float signal);

		// Rec. 709 / sRGB primaries to Rec. 2020 primaries, both linear.
		glm::vec3 Rec709ToRec2020(const glm::vec3& color);

		// One HDR10 pixel: an sRGB-encoded color of the frame (1.0 = UI white, more for highlights) to the
		// PQ signal per channel, as the last pass writes it.
		glm::vec3 EncodeHDR10(const glm::vec3& encodedColor, float uiNits, float peakNits);

		// How a tonemapper (0 ACES, 1 AgX, 2 Reinhard, 3 none: SceneRenderer's Tonemapper values) maps a
		// gray of this brightness: the curve the highlight extension below continues.
		float TonemapGray(uint32_t tonemapper, float value);

		// With HDR on, the tonemapper keeps its look up to Knee (in UI-white units); brighter grays then
		// rise smoothly toward Peak (peak / UI brightness) instead of stopping at 1, with no kink where
		// the two meet. Colors get the same lift as a gray of their brightness.
		struct HighlightCurve
		{
			float Knee = 0.6f;			// the tonemapper's output where the extension starts
			float KneeInput = 0.0f;		// the scene brightness that gives Knee
			float Slope = 0.0f;			// the tonemapper's slope there
			float Peak = 1.0f;			// the brightest output, in UI-white units
		};
		HighlightCurve ComputeHighlightCurve(uint32_t tonemapper, float peakNits, float uiNits);

		// The output for a gray of this scene brightness (after exposure), with the curve above.
		float ApplyHighlightCurve(const HighlightCurve& curve, uint32_t tonemapper, float value);

	}

}
