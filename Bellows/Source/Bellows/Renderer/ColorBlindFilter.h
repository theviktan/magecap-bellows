#pragma once

#include "Bellows/UI/Accessibility.h"

#include <glm/glm.hpp>

namespace Bellows {

	// The color-blind screen filter (ColorBlindFilter.frag): it corrects colors so a player with that kind of
	// color blindness can tell apart what they couldn't. The method is daltonization: the colors a
	// dichromat sees are worked out (Machado, Oliveira and Fernandes 2009, full severity), and what they
	// lose is moved into channels they still see. It all comes to one matrix in linear RGB, which the
	// shader takes from here, so the C++ and the GPU can't drift apart.
	namespace ColorBlindFilter {

		// How a dichromat of that kind sees linear RGB colors (identity for None).
		glm::mat3 GetSimulation(ColorBlindMode mode);
		// The correction, 'strength' 0 (none) to 1 (full), as one linear RGB matrix (identity for None or 0).
		glm::mat3 GetCorrection(ColorBlindMode mode, float strength);
		// The shader's math for one pixel: sRGB-encoded in and out (values above 1, HDR highlights, kept).
		glm::vec3 Apply(const glm::vec3& encoded, const glm::mat3& correction);

	}

}
