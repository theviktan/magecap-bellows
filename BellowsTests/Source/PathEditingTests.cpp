#include <doctest/doctest.h>

#include "PathEditing.h"

#include "Bellows/Scene/PathSystem.h"

#include <glm/gtc/matrix_transform.hpp>

#include <optional>
#include <vector>

using namespace Bellows;

namespace {

	bool Near(const glm::vec3& a, const glm::vec3& b, float tolerance = 1e-4f) { return glm::length(a - b) <= tolerance; }
	bool Near(const glm::vec2& a, const glm::vec2& b, float tolerance = 1e-3f) { return glm::length(a - b) <= tolerance; }

}

TEST_CASE("PathEditing: points on screen and picking")
{
	// A camera at z = 10 looking down -Z, 90 degrees up and down, on a 200 by 100 viewport at (50, 20).
	const glm::mat4 view = glm::lookAtRH(glm::vec3(0, 0, 10), glm::vec3(0, 0, 0), glm::vec3(0, 1, 0));
	const glm::mat4 projection = glm::perspectiveRH_ZO(glm::radians(90.0f), 2.0f, 0.1f, 100.0f);
	const glm::mat4 viewProjection = projection * view;
	const glm::vec2 position(50, 20), size(200, 100);

	CHECK(Near(*PathEditing::WorldToScreen({ 0, 0, 0 }, viewProjection, position, size), { 150, 70 }));
	// 10 m up at 10 m away is the top edge; the screen's Y runs down.
	CHECK(Near(*PathEditing::WorldToScreen({ 0, 10, 0 }, viewProjection, position, size), { 150, 20 }));
	CHECK_FALSE(PathEditing::WorldToScreen({ 0, 0, 20 }, viewProjection, position, size).has_value());

	const std::vector<std::optional<glm::vec2>> points { glm::vec2(10, 10), std::nullopt, glm::vec2(30, 10), glm::vec2(30, 10) };
	CHECK(PathEditing::PickPoint(points, { 12, 11 }, 8.0f) == 0u);
	CHECK(PathEditing::PickPoint(points, { 29, 10 }, 8.0f) == 3u);		// Two at one place: the later
	CHECK_FALSE(PathEditing::PickPoint(points, { 20, 30 }, 8.0f).has_value());
}

TEST_CASE("PathEditing: new points go on the plane through the last point")
{
	PathComponent path;
	path.Points = { PathPoint { { 0, 0, 0 } }, PathPoint { { 4, 2, 0 } } };
	const glm::mat4 world = glm::translate(glm::mat4(1.0f), glm::vec3(10, 0, 0));
	// A ray straight down from above (12, 50, 3) meets the ground plane at the last point's height (2).
	const auto hit = PathEditing::NewPointPosition(path, world, { 12, 50, 3 }, { 0, -1, 0 }, { 0, 1, 0 });
	REQUIRE(hit);
	CHECK(Near(*hit, { 12, 2, 3 }));
	// A ray along the plane, or away from it, finds nothing.
	CHECK_FALSE(PathEditing::NewPointPosition(path, world, { 0, 5, 0 }, { 1, 0, 0 }, { 0, 1, 0 }).has_value());
	CHECK_FALSE(PathEditing::NewPointPosition(path, world, { 0, 5, 0 }, { 0, 1, 0 }, { 0, 1, 0 }).has_value());

	CHECK(PathEditing::AppendPoint(path, { 6, 2, 3 }) == 2u);
	CHECK(path.Points.size() == 3);
	CHECK(path.Points[2].Mode == PathPointMode::Smooth);
	path.Points.resize(PathComponent::MaxPoints);
	CHECK_FALSE(PathEditing::AppendPoint(path, { 0, 0, 0 }).has_value());
}

