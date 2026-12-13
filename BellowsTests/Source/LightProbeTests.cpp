#include "Bellows/Renderer/LightProbes.h"

#include <doctest/doctest.h>
#include <glm/gtc/matrix_transform.hpp>

#include <array>
#include <cmath>
#include <cstring>
#include <vector>

using namespace Bellows;

namespace {

	// The six 90-degree cameras of a probe capture: camera-to-world rotations looking along +X, -X, +Y,
	// -Y, +Z and -Z, as the bake's are.
	std::array<glm::mat3, 6> CubeCameras()
	{
		const glm::vec3 forward[6] = { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 } };
		const glm::vec3 up[6] = { { 0, 1, 0 }, { 0, 1, 0 }, { 0, 0, 1 }, { 0, 0, -1 }, { 0, 1, 0 }, { 0, 1, 0 } };
		std::array<glm::mat3, 6> cameras;
		for (int i = 0; i < 6; i++)
			cameras[i] = glm::mat3(glm::inverse(glm::lookAt(glm::vec3(0.0f), forward[i], up[i])));
		return cameras;
	}

	// A probe captured in a world where light arriving from 'direction' has 'radiance(direction)'.
	template<typename Radiance>
	ProbeSH Capture(Radiance radiance, uint32_t size = 32)
	{
		ProbeSH sh;
		const float texel = 2.0f / static_cast<float>(size);
		for (const glm::mat3& camera : CubeCameras())
		{
			std::vector<glm::vec4> pixels(static_cast<size_t>(size) * size);
			for (uint32_t y = 0; y < size; y++)
			{
				for (uint32_t x = 0; x < size; x++)
				{
					const glm::vec3 local((x + 0.5f) * texel - 1.0f, 1.0f - (y + 0.5f) * texel, -1.0f);
					pixels[static_cast<size_t>(y) * size + x] = glm::vec4(radiance(glm::normalize(camera * local)), 1.0f);
				}
			}
			SH::AccumulateCubeFace(sh, pixels, size, camera);
		}
		return sh;
	}

}

TEST_CASE("Light probes: a cube's texels cover the whole sphere")
{
	for (uint32_t size : { 8u, 32u })
	{
		float total = 0.0f;
		const float texel = 2.0f / static_cast<float>(size);
		for (uint32_t y = 0; y < size; y++)
			for (uint32_t x = 0; x < size; x++)
				total += SH::CubeTexelSolidAngle((x + 0.5f) * texel - 1.0f, (y + 0.5f) * texel - 1.0f, size);
		CHECK(total * 6.0f == doctest::Approx(4.0f * 3.14159265f).epsilon(0.01));
	}
}

TEST_CASE("Light probes: light the same from everywhere lights every surface the same")
{
	// Under an even sky of radiance L, a surface gets irradiance pi L, so the stored value is L itself.
	const ProbeSH sh = Capture([](const glm::vec3&) { return glm::vec3(0.6f, 0.4f, 0.2f); });
	for (const glm::vec3 normal : { glm::vec3(0, 1, 0), glm::vec3(0, -1, 0), glm::vec3(1, 0, 0), glm::normalize(glm::vec3(1, 1, -1)) })
	{
		const glm::vec3 irradiance = SH::Irradiance(sh, normal);
		CHECK(irradiance.r == doctest::Approx(0.6f).epsilon(0.01));
		CHECK(irradiance.g == doctest::Approx(0.4f).epsilon(0.01));
		CHECK(irradiance.b == doctest::Approx(0.2f).epsilon(0.01));
	}
}

TEST_CASE("Light probes: a bright sky above and a dark floor below")
{
	// Light from the upper half only: a surface facing up gets the whole sky, one facing down none of
	// it, and a wall half.
	const ProbeSH sh = Capture([](const glm::vec3& direction) { return direction.y > 0.0f ? glm::vec3(1.0f) : glm::vec3(0.0f); });
	const float up = SH::Irradiance(sh, glm::vec3(0, 1, 0)).g;
	const float side = SH::Irradiance(sh, glm::vec3(1, 0, 0)).g;
	const float down = SH::Irradiance(sh, glm::vec3(0, -1, 0)).g;
	INFO("up " << up << ", side " << side << ", down " << down);
	// The exact answers are 1, 0.5 and 0; first-order harmonics come close to them (and never go below 0).
	CHECK(up == doctest::Approx(1.0f).epsilon(0.08));
	CHECK(side == doctest::Approx(0.5f).epsilon(0.02));
	CHECK(down == doctest::Approx(0.0f).epsilon(0.08));
	CHECK(down >= 0.0f);

	// Light from +X shows up on the side facing +X: the capture's directions are the right way round.
	const ProbeSH east = Capture([](const glm::vec3& direction) { return direction.x > 0.5f ? glm::vec3(1.0f) : glm::vec3(0.0f); });
	CHECK(SH::Irradiance(east, glm::vec3(1, 0, 0)).r > 5.0f * SH::Irradiance(east, glm::vec3(-1, 0, 0)).r + 1e-3f);
	const ProbeSH north = Capture([](const glm::vec3& direction) { return direction.z < -0.5f ? glm::vec3(1.0f) : glm::vec3(0.0f); });
	CHECK(SH::Irradiance(north, glm::vec3(0, 0, -1)).r > 5.0f * SH::Irradiance(north, glm::vec3(0, 0, 1)).r + 1e-3f);
}

