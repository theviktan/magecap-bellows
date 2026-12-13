#pragma once

#include <glm/glm.hpp>

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace Bellows {

	// The shape an area light gives off light from. Every shape is shaded as a polygon (linearly
	// transformed cosines, Heitz et al. 2016): a rectangle's four corners, a disk's 16 points, and for a
	// sphere or a tube, the outline it shows the point being shaded (a disk, or a capsule's stadium).
	enum class AreaLightShape : uint8_t
	{
		Rectangle = 0,	// Width by Height
		Disk,			// Radius
		Sphere,			// Radius
		Tube			// Length (end to end of the straight part) and Radius
	};

	// "Rectangle", "Disk", "Sphere" or "Tube", as scenes and scripts write it.
	const char* AreaLightShapeName(AreaLightShape shape);
	std::optional<AreaLightShape> AreaLightShapeFromName(std::string_view name);

	// An area light in world space, as the renderer and the CPU checks both see it.
	struct AreaLightGeometry
	{
		AreaLightShape Shape = AreaLightShape::Rectangle;
		glm::vec3 Center { 0.0f };
		glm::vec3 Right { 1.0f, 0.0f, 0.0f };	// Unit: the rectangle's width, or a tube's length, runs along it
		glm::vec3 Up { 0.0f, 1.0f, 0.0f };		// Unit; Up x Right is the side a one-sided light faces (-Z when
												// Right is X and Up Y, as an entity's forward)
		float Width = 1.0f;
		float Height = 1.0f;
		float Radius = 0.5f;
		float Length = 1.0f;
		bool TwoSided = false;					// Rectangles and disks only; spheres and tubes shine all round
	};

	namespace AreaLighting {

		constexpr uint32_t c_TableSize = 64;
		constexpr uint32_t c_MaxPolygonPoints = 16;
		constexpr uint32_t c_DiskPoints = 16;
		constexpr float c_MinRoughness = 0.032f;	// The tables' smoothest column (GGX alpha 0.001)

		// The two 64 by 64 RGBA tables (Tools/LTC/GenerateLTCTables.cpp), row by row:
		// matrix: the inverse transform's m00, m02, m20, m22 by roughness (rows) and sqrt(1 - NdotV);
		// amplitude: the specular lobe's total less Fresnel's share, Fresnel's share, and how much of a
		// sphere cap is above the horizon, by its form factor (rows) and its axis' cosine (-1 to 1).
		std::span<const float> GetMatrixTable();
		std::span<const float> GetAmplitudeTable();

		// A table looked up as the GPU's linear sampler does at 'uv' (0 to 1, texel centers at (i + 0.5) / 64).
		glm::vec4 SampleTable(std::span<const float> table, glm::vec2 uv);
		// Where the matrix and amplitude tables are looked up for a roughness and NdotV.
		glm::vec2 LobeUV(float roughness, float NdotV);

		// The cosine-weighted share (form factor, 0 to 1) of the hemisphere above +Z that a polygon covers,
		// 'points' relative to the shaded point, in a space whose +Z is the hemisphere's up; the part
		// below the horizon is left out (by the sphere approximation, without clipping).
		float PolygonFormFactor(std::span<const glm::vec3> points);

		// The polygon an area light shows 'point': its corners in world space. Returns how many (0 when
		// a one-sided light faces away, or 'point' is inside a sphere or tube).
		uint32_t LightPolygon(const AreaLightGeometry& light, const glm::vec3& point, std::array<glm::vec3, c_MaxPolygonPoints>& corners);

		// The light's area as seen face on: what its radiance is its intensity over.
		float EmittingArea(const AreaLightGeometry& light);

		// The light's form factors at a surface point with normal 'N' seen from 'V': diffuse (the
		// clamped cosine's) and specular (the lobe's, for 'roughness'), and the specular lobe's totals
		// (x: without Fresnel's share, y: Fresnel's share, so the reflection is F0 * x + y times the
		// specular form factor). The same math as Lighting.glsl's area lights.
		struct Result
		{
			float Diffuse = 0.0f;
			float Specular = 0.0f;
			glm::vec2 LobeTotals { 0.0f };
		};
		Result Evaluate(const AreaLightGeometry& light, const glm::vec3& point, const glm::vec3& N, const glm::vec3& V, float roughness);

	}

}