TEST_CASE("PathEditing: inserting and removing points")
{
	PathComponent path;
	path.Points = { PathPoint { { 0, 0, 0 } }, PathPoint { { 10, 0, 0 } } };

	// Between two points: halfway along the curve, on the line already drawn.
	REQUIRE(PathEditing::InsertPointAfter(path, 0) == 1u);
	CHECK(path.Points.size() == 3);
	CHECK(Near(path.Points[1].Position, { 5, 0, 0 }, 1e-3f));
	// After the last of an open path: on past it by its last segment.
	REQUIRE(PathEditing::InsertPointAfter(path, 2) == 3u);
	CHECK(Near(path.Points[3].Position, { 15, 0, 0 }, 1e-3f));
	// After the last of a closed path: halfway along the closing segment.
	path.Points = { PathPoint { { 0, 0, 0 } }, PathPoint { { 10, 0, 0 } }, PathPoint { { 10, 0, 10 } } };
	path.Closed = true;
	const PathCurve closedBefore = PathSystem::GetCurve(path);
	REQUIRE(PathEditing::InsertPointAfter(path, 2) == 3u);
	const float halfway = (closedBefore.GetPointDistance(2) + closedBefore.GetLength()) * 0.5f;
	CHECK(Near(path.Points[3].Position, closedBefore.SampleAtDistance(halfway).Position, 1e-3f));
	CHECK_FALSE(PathEditing::InsertPointAfter(path, 9).has_value());

	// One point: two meters along +X.
	PathComponent single;
	single.Points = { PathPoint { { 1, 1, 1 } } };
	REQUIRE(PathEditing::InsertPointAfter(single, 0) == 1u);
	CHECK(Near(single.Points[1].Position, { 3, 1, 1 }));

	// Removing keeps at least two.
	CHECK(PathEditing::RemovePoint(path, 0));
	CHECK(path.Points.size() == 3);
	CHECK(PathEditing::RemovePoint(path, 2));
	CHECK_FALSE(PathEditing::RemovePoint(path, 0));
	CHECK_FALSE(PathEditing::RemovePoint(path, 7));
	CHECK(path.Points.size() == 2);
}

TEST_CASE("PathEditing: switching a point to Bezier keeps the shape")
{
	PathComponent path;
	path.Points = { PathPoint { { 0, 0, 0 } }, PathPoint { { 4, 0, 3 } }, PathPoint { { 9, 1, 1 } } };
	const PathCurve before = PathSystem::GetCurve(path);
	PathEditing::SetPointMode(path, 1, PathPointMode::Bezier);
	CHECK(path.Points[1].Mode == PathPointMode::Bezier);
	CHECK(glm::length(path.Points[1].OutHandle) > 0.1f);
	const PathCurve& after = PathSystem::GetCurve(path);
	for (float d = 0.0f; d <= before.GetLength(); d += 0.5f)
		CHECK(Near(after.SampleAtDistance(d).Position, before.SampleAtDistance(d).Position));
	// Back to Smooth, the handles stop mattering.
	path.Points[1].OutHandle = { 0, 50, 0 };
	PathEditing::SetPointMode(path, 1, PathPointMode::Smooth);
	CHECK(PathSystem::GetCurve(path).GetLength() == doctest::Approx(before.GetLength()));
	PathEditing::SetPointMode(path, 9, PathPointMode::Bezier);		// No such point: nothing happens

	const std::vector<glm::vec3> line = PathEditing::CurvePolyline(before, 8);
	CHECK(line.size() == before.GetSegmentCount() * 8 + 1);
	CHECK(Near(line.front(), { 0, 0, 0 }));
	CHECK(Near(line.back(), { 9, 1, 1 }));
	CHECK(PathEditing::CurvePolyline(PathCurve(), 8).empty());
}

TEST_CASE("PathEditing: snapping points onto the ground")
{
	PathComponent path;
	path.Points = { PathPoint { { 0, 5, 0 } }, PathPoint { { 10, -3, 0 }, PathPointMode::Bezier, { -1, 2, 0 }, { 1, 0, 0 } }, PathPoint { { 50, 0, 0 } } };
	// The path entity sits 2 m up; the ground is a slope, height = x / 10, and stops at x = 20.
	const glm::mat4 world = glm::translate(glm::mat4(1.0f), glm::vec3(0, 2, 0));
	const auto ground = [](float x, float) -> std::optional<float> { return x <= 20.0f ? std::optional<float>(x / 10.0f) : std::nullopt; };
	CHECK(PathEditing::SnapPointsToGround(path, world, ground) == 2);
	CHECK(Near(path.Points[0].Position, { 0, -2, 0 }));		// World height 0, in the path's space 2 m lower
	CHECK(Near(path.Points[1].Position, { 10, -1, 0 }));
	CHECK(Near(path.Points[1].InHandle, { -1, 2, 0 }));		// Handles keep their shape
	CHECK(Near(path.Points[2].Position, { 50, 0, 0 }));		// No ground there: it stays
	CHECK(PathEditing::SnapPointsToGround(path, world, ground) == 0);	// Already on the ground
}
