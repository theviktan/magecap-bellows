#include "View2D.h"

#include "Bellows/Scene/Scene.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace Bellows::View2D {

	namespace {

		// How close a number has to be to a whole one to count as it (a step typed as 0.0625 is 1/16).
		bool NearlyWhole(double value, double& outWhole)
		{
			outWhole = std::round(value);
			return std::abs(value - outWhole) <= 1.0e-4 * std::max(1.0, std::abs(value));
		}

	}

	float ClampGridStep(float step, float fallback)
	{
		return std::isfinite(step) ? std::clamp(step, MinGridStep, MaxGridStep) : fallback;
	}

	int MajorEvery(float step)
	{
		if (!std::isfinite(step) || step <= 0.0f || step >= 1.0f)
			return 10;
		double cells = 0.0;
		if (NearlyWhole(1.0 / static_cast<double>(step), cells) && cells >= 2.0 && cells <= 1000.0)
			return static_cast<int>(cells);
		return 10;
	}

	std::string StepLabel(float step, float pixelsPerUnit)
	{
		char text[48];
		double pixels = 0.0;
		if (std::isfinite(pixelsPerUnit) && pixelsPerUnit > 0.0f && NearlyWhole(static_cast<double>(step) * pixelsPerUnit, pixels)
			&& pixels >= 1.0 && pixels <= 100000.0)
		{
			std::snprintf(text, sizeof(text), "%.0f px", pixels);
			return text;
		}
		std::snprintf(text, sizeof(text), "%.3g %s", static_cast<double>(step), step == 1.0f ? "unit" : "units");
		return text;
	}

	float SnapToGrid(float value, float step)
	{
		if (!(step > 0.0f) || !std::isfinite(step) || !std::isfinite(value))
			return value;
		const double snapped = std::round(static_cast<double>(value) / step) * step;
		// Clean a multiple that should be 0 of its sign, so it never shows as "-0".
		return snapped == 0.0 ? 0.0f : static_cast<float>(snapped);
	}

	std::optional<size_t> NearestGuide(const std::vector<float>& guides, float value, float reach)
	{
		std::optional<size_t> nearest;
		float best = reach;
		for (size_t i = 0; i < guides.size(); i++)
		{
			const float distance = std::abs(guides[i] - value);
			if (distance <= best)
			{
				best = distance;
				nearest = i;
			}
		}
		return nearest;
	}

	SnapResult Snap(glm::vec2 position, glm::bvec2 axes, float step, const SceneGuides& guides, float reach)
	{
		SnapResult result;
		result.Position = position;
		if (axes.x)
		{
			result.VerticalGuide = NearestGuide(guides.Vertical, position.x, reach);
			result.Position.x = result.VerticalGuide ? guides.Vertical[*result.VerticalGuide] : SnapToGrid(position.x, step);
		}
		if (axes.y)
		{
			result.HorizontalGuide = NearestGuide(guides.Horizontal, position.y, reach);
			result.Position.y = result.HorizontalGuide ? guides.Horizontal[*result.HorizontalGuide] : SnapToGrid(position.y, step);
		}
		return result;
	}

	float RulerStep(float unitsPerPixel, float minPixels)
	{
		if (!std::isfinite(unitsPerPixel) || unitsPerPixel <= 0.0f || !std::isfinite(minPixels) || minPixels <= 0.0f)
			return 1.0f;
		const double wanted = static_cast<double>(unitsPerPixel) * minPixels;
		double power = std::pow(10.0, std::floor(std::log10(wanted)));
		for (int i = 0; i < 4; i++, power *= 10.0)
		{
			for (double factor : { 1.0, 2.0, 5.0 })
			{
				if (factor * power >= wanted * (1.0 - 1.0e-9))
					return static_cast<float>(factor * power);
			}
		}
		return static_cast<float>(power);
	}

	int RulerSubdivisions(float step)
	{
		if (!std::isfinite(step) || step <= 0.0f)
			return 5;
		const double leading = static_cast<double>(step) / std::pow(10.0, std::floor(std::log10(static_cast<double>(step))));
		return std::abs(leading - 2.0) < 0.01 ? 4 : 5;
	}

	std::string RulerLabel(float value, float step)
	{
		// Decimals for the step's smallest digit: 0.25 needs two, 5 none.
		int decimals = 0;
		if (std::isfinite(step) && step > 0.0f)
		{
			double scaled = step;
			double whole = 0.0;
			while (decimals < 6 && !NearlyWhole(scaled, whole))
			{
				scaled *= 10.0;
				decimals++;
			}
		}
		char text[48];
		std::snprintf(text, sizeof(text), "%.*f", decimals, static_cast<double>(value));
		std::string label = text;
		if (label.find('.') != std::string::npos)
		{
			label.erase(label.find_last_not_of('0') + 1);
			if (label.back() == '.')
				label.pop_back();
		}
		if (label == "-0")
			label = "0";
		return label;
	}

}
