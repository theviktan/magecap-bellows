#include <doctest/doctest.h>

#include "TerrainSculpting.h"

#include <glm/gtc/matrix_transform.hpp>

#include <cmath>

using namespace Bellows;
using namespace Bellows::TerrainSculpting;

TEST_CASE("The terrain tools' ray finds the ground under the mouse, past holes, and misses beside the terrain")
{
	TerrainData data(64);	// 64 m across, one meter a cell
	data.ApplyBrush(TerrainBrush::Raise, { 32.0f, 32.0f }, 16.0f, 10.0f);
	const glm::mat4 world = glm::translate(glm::mat4(1.0f), glm::vec3(100.0f, 5.0f, 0.0f));

	// Straight down onto the peak, and onto flat ground.
	std::optional<glm::vec3> hit = RayToTerrain(data, 64.0f, world, { 100.0f, 50.0f, 0.0f }, { 0.0f, -1.0f, 0.0f });
	REQUIRE(hit);
	CHECK(hit->y == doctest::Approx(15.0f).epsilon(0.001));
	hit = RayToTerrain(data, 64.0f, world, { 125.0f, 50.0f, 25.0f }, { 0.0f, -1.0f, 0.0f });
	REQUIRE(hit);
	CHECK(hit->y == doctest::Approx(5.0f).epsilon(0.001));

	// A slanting ray meets the hill's near slope first, not the ground behind it.
	hit = RayToTerrain(data, 64.0f, world, { 60.0f, 15.0f, 0.0f }, glm::normalize(glm::vec3(1.0f, -0.2f, 0.0f)));
	REQUIRE(hit);
	CHECK(hit->x < 100.0f);
	CHECK(hit->x > 80.0f);
	const float local = data.SampleHeight(hit->x - 100.0f + 32.0f, 32.0f) + 5.0f;
	CHECK(hit->y == doctest::Approx(local).epsilon(0.01));

	// Beside the terrain, upwards, and through a hole: no ground.
	CHECK_FALSE(RayToTerrain(data, 64.0f, world, { 0.0f, 50.0f, 0.0f }, { 0.0f, -1.0f, 0.0f }));
	CHECK_FALSE(RayToTerrain(data, 64.0f, world, { 100.0f, 50.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }));
	data.SetHoles({ 50.0f, 50.0f }, 3.0f, true);
	CHECK_FALSE(RayToTerrain(data, 64.0f, world, { 118.5f, 50.0f, 18.5f }, { 0.0f, -1.0f, 0.0f }));
	CHECK_FALSE(RayToTerrain(data, 64.0f, glm::mat4(0.0f), { 0.0f, 50.0f, 0.0f }, { 0.0f, -1.0f, 0.0f }));
}

TEST_CASE("A terrain stroke works the ground frame by frame, and its patch puts the ground back")
{
	TerrainData data(32);	// 32 m across
	const glm::mat4 world(1.0f);
	BrushSettings brush;
	brush.Radius = 5.0f;
	brush.Strength = 1.0f;

	TerrainStroke stroke;
	stroke.Begin(TerrainTool::Raise, UUID(7), data, 32.0f, world, { 0.0f, 0.0f, 0.0f });
	CHECK(stroke.IsActive());
	for (int frame = 0; frame < 60; frame++)
		stroke.Step(data, 32.0f, world, { 0.0f, 0.0f, 0.0f }, brush, 1.0f / 60.0f);
	// A second at full strength raises the center by the brush's radius in meters.
	CHECK(data.GetHeight(16, 16) == doctest::Approx(5.0f).epsilon(0.01));
	// A frame that took long counts as a tenth of a second at most.
	stroke.Step(data, 32.0f, world, { 0.0f, 0.0f, 0.0f }, brush, 3.0f);
	CHECK(data.GetHeight(16, 16) == doctest::Approx(5.5f).epsilon(0.01));
	std::optional<TerrainPatch> before = stroke.End();
	CHECK_FALSE(stroke.IsActive());
	REQUIRE(before);
	CHECK(before->Entity == UUID(7));
	CHECK(before->Region.MinX == 11);
	CHECK(before->Region.MaxX == 21);

	// Painting and holes in another stroke; the patch of the first puts back only what it covered.
	stroke.Begin(TerrainTool::Paint, UUID(7), data, 32.0f, world, { 10.0f, 0.0f, 10.0f });
	brush.Layer = 2;
	stroke.Step(data, 32.0f, world, { 10.0f, 0.0f, 10.0f }, brush, 0.1f);
	CHECK(data.GetWeight(26, 26, 2) > 200);
	REQUIRE(stroke.End());
	stroke.Begin(TerrainTool::Holes, UUID(7), data, 32.0f, world, { -10.0f, 0.0f, -10.0f });
	stroke.Step(data, 32.0f, world, { -10.0f, 0.0f, -10.0f }, brush, 0.016f);
	std::optional<TerrainPatch> holes = stroke.End();
	REQUIRE(holes);
	CHECK(data.IsHole(6, 6));
	const TerrainPatch after = TerrainPatch::Capture(UUID(7), data, before->Region);
	before->Apply(data);
	CHECK(data.GetHeight(16, 16) == 0.0f);
	CHECK(data.GetWeight(26, 26, 2) > 200);
	CHECK(data.IsHole(6, 6));
	holes->Apply(data);
	CHECK_FALSE(data.IsHole(6, 6));
	after.Apply(data);
	CHECK(data.GetHeight(16, 16) == doctest::Approx(5.5f).epsilon(0.01));

	// Flatten levels to the height where the stroke began; a stroke that changes nothing has no patch.
	stroke.Begin(TerrainTool::Flatten, UUID(7), data, 32.0f, world, { -14.0f, 0.0f, 14.0f });
	for (int frame = 0; frame < 60; frame++)
		stroke.Step(data, 32.0f, world, { 0.0f, 0.0f, 0.0f }, brush, 1.0f / 60.0f);
	CHECK(data.GetHeight(16, 16) == doctest::Approx(0.0f).epsilon(0.01));
	REQUIRE(stroke.End());
	stroke.Begin(TerrainTool::Smooth, UUID(7), data, 32.0f, world, { 500.0f, 0.0f, 0.0f });
	stroke.Step(data, 32.0f, world, { 500.0f, 0.0f, 0.0f }, brush, 0.016f);
	CHECK_FALSE(stroke.End());

	// A patch that no longer fits the grid is left alone.
	TerrainData smaller(16);
	before->Apply(smaller);
	CHECK(smaller.GetHeight(8, 8) == 0.0f);
}
