#include <doctest/doctest.h>

#include "Bellows/Renderer/AreaLights.h"

#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <cmath>
#include <random>
#include <vector>

using namespace Bellows;

namespace {

	// PBR.glsl's specular lobe (Fresnel 1) times the cosine, in double precision.
	double Lobe(const glm::dvec3& N, const glm::dvec3& V, const glm::dvec3& L, double roughness)
	{
		const double NdotL = glm::dot(N, L), NdotV = std::max(glm::dot(N, V), 1e-4);
		if (NdotL <= 0.0)
			return 0.0;
		const double alpha = std::max(roughness * roughness, 0.001), a2 = alpha * alpha;
		const double NdotH = std::max(glm::dot(N, glm::normalize(V + L)), 0.0);
		const double d = NdotH * NdotH * (a2 - 1.0) + 1.0;
		const double D = a2 / (glm::pi<double>() * d * d);
		const double visibility = 0.5 / (NdotL * std::sqrt(NdotV * NdotV * (1.0 - a2) + a2) + NdotV * std::sqrt(NdotL * NdotL * (1.0 - a2) + a2));
		return D * visibility * NdotL;
	}

	struct Reference
	{
		double Diffuse = 0.0;	// The clamped cosine's integral over the light, over pi
		double Specular = 0.0;	// The lobe's
	};

	// Both, summed over a grid of the rectangle's area.
	Reference IntegrateRectangle(const AreaLightGeometry& light, const glm::vec3& point, const glm::vec3& N, const glm::vec3& V, float roughness)
	{
		constexpr int c_Steps = 240;
		const glm::dvec3 front = glm::cross(glm::dvec3(light.Up), glm::dvec3(light.Right));
		const double cellArea = static_cast<double>(light.Width) * light.Height / (c_Steps * c_Steps);
		Reference reference;
		for (int i = 0; i < c_Steps; i++)
			for (int j = 0; j < c_Steps; j++)
			{
				const glm::dvec3 q = glm::dvec3(light.Center) + glm::dvec3(light.Right) * (((i + 0.5) / c_Steps - 0.5) * light.Width)
					+ glm::dvec3(light.Up) * (((j + 0.5) / c_Steps - 0.5) * light.Height);
				const glm::dvec3 toQ = q - glm::dvec3(point);
				const double distance = glm::length(toQ);
				const glm::dvec3 L = toQ / distance;
				const double solidAngle = cellArea * std::abs(glm::dot(L, front)) / (distance * distance);
				reference.Diffuse += std::max(glm::dot(glm::dvec3(N), L), 0.0) / glm::pi<double>() * solidAngle;
				reference.Specular += Lobe(N, V, L, roughness) * solidAngle;
			}
		return reference;
	}

	// The clamped cosine's integral over pi over the directions from 'point' that meet 'hits'.
	template<typename Hit>
	double IntegrateDirections(const glm::vec3& N, const Hit& hits)
	{
		constexpr int c_Rings = 600, c_Spokes = 600;
		glm::vec3 tangent = std::abs(N.y) < 0.9f ? glm::normalize(glm::cross(N, glm::vec3(0.0f, 1.0f, 0.0f))) : glm::vec3(1.0f, 0.0f, 0.0f);
		const glm::vec3 bitangent = glm::cross(N, tangent);
		double total = 0.0;
		for (int i = 0; i < c_Rings; i++)
		{
			// Cosine-weighted: each direction carries the same share.
			const double r = std::sqrt((i + 0.5) / c_Rings);
			const double z = std::sqrt(1.0 - r * r);
			for (int j = 0; j < c_Spokes; j++)
			{
				const double phi = glm::two_pi<double>() * (j + 0.5) / c_Spokes;
				const glm::vec3 direction = glm::vec3(tangent * static_cast<float>(r * std::cos(phi)) + bitangent * static_cast<float>(r * std::sin(phi))
					+ N * static_cast<float>(z));
				total += hits(direction) ? 1.0 : 0.0;
			}
		}
		return total / (c_Rings * c_Spokes);
	}

	struct Errors
	{
		double Mean = 0.0, Percentile90 = 0.0;
	};
	Errors Summarize(std::vector<double> errors)
	{
		REQUIRE(!errors.empty());
		for (double& e : errors)
			e = std::abs(e);
		std::sort(errors.begin(), errors.end());
		Errors summary;
		for (double e : errors)
			summary.Mean += e / static_cast<double>(errors.size());
		summary.Percentile90 = errors[errors.size() * 9 / 10];
		return summary;
	}

}

