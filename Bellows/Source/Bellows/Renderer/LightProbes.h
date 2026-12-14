#pragma once

#include "Bellows/Core/Base.h"
#include "Bellows/Core/UUID.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace Bellows {

	// The light arriving at one point from every direction, as first-order (L1) spherical harmonics, in
	// linear RGB: the average (C0) and how it leans along x, y and z. Enough for the soft, bounced light
	// a probe gives the surfaces near it.
	struct ProbeSH
	{
		glm::vec3 C0 { 0.0f };
		glm::vec3 Cx { 0.0f };
		glm::vec3 Cy { 0.0f };
		glm::vec3 Cz { 0.0f };

		bool operator==(const ProbeSH&) const = default;
	};

	namespace SH {

		constexpr float c_Y0 = 0.282095f;		// The constant basis function, 1 / (2 sqrt(pi))
		constexpr float c_Y1 = 0.488603f;		// The linear ones' factor, sqrt(3) / (2 sqrt(pi))

		// Adds light 'radiance' arriving from 'direction' (unit) over 'solidAngle' steradians.
		void Accumulate(ProbeSH& sh, const glm::vec3& direction, const glm::vec3& radiance, float solidAngle);
		// The diffuse light a surface facing 'normal' gets, divided by pi: what an irradiance map holds, so
		// a surface's diffuse color is this times its albedo. Never below zero.
		glm::vec3 Irradiance(const ProbeSH& sh, const glm::vec3& normal);
		// The solid angle of a texel of a cube face 'size' texels across, whose middle is at (x, y) on the
		// face (-1 to 1).
		float CubeTexelSolidAngle(float x, float y, uint32_t size);
		// Adds one face of a probe's capture: 'pixels' (size by size, the top row first, linear light)
		// seen by a 90-degree camera whose camera-to-world rotation is 'cameraToWorld' (looking down -Z,
		// +Y up, as the engine's cameras do).
		void AccumulateCubeFace(ProbeSH& sh, std::span<const glm::vec4> pixels, uint32_t size, const glm::mat3& cameraToWorld);

	}

	// One GI Volume's baked probes: a grid of Counts probes filling its box, the box as it was when baked.
	struct LightProbeGrid
	{
		static constexpr uint32_t c_MaxProbesPerAxis = 64;

		UUID Volume = 0;							// The GI Volume's entity
		glm::mat4 BoxToWorld { 1.0f };				// Maps the box (-0.5 to 0.5 on each axis) into the world
		glm::uvec3 Counts { 2 };					// Probes along each axis, 2 to c_MaxProbesPerAxis
		std::vector<ProbeSH> Probes;				// x fastest, then y, then z
		std::vector<uint8_t> Valid;					// 0 for a probe inside a wall, which surfaces don't use

		size_t GetProbeCount() const { return static_cast<size_t>(Counts.x) * Counts.y * Counts.z; }
		size_t Index(uint32_t x, uint32_t y, uint32_t z) const { return (static_cast<size_t>(z) * Counts.y + y) * Counts.x + x; }
		glm::vec3 GetProbePosition(uint32_t x, uint32_t y, uint32_t z) const;
		// World units between neighboring probes along each of the box's axes.
		glm::vec3 GetSpacing() const;
		// Probes along each axis for a box of 'size' with probes about 'spacing' apart (at least 2, at most
		// c_MaxProbesPerAxis, so a big box gets probes further apart).
		static glm::uvec3 CountsFor(const glm::vec3& size, float spacing);
	};

	namespace Cube {

		// The direction through the middle of texel (x, y) of a cube face 'size' texels across, as the GPU
		// reads cube maps: faces +X, -X, +Y, -Y, +Z, -Z, the top row first. Not normalized.
		glm::vec3 TexelDirection(uint32_t face, uint32_t x, uint32_t y, uint32_t size);

	}

	// One Reflection Probe's baked view of its surroundings: the six faces of a cube seen from its middle,
	// in linear light, and the box it reflects into, as they were when baked.
	struct ReflectionProbeCapture
	{
		static constexpr uint32_t c_MinSize = 16;
		static constexpr uint32_t c_MaxSize = 512;

		UUID Probe = 0;								// The Reflection Probe's entity
		glm::mat4 BoxToWorld { 1.0f };				// Maps the box (-0.5 to 0.5 on each axis) into the world
		glm::vec3 Position { 0.0f };				// Where the faces were seen from
		uint32_t Size = 0;							// Texels across a face: a power of two, c_MinSize to c_MaxSize
		std::vector<uint16_t> Faces;				// Half floats, RGBA: face by face (Cube::TexelDirection's order), rows top first

		size_t GetValueCount() const { return static_cast<size_t>(Size) * Size * 6 * 4; }
	};

	// A scene's baked probes, one grid per GI Volume and one capture per Reflection Probe: what its .bgi
	// file holds.
	class LightProbeData
	{
	public:
		static constexpr uint32_t c_MaxGrids = 64;
		static constexpr uint32_t c_MaxReflectionProbes = 64;

		std::vector<LightProbeGrid> Grids;
		std::vector<ReflectionProbeCapture> ReflectionProbes;

		const LightProbeGrid* Find(UUID volume) const;
		const ReflectionProbeCapture* FindReflectionProbe(UUID probe) const;

		// The .bgi file's bytes, and back. Load says why a file can't be used (damaged, from a newer
		// Bellows) rather than trusting it.
		std::vector<uint8_t> Save() const;
		static Scope<LightProbeData> Load(std::span<const uint8_t> bytes, std::string& reason);
	};

}
