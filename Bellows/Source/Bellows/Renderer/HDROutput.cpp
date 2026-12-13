#include "bwpch.h"
#include "Bellows/Renderer/HDROutput.h"

#include <algorithm>
#include <cmath>

namespace Bellows::HDR {

	namespace {

		// SMPTE ST 2084 constants.
		constexpr float c_M1 = 2610.0f / 16384.0f;
		constexpr float c_M2 = 2523.0f / 4096.0f * 128.0f;
		constexpr float c_C1 = 3424.0f / 4096.0f;
		constexpr float c_C2 = 2413.0f / 4096.0f * 32.0f;
		constexpr float c_C3 = 2392.0f / 4096.0f * 32.0f;

		float SRGBToLinear(float value)
		{
			return value <= 0.04045f ? value / 12.92f : std::pow((value + 0.055f) / 1.055f, 2.4f);
		}

		// These mirror Tonemap.frag for a gray input. The color matrices around ACES and AgX turn a gray
		// into a gray (their rows add up to 1), so a gray needs only the curves between them.
		float ACESGray(float x)
		{
			const float a = x * (x + 0.0245786f) - 0.000090537f;
			const float b = x * (0.983729f * x + 0.4329510f) + 0.238081f;
			return std::clamp(a / b, 0.0f, 1.0f);
		}

		float AgXGray(float x)
		{
			constexpr float minEv = -12.47393f;
			constexpr float maxEv = 4.026069f;
			float v = std::clamp(std::log2(std::max(x, 1e-10f)), minEv, maxEv);
			v = (v - minEv) / (maxEv - minEv);
			const float v2 = v * v;
			const float v4 = v2 * v2;
			v = 15.5f * v4 * v2 - 40.14f * v4 * v + 31.96f * v4 - 6.868f * v2 * v + 0.4298f * v2 + 0.1191f * v - 0.00232f;
			return SRGBToLinear(std::clamp(v, 0.0f, 1.0f));
		}

	}

	float ClampPeakNits(float nits)
	{
		return std::isfinite(nits) ? std::clamp(nits, c_MinPeakNits, c_MaxPeakNits) : c_DefaultPeakNits;
	}

	float ClampUINits(float nits, float peakNits)
	{
		const float value = std::isfinite(nits) ? std::clamp(nits, c_MinUINits, c_MaxUINits) : c_DefaultUINits;
		return std::min(value, ClampPeakNits(peakNits));
	}

	float EncodePQ(float nits)
	{
		const float y = std::pow(std::clamp(nits / 10000.0f, 0.0f, 1.0f), c_M1);
		return std::pow((c_C1 + c_C2 * y) / (1.0f + c_C3 * y), c_M2);
	}

	float DecodePQ(float signal)
	{
		const float e = std::pow(std::clamp(signal, 0.0f, 1.0f), 1.0f / c_M2);
		const float y = std::max(e - c_C1, 0.0f) / (c_C2 - c_C3 * e);
		return 10000.0f * std::pow(y, 1.0f / c_M1);
	}

	glm::vec3 Rec709ToRec2020(const glm::vec3& color)
	{
		// ITU-R BT.2087, column-major for glm.
		const glm::mat3 matrix(
			0.6274040f, 0.0690970f, 0.0163916f,
			0.3292820f, 0.9195400f, 0.0880132f,
			0.0433136f, 0.0113612f, 0.8955950f);
		return matrix * color;
	}

	glm::vec3 EncodeHDR10(const glm::vec3& encodedColor, float uiNits, float peakNits)
	{
		glm::vec3 linear;
		for (int i = 0; i < 3; i++)
			linear[i] = SRGBToLinear(std::max(encodedColor[i], 0.0f));
		const glm::vec3 nits = glm::clamp(Rec709ToRec2020(linear) * uiNits, glm::vec3(0.0f), glm::vec3(peakNits));
		return glm::vec3(EncodePQ(nits.r), EncodePQ(nits.g), EncodePQ(nits.b));
	}

	float TonemapGray(uint32_t tonemapper, float value)
	{
		value = std::max(value, 0.0f);
		switch (tonemapper)
		{
			case 0: return ACESGray(value);
			case 1: return AgXGray(value);
			case 2: return value / (1.0f + value);
			default: return std::min(value, 1.0f);
		}
	}

	HighlightCurve ComputeHighlightCurve(uint32_t tonemapper, float peakNits, float uiNits)
	{
		const float peak = ClampPeakNits(peakNits);
		HighlightCurve curve;
		curve.Peak = peak / ClampUINits(uiNits, peak);
		// Below 60% of UI white the picture is exactly the SDR one; with a peak barely above UI white the
		// knee moves down so there's still room to roll off.
		curve.Knee = std::min(0.6f, 0.6f * curve.Peak);

		// Every tonemapper here rises steadily, so halving finds where it reaches the knee.
		float low = 0.0f, high = 1.0f;
		while (TonemapGray(tonemapper, high) < curve.Knee && high < 1e6f)
			high *= 2.0f;
		for (int i = 0; i < 60; i++)
		{
			const float middle = 0.5f * (low + high);
			(TonemapGray(tonemapper, middle) < curve.Knee ? low : high) = middle;
		}
		curve.KneeInput = high;
		const float step = std::max(curve.KneeInput * 1e-3f, 1e-5f);
		curve.Slope = (TonemapGray(tonemapper, curve.KneeInput + step) - TonemapGray(tonemapper, curve.KneeInput - step)) / (2.0f * step);
		return curve;
	}

	float ApplyHighlightCurve(const HighlightCurve& curve, uint32_t tonemapper, float value)
	{
		if (value <= curve.KneeInput || curve.Peak <= curve.Knee)
			return TonemapGray(tonemapper, value);
		// Starts at the knee with the tonemapper's own slope and eases toward the peak.
		const float room = curve.Peak - curve.Knee;
		return curve.Knee + room * (1.0f - std::exp(-(value - curve.KneeInput) * curve.Slope / room));
	}

}