TEST_CASE("Area light tables fit Bellows' specular lobe: a rectangle's highlight and light match brute-force sums")
{
	std::mt19937 random(7);
	std::uniform_real_distribution<float> unit(0.0f, 1.0f);
	for (float roughness : { 0.1f, 0.25f, 0.5f, 0.75f, 1.0f })
	{
		std::vector<double> diffuseErrors, specularErrors;
		for (int trial = 0; trial < 40; trial++)
		{
			AreaLightGeometry light;
			light.Width = 1.0f + unit(random);
			light.Height = 0.3f + unit(random);
			// In front of the light (-Z), facing it.
			const glm::vec3 point(unit(random) * 3.0f - 1.5f, unit(random) * 3.0f - 1.5f, -0.3f - unit(random) * 2.5f);
			const glm::vec3 N = glm::normalize(glm::vec3(unit(random) - 0.5f, unit(random) - 0.5f, 0.2f + unit(random)));
			// Seen from where the light is in the highlight, as a reflection would be.
			const glm::vec3 toLight = glm::normalize(light.Center + glm::vec3((unit(random) - 0.5f) * 0.6f, (unit(random) - 0.5f) * 0.3f, 0.0f) - point);
			const glm::vec3 V = glm::reflect(-toLight, N);
			if (glm::dot(V, N) < 0.05f || glm::dot(toLight, N) < 0.05f)
				continue;
			const Reference reference = IntegrateRectangle(light, point, N, V, roughness);
			const AreaLighting::Result result = AreaLighting::Evaluate(light, point, N, V, roughness);
			const double specular = result.Specular * (result.LobeTotals.x + result.LobeTotals.y);
			diffuseErrors.push_back((result.Diffuse - reference.Diffuse) / reference.Diffuse);
			specularErrors.push_back((specular - reference.Specular) / reference.Specular);
		}
		const Errors diffuse = Summarize(diffuseErrors), specular = Summarize(specularErrors);
		INFO("roughness " << roughness << ": diffuse mean " << diffuse.Mean << ", specular mean " << specular.Mean << ", 90% within " << specular.Percentile90);
		CHECK(diffuse.Mean < 0.01);
		CHECK(specular.Mean < 0.05);
		CHECK(specular.Percentile90 < 0.15);
	}
}