TEST_CASE("Light probes: a volume's probes fill its box")
{
	LightProbeGrid grid;
	grid.BoxToWorld = glm::scale(glm::translate(glm::mat4(1.0f), glm::vec3(10.0f, 2.0f, -4.0f)), glm::vec3(8.0f, 4.0f, 6.0f));
	grid.Counts = LightProbeGrid::CountsFor(glm::vec3(8.0f, 4.0f, 6.0f), 2.0f);
	CHECK(grid.Counts == glm::uvec3(5, 3, 4));
	const glm::vec3 first = grid.GetProbePosition(0, 0, 0);
	const glm::vec3 last = grid.GetProbePosition(4, 2, 3);
	CHECK(first.x == doctest::Approx(6.0f));
	CHECK(first.y == doctest::Approx(0.0f));
	CHECK(first.z == doctest::Approx(-7.0f));
	CHECK(last.x == doctest::Approx(14.0f));
	CHECK(last.y == doctest::Approx(4.0f));
	CHECK(last.z == doctest::Approx(-1.0f));
	CHECK(grid.GetSpacing().x == doctest::Approx(2.0f));
	CHECK(grid.GetSpacing().z == doctest::Approx(2.0f));

	// Every axis has at least two probes, and a huge box gets them further apart, not more of them.
	CHECK(LightProbeGrid::CountsFor(glm::vec3(0.0f), 1.0f) == glm::uvec3(2));
	CHECK(LightProbeGrid::CountsFor(glm::vec3(1000.0f), 1.0f) == glm::uvec3(LightProbeGrid::c_MaxProbesPerAxis));
	CHECK(LightProbeGrid::CountsFor(glm::vec3(4.0f), NAN) == glm::uvec3(5));
}

TEST_CASE("Light probes: the .bgi file keeps every probe")
{
	LightProbeData data;
	for (uint64_t volume : { 11ull, 22ull })
	{
		LightProbeGrid grid;
		grid.Volume = UUID(volume);
		grid.BoxToWorld = glm::translate(glm::mat4(1.0f), glm::vec3(static_cast<float>(volume), 1.0f, 0.0f));
		grid.Counts = glm::uvec3(2, 3, volume == 11 ? 2 : 5);
		grid.Probes.resize(grid.GetProbeCount());
		grid.Valid.resize(grid.GetProbeCount(), 1);
		for (size_t i = 0; i < grid.Probes.size(); i++)
		{
			const float f = static_cast<float>(i) + static_cast<float>(volume);
			grid.Probes[i] = ProbeSH { glm::vec3(f, f * 0.5f, 1.0f), glm::vec3(-f), glm::vec3(0.25f), glm::vec3(0.0f, f, -1.0f) };
		}
		grid.Valid[1] = 0;
		data.Grids.push_back(grid);
	}

	const std::vector<uint8_t> bytes = data.Save();
	std::string reason;
	Scope<LightProbeData> loaded = LightProbeData::Load(bytes, reason);
	REQUIRE(loaded);
	REQUIRE(loaded->Grids.size() == 2);
	for (size_t g = 0; g < 2; g++)
	{
		CHECK(loaded->Grids[g].Volume == data.Grids[g].Volume);
		CHECK(loaded->Grids[g].Counts == data.Grids[g].Counts);
		CHECK(loaded->Grids[g].BoxToWorld == data.Grids[g].BoxToWorld);
		CHECK(loaded->Grids[g].Probes == data.Grids[g].Probes);
		CHECK(loaded->Grids[g].Valid == data.Grids[g].Valid);
	}
	CHECK(loaded->Find(UUID(22)) == &loaded->Grids[1]);
	CHECK(loaded->Find(UUID(33)) == nullptr);
}

TEST_CASE("Light probes: a damaged .bgi file is refused with a reason")
{
	LightProbeData data;
	LightProbeGrid grid;
	grid.Volume = UUID(5);
	grid.Counts = glm::uvec3(2);
	grid.Probes.resize(8);
	grid.Valid.resize(8, 1);
	data.Grids.push_back(grid);
	const std::vector<uint8_t> good = data.Save();
	std::string reason;

	auto refused = [&reason](std::vector<uint8_t> bytes)
	{
		reason.clear();
		return LightProbeData::Load(bytes, reason) == nullptr && !reason.empty();
	};

	CHECK(refused({}));
	CHECK(refused(std::vector<uint8_t>(good.begin(), good.end() - 1)));		// cut short
	std::vector<uint8_t> extra = good;
	extra.push_back(0);
	CHECK(refused(extra));
	std::vector<uint8_t> magic = good;
	magic[0] = 'X';
	CHECK(refused(magic));
	CHECK(reason == "it isn't a baked GI file");
	std::vector<uint8_t> newer = good;
	newer[4] = 99;
	CHECK(refused(newer));
	CHECK(reason == "it was baked by a newer version of Bellows");
	std::vector<uint8_t> counts = good;
	counts[16 + 8 + 64] = 200;			// the first grid's X count
	CHECK(refused(counts));
	std::vector<uint8_t> notNumber = good;
	const float nan = NAN;
	std::memcpy(notNumber.data() + 16 + 88, &nan, sizeof(nan));		// the first probe's light
	CHECK(refused(notNumber));
	std::vector<uint8_t> twice = good;
	twice[8] = 2;						// claims two grids, both volume 5...
	twice.insert(twice.end(), good.begin() + 16, good.end());
	CHECK(refused(twice));
	CHECK(reason == "a volume is in it twice");
}
