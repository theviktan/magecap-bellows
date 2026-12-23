#include "bwpch.h"
#include "Bellows/Renderer/ColorBlindFilter.h"

#include <algorithm>
#include <cmath>

namespace Bellows {

	namespace {

		// glm matrices are built from columns; these are written row by row, as in the paper.
		glm::mat3 FromRows(const glm::vec3& a, const glm::vec3& b, const glm::vec3& c)
		{
			return glm::transpose(glm::mat3(a, b, c));
		}

		// The sRGB curve, carried on past 1 for HDR highlights and mirrored below 0.
		float Decode(float value)
		{
			const float magnitude = std::abs(value);
			const float linear = magnitude <= 0.04045f ? magnitude / 12.92f : std::pow((magnitude + 0.055f) / 1.055f, 2.4f);
			return std::copysign(linear, value);
		}

		float Encode(float value)
		{
			const float magnitude = std::abs(value);
			const float encoded = magnitude <= 0.0031308f ? magnitude * 12.92f : 1.055f * std::pow(magnitude, 1.0f / 2.4f) - 0.055f;
			return std::copysign(encoded, value);
		}

	}

	namespace ColorBlindFilter {

		glm::mat3 GetSimulation(ColorBlindMode mode)
		{
			switch (mode)
			{
				case ColorBlindMode::Protanopia:
					return FromRows({ 0.152286f, 1.052583f, -0.204868f }, { 0.114503f, 0.786281f, 0.099216f }, { -0.003882f, -0.048116f, 1.051998f });
				case ColorBlindMode::Deuteranopia:
					return FromRows({ 0.367322f, 0.860646f, -0.227968f }, { 0.280085f, 0.672501f, 0.047413f }, { -0.011820f, 0.042940f, 0.968881f });
				case ColorBlindMode::Tritanopia:
					return FromRows({ 1.255528f, -0.076749f, -0.178779f }, { -0.078411f, 0.930809f, 0.147602f }, { 0.004733f, 0.691367f, 0.303900f });
				case ColorBlindMode::None:
					break;
			}
			return glm::mat3(1.0f);
		}

		glm::mat3 GetCorrection(ColorBlindMode mode, float strength)
		{
			strength = std::isfinite(strength) ? std::clamp(strength, 0.0f, 1.0f) : 0.0f;
			if (mode == ColorBlindMode::None || strength == 0.0f)
				return glm::mat3(1.0f);
			// What the player can't see (the color minus what they see) is shifted into channels they can:
			// for red and green weakness into green and blue, for blue weakness into red and green.
			const glm::mat3 shift = mode == ColorBlindMode::Tritanopia
				? FromRows({ 1.0f, 0.0f, 0.7f }, { 0.0f, 1.0f, 0.7f }, { 0.0f, 0.0f, 0.0f })
				: FromRows({ 0.0f, 0.0f, 0.0f }, { 0.7f, 1.0f, 0.0f }, { 0.7f, 0.0f, 1.0f });
			const glm::mat3 lost = glm::mat3(1.0f) - GetSimulation(mode);
			return glm::mat3(1.0f) + strength * (shift * lost);
		}

		glm::vec3 Apply(const glm::vec3& encoded, const glm::mat3& correction)
		{
			const glm::vec3 linear(Decode(encoded.r), Decode(encoded.g), Decode(encoded.b));
			const glm::vec3 corrected = glm::max(correction * linear, glm::vec3(0.0f));
			return glm::vec3(Encode(corrected.r), Encode(corrected.g), Encode(corrected.b));
		}

	}

}