TEST_CASE("Area lights: disks, spheres and tubes give the light their shapes do")
{
	const glm::vec3 up(0.0f, 0.0f, 1.0f);

	// A disk straight overhead: its form factor is r^2 / (r^2 + h^2).
	AreaLightGeometry disk;
	disk.Shape = AreaLightShape::Disk;
	disk.Radius = 0.8f;
	disk.Center = glm::vec3(0.0f, 0.0f, 1.5f);
	// Facing down, as the light's defaults do (Up x Right = -Z).
	const float diskExact = 0.64f / (0.64f + 2.25f);
	CHECK(AreaLighting::Evaluate(disk, glm::vec3(0.0f), up, up, 0.5f).Diffuse == doctest::Approx(diskExact).epsilon(0.02));
	CHECK(AreaLighting::EmittingArea(disk) == doctest::Approx(glm::pi<float>() * 0.64f));

	// A sphere straight overhead: (r / d)^2; and one on the horizon, half of it below.
	AreaLightGeometry sphere;
	sphere.Shape = AreaLightShape::Sphere;
	sphere.Radius = 0.5f;
	sphere.Center = glm::vec3(0.0f, 0.0f, 2.0f);
	CHECK(AreaLighting::Evaluate(sphere, glm::vec3(0.0f), up, up, 0.5f).Diffuse == doctest::Approx(0.0625f).epsilon(0.03));
	sphere.Center = glm::vec3(1.2f, 0.0f, 0.0f);
	const double horizonExact = IntegrateDirections(up, [&sphere](const glm::vec3& d)
	{
		const float along = glm::dot(sphere.Center, d);
		return along > 0.0f && glm::dot(sphere.Center, sphere.Center) - along * along <= sphere.Radius * sphere.Radius;
	});
	CHECK(AreaLighting::Evaluate(sphere, glm::vec3(0.0f), up, up, 0.5f).Diffuse == doctest::Approx(horizonExact).epsilon(0.05));

	// A tube lying across overhead, and one standing beside, against the directions that meet the capsule.
	AreaLightGeometry tube;
	tube.Shape = AreaLightShape::Tube;
	tube.Radius = 0.1f;
	tube.Length = 1.5f;
	for (const glm::vec3& center : { glm::vec3(0.0f, 0.0f, 1.0f), glm::vec3(0.8f, 0.3f, 0.5f) })
	{
		tube.Center = center;
		tube.Right = center.x == 0.0f ? glm::vec3(1.0f, 0.0f, 0.0f) : glm::vec3(0.0f, 0.0f, 1.0f);
		tube.Up = center.x == 0.0f ? glm::vec3(0.0f, 1.0f, 0.0f) : glm::vec3(1.0f, 0.0f, 0.0f);
		const glm::vec3 a = tube.Center - tube.Right * (0.5f * tube.Length), b = tube.Center + tube.Right * (0.5f * tube.Length);
		const double exact = IntegrateDirections(up, [&](const glm::vec3& d)
		{
			// The ray's closest approach to the segment: the closest points of the two lines, then each
			// kept to its own part (the segment, the ray ahead) and the other moved to match.
			const glm::vec3 axis = b - a;
			const float dd = glm::dot(d, d), da = glm::dot(d, axis), aa = glm::dot(axis, axis);
			const float dA = glm::dot(d, a), aA = glm::dot(axis, a);
			const float denominator = dd * aa - da * da;
			float t = denominator > 1e-9f ? (da * dA - dd * aA) / denominator : 0.0f;	// Along the segment
			t = glm::clamp(t, 0.0f, 1.0f);
			const float s = std::max(glm::dot(a + axis * t, d) / dd, 0.0f);				// Along the ray
			t = glm::clamp(glm::dot(d * s - a, axis) / aa, 0.0f, 1.0f);
			const glm::vec3 gap = d * s - (a + axis * t);
			return s > 0.0f && glm::dot(gap, gap) <= tube.Radius * tube.Radius;
		});
		INFO("tube at " << center.x << ", " << center.y << ", " << center.z << ": exact " << exact);
		CHECK(AreaLighting::Evaluate(tube, glm::vec3(0.0f), up, up, 0.5f).Diffuse == doctest::Approx(exact).epsilon(0.1));
	}
	CHECK(AreaLighting::EmittingArea(tube) == doctest::Approx(2.0f * 0.1f * 1.5f + glm::pi<float>() * 0.01f));
}

TEST_CASE("Area lights: a one-sided rectangle lights only its front; a two-sided one both sides alike")
{
	AreaLightGeometry light;
	light.Width = 2.0f;
	light.Height = 1.0f;
	const glm::vec3 front(0.3f, 0.2f, -1.5f), back(0.3f, 0.2f, 1.5f);
	const AreaLighting::Result lit = AreaLighting::Evaluate(light, front, glm::vec3(0.0f, 0.0f, 1.0f), glm::vec3(0.0f, 0.0f, 1.0f), 0.4f);
	CHECK(lit.Diffuse > 0.1f);
	CHECK(lit.Specular > 0.0f);
	const AreaLighting::Result dark = AreaLighting::Evaluate(light, back, glm::vec3(0.0f, 0.0f, -1.0f), glm::vec3(0.0f, 0.0f, -1.0f), 0.4f);
	CHECK(dark.Diffuse == 0.0f);
	CHECK(dark.Specular == 0.0f);
	std::array<glm::vec3, AreaLighting::c_MaxPolygonPoints> corners;
	CHECK(AreaLighting::LightPolygon(light, back, corners) == 0);

	light.TwoSided = true;
	const AreaLighting::Result behind = AreaLighting::Evaluate(light, back, glm::vec3(0.0f, 0.0f, -1.0f), glm::vec3(0.0f, 0.0f, -1.0f), 0.4f);
	CHECK(behind.Diffuse == doctest::Approx(lit.Diffuse).epsilon(0.001));
	CHECK(behind.Specular == doctest::Approx(lit.Specular).epsilon(0.001));
	// A surface the light is behind gets nothing either way.
	CHECK(AreaLighting::Evaluate(light, front, glm::vec3(0.0f, 0.0f, -1.0f), glm::vec3(0.0f, 0.0f, -1.0f), 0.4f).Diffuse == doctest::Approx(0.0f).epsilon(0.0001));
}
