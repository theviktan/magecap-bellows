#pragma once

#include <glm/glm.hpp>

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace Bellows {

	struct SceneGuides;

	// The 2D view's grid steps, snapping, rulers and guides: the editor's arithmetic, without its UI.
	namespace View2D {

		constexpr float MinGridStep = 1.0f / 1024.0f;
		constexpr float MaxGridStep = 1000.0f;
		// The default reach of a guide, in screen pixels: a position this close to one moves onto it.
		constexpr float GuideReachPixels = 8.0f;

		// A usable grid step (world units): finite and within MinGridStep to MaxGridStep, else 'fallback'.
		float ClampGridStep(float step, float fallback = 1.0f);

		// How many cells lie between the grid's heavier lines: one world unit's worth when the step
		// divides a unit into whole cells (a pixel grid's lines mark each unit, a tile), else 10.
		int MajorEvery(float step);

		// The step in pixels when it's a whole number of them at 'pixelsPerUnit' ("16 px"), else in
		// world units ("0.5 units").
		std::string StepLabel(float step, float pixelsPerUnit);

		// The nearest multiple of 'step' (no change for a step of 0 or less).
		float SnapToGrid(float value, float step);

		// Where a position moved in the 2D view lands, axis by axis: on the nearest guide within 'reach'
		// (world units), else on the grid (a step of 0 leaves it). Only the axes in 'axes' snap.
		struct SnapResult
		{
			glm::vec2 Position { 0.0f };
			std::optional<size_t> VerticalGuide;	// The guide it landed on, if any
			std::optional<size_t> HorizontalGuide;
		};
		SnapResult Snap(glm::vec2 position, glm::bvec2 axes, float step, const SceneGuides& guides, float reach);

		// The nearest guide to 'value' within 'reach', if any.
		std::optional<size_t> NearestGuide(const std::vector<float>& guides, float value, float reach);

		// The spacing of a ruler's labeled marks: 1, 2 or 5 times a power of ten, the smallest that puts
		// them at least 'minPixels' apart at 'unitsPerPixel'.
		float RulerStep(float unitsPerPixel, float minPixels);
		// How many smaller marks split each labeled step: 5 for a step starting with 1 or 5, 4 for 2.
		int RulerSubdivisions(float step);
		// A ruler mark's (or guide's) label: no more decimals than the step needs, without trailing
		// zeros, and never "-0".
		std::string RulerLabel(float value, float step);

	}

}
