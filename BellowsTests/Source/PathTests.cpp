#include <doctest/doctest.h>

#include "Bellows/Scene/Entity.h"
#include "Bellows/Scene/PathCurve.h"
#include "Bellows/Scene/PathSystem.h"
#include "Bellows/Scene/Scene.h"
#include "Bellows/Scene/SceneSerializer.h"

#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <cmath>
#include <limits>
#include <vector>

using namespace Bellows;

namespace {

	PathPoint Smooth(float x, float y, float z) { return PathPoint { { x, y, z } }; }

	bool Near(const glm::vec3& a, const glm::vec3& b, float tolerance = 1e-4f)
	{
		return glm::length(a - b) <= tolerance;
	}

}

TEST_CASE("PathCurve: a straight line is exact")
{
	const PathCurve curve({ Smooth(0, 0, 0), Smooth(10, 0, 0) }, false);
	CHECK(curve.GetSegmentCount() == 1);
	CHECK(curve.GetLength() == doctest::Approx(10.0f).epsilon(1e-5));
	for (float d : { 0.0f, 2.5f, 5.0f, 9.0f, 10.0f })
	{
		const PathSample s = curve.SampleAtDistance(d);
		CHECK(Near(s.Position, { d, 0, 0 }));
		CHECK(Near(s.Direction, { 1, 0, 0 }));
		CHECK(s.Distance == doctest::Approx(d));
	}
	// An open path clamps to its ends.
	CHECK(Near(curve.SampleAtDistance(-3.0f).Position, { 0, 0, 0 }));
	CHECK(Near(curve.SampleAtDistance(25.0f).Position, { 10, 0, 0 }));
	CHECK(curve.SampleAtDistance(25.0f).Distance == doctest::Approx(10.0f));
}

TEST_CASE("PathCurve: smooth points are passed through, in order")
{
	const std::vector<PathPoint> points { Smooth(0, 0, 0), Smooth(4, 0, 3), Smooth(9, 1, 1), Smooth(12, 0, -6) };
	const PathCurve curve(points, false);
	REQUIRE(curve.GetSegmentCount() == 3);
	float previous = -1.0f;
	for (size_t i = 0; i < points.size(); i++)
	{
		const float d = curve.GetPointDistance(i);
		CHECK(d > previous);
		previous = d;
		CHECK(Near(curve.SampleAtDistance(d).Position, points[i].Position, 1e-3f));
	}
	CHECK(curve.GetPointDistance(3) == doctest::Approx(curve.GetLength()));
	// Longer than the straight lines between the points, but not by much: the curve doesn't loop out.
	float chords = 0.0f;
	for (size_t i = 1; i < points.size(); i++)
		chords += glm::length(points[i].Position - points[i - 1].Position);
	CHECK(curve.GetLength() >= chords);
	CHECK(curve.GetLength() < chords * 1.15f);
}

TEST_CASE("PathCurve: the direction is smooth at a smooth point")
{
	const PathCurve curve({ Smooth(0, 0, 0), Smooth(5, 0, 5), Smooth(10, 0, 0) }, false);
	const float d = curve.GetPointDistance(1);
	const glm::vec3 before = curve.SampleAtDistance(d - 0.01f).Direction;
	const glm::vec3 after = curve.SampleAtDistance(d + 0.01f).Direction;
	CHECK(glm::dot(before, after) > 0.999f);
	// At the middle point it runs along the line between its neighbors.
	CHECK(Near(curve.SampleAtDistance(d).Direction, { 1, 0, 0 }, 1e-3f));
}

TEST_CASE("PathCurve: uneven spacing does not overshoot")
{
	// A point close to the next one: the curve must not swing past the far point.
	const PathCurve curve({ Smooth(0, 0, 0), Smooth(100, 0, 0), Smooth(101, 0, 1), Smooth(101, 0, 100) }, false);
	for (float d = 0.0f; d <= curve.GetLength(); d += 0.25f)
	{
		const glm::vec3 p = curve.SampleAtDistance(d).Position;
		CHECK(p.x <= 101.5f);
		CHECK(p.z >= -0.5f);
	}
}

TEST_CASE("PathCurve: a closed circle of points")
{
	// Eight points on a circle of radius 10: a closed path wraps and comes close to the circle.
	std::vector<PathPoint> points;
	for (int i = 0; i < 8; i++)
	{
		const float a = float(i) * glm::two_pi<float>() / 8.0f;
		points.push_back(Smooth(10.0f * std::cos(a), 0.0f, 10.0f * std::sin(a)));
	}
	const PathCurve curve(points, true);
	CHECK(curve.IsClosed());
	CHECK(curve.GetSegmentCount() == 8);
	CHECK(curve.GetLength() == doctest::Approx(glm::two_pi<float>() * 10.0f).epsilon(0.01));
	for (float d = 0.0f; d < curve.GetLength(); d += 1.0f)
		CHECK(glm::length(curve.SampleAtDistance(d).Position) == doctest::Approx(10.0f).epsilon(0.02));

	// Wrapping: past the end comes round to the start, and negative distances count back from the end.
	const float length = curve.GetLength();
	CHECK(Near(curve.SampleAtDistance(length + 3.0f).Position, curve.SampleAtDistance(3.0f).Position, 1e-3f));
	CHECK(Near(curve.SampleAtDistance(-2.0f).Position, curve.SampleAtDistance(length - 2.0f).Position, 1e-3f));
	CHECK(curve.SampleAtDistance(length * 3.5f).Distance == doctest::Approx(length * 0.5f).epsilon(1e-4));
	// Smooth across the seam.
	CHECK(glm::dot(curve.SampleAtDistance(-0.01f).Direction, curve.SampleAtDistance(0.01f).Direction) > 0.999f);
}

TEST_CASE("PathCurve: Bezier points use their own handles")
{
	// A quarter circle by the usual Bezier handle length (0.5523 of the radius).
	const float k = 0.5523f * 10.0f;
	PathPoint a { { 10, 0, 0 }, PathPointMode::Bezier, { 0, 0, 0 }, { 0, 0, k } };
	PathPoint b { { 0, 0, 10 }, PathPointMode::Bezier, { k, 0, 0 }, { 0, 0, 0 } };
	const PathCurve curve({ a, b }, false);
	CHECK(curve.GetLength() == doctest::Approx(glm::half_pi<float>() * 10.0f).epsilon(0.002));
	for (float d = 0.0f; d <= curve.GetLength(); d += 0.5f)
		CHECK(glm::length(curve.SampleAtDistance(d).Position) == doctest::Approx(10.0f).epsilon(0.002));
	CHECK(Near(curve.SampleAtDistance(0.0f).Direction, { 0, 0, 1 }, 1e-3f));
	CHECK(Near(curve.SampleAtDistance(curve.GetLength()).Direction, { -1, 0, 0 }, 1e-3f));

	// A Bezier point with no handles is a sharp corner between straight lines.
	PathPoint corner { { 5, 0, 0 }, PathPointMode::Bezier };
	PathPoint start { { 0, 0, 0 }, PathPointMode::Bezier };
	PathPoint end { { 5, 0, 5 }, PathPointMode::Bezier };
	const PathCurve sharp({ start, corner, end }, false);
	CHECK(sharp.GetLength() == doctest::Approx(10.0f).epsilon(1e-4));
	CHECK(Near(sharp.SampleAtDistance(2.5f).Position, { 2.5f, 0, 0 }, 1e-3f));
	CHECK(Near(sharp.SampleAtDistance(7.5f).Position, { 5, 0, 2.5f }, 1e-3f));
	CHECK(Near(sharp.SampleAtDistance(4.9f).Direction, { 1, 0, 0 }, 1e-3f));
	CHECK(Near(sharp.SampleAtDistance(5.1f).Direction, { 0, 0, 1 }, 1e-3f));
}

TEST_CASE("PathCurve: switching a point to Bezier keeps its shape")
{
	std::vector<PathPoint> points { Smooth(0, 0, 0), Smooth(3, 2, 4), Smooth(8, 0, 1), Smooth(9, 3, -5) };
	const PathCurve before(points, false);
	for (size_t i = 0; i < points.size(); i++)
	{
		glm::vec3 in, out;
		PathCurve::GetSmoothHandles(points, false, i, in, out);
		points[i].Mode = PathPointMode::Bezier;
		points[i].InHandle = in;
		points[i].OutHandle = out;
	}
	const PathCurve after(points, false);
	CHECK(after.GetLength() == doctest::Approx(before.GetLength()));
	for (float d = 0.0f; d <= before.GetLength(); d += 0.5f)
		CHECK(Near(after.SampleAtDistance(d).Position, before.SampleAtDistance(d).Position));
}

TEST_CASE("PathCurve: nearest distance")
{
	const PathCurve line({ Smooth(0, 0, 0), Smooth(10, 0, 0) }, false);
	CHECK(line.GetNearestDistance({ 3, 5, 0 }) == doctest::Approx(3.0f).epsilon(1e-4));
	CHECK(line.GetNearestDistance({ -4, 0, 2 }) == doctest::Approx(0.0f));
	CHECK(line.GetNearestDistance({ 40, 0, 0 }) == doctest::Approx(10.0f));

	std::vector<PathPoint> points;
	for (int i = 0; i < 12; i++)
	{
		const float a = float(i) * glm::two_pi<float>() / 12.0f;
		points.push_back(Smooth(10.0f * std::cos(a), 0.0f, 10.0f * std::sin(a)));
	}
	const PathCurve circle(points, true);
	// Every sample's position finds its own distance back.
	for (float d = 0.5f; d < circle.GetLength(); d += 2.0f)
	{
		const glm::vec3 p = circle.SampleAtDistance(d).Position;
		CHECK(circle.GetNearestDistance(p * 1.3f) == doctest::Approx(d).epsilon(0.01));
	}
}

TEST_CASE("PathCurve: too few points and bad numbers")
{
	const PathCurve empty({}, false);
	CHECK(empty.GetLength() == 0.0f);
	CHECK(Near(empty.SampleAtDistance(5.0f).Position, { 0, 0, 0 }));
	CHECK(empty.GetNearestDistance({ 1, 2, 3 }) == 0.0f);

	const PathCurve one({ Smooth(1, 2, 3) }, true);
	CHECK(!one.IsClosed());
	CHECK(one.GetLength() == 0.0f);
	CHECK(Near(one.SampleAtDistance(5.0f).Position, { 1, 2, 3 }));

	// Two points at the same place: no length, no NaN.
	const PathCurve same({ Smooth(1, 1, 1), Smooth(1, 1, 1) }, true);
	CHECK(same.GetLength() == 0.0f);
	const PathSample s = same.SampleAtDistance(3.0f);
	CHECK(std::isfinite(s.Direction.x));
	CHECK(Near(s.Position, { 1, 1, 1 }));

	// NaN and infinite positions and distances never spread NaN.
	const float nan = std::numeric_limits<float>::quiet_NaN();
	const float inf = std::numeric_limits<float>::infinity();
	const PathCurve bad({ Smooth(0, 0, 0), Smooth(nan, 0, 0), Smooth(inf, 2, 0), Smooth(5, 0, 0) }, false);
	CHECK(std::isfinite(bad.GetLength()));
	const PathSample b = bad.SampleAtDistance(nan);
	CHECK(std::isfinite(b.Position.x));
	CHECK(std::isfinite(bad.SampleAtDistance(inf).Position.x));
	CHECK(std::isfinite(bad.GetNearestDistance({ nan, 0, 0 })));

	// More points than the limit are cut off at the limit.
	std::vector<PathPoint> many(PathCurve::c_MaxPoints + 10);
	for (size_t i = 0; i < many.size(); i++)
		many[i].Position = { float(i), 0, 0 };
	const PathCurve capped(many, false);
	CHECK(capped.GetSegmentCount() == PathCurve::c_MaxPoints - 1);
	CHECK(capped.GetLength() == doctest::Approx(float(PathCurve::c_MaxPoints - 1)));
}

TEST_CASE("PathSystem: a follower loops, ping-pongs and stops")
{
	PathFollowerComponent follower;
	follower.Speed = 3.0f;

	SUBCASE("loop")
	{
		follower.EndMode = PathEndMode::Loop;
		CHECK_FALSE(PathSystem::Step(follower, 10.0f, 1.0f));
		CHECK(follower.RuntimeDistance == doctest::Approx(3.0f));
		CHECK_FALSE(PathSystem::Step(follower, 10.0f, 2.0f));
		CHECK(follower.RuntimeDistance == doctest::Approx(9.0f));
		CHECK(PathSystem::Step(follower, 10.0f, 1.0f));		// 12 m: round to 2 m, one lap
		CHECK(follower.RuntimeDistance == doctest::Approx(2.0f));
		follower.Speed = -3.0f;								// Backward past the start comes round from the end
		CHECK(PathSystem::Step(follower, 10.0f, 1.0f));
		CHECK(follower.RuntimeDistance == doctest::Approx(9.0f));
	}

	SUBCASE("ping-pong")
	{
		follower.EndMode = PathEndMode::PingPong;
		follower.StartDistance = 8.0f;
		CHECK(PathSystem::Step(follower, 10.0f, 1.0f));		// 11 m: turned at the end, back at 9
		CHECK(follower.RuntimeDistance == doctest::Approx(9.0f));
		CHECK(follower.RuntimeBackward);
		CHECK_FALSE(PathSystem::Step(follower, 10.0f, 2.0f));
		CHECK(follower.RuntimeDistance == doctest::Approx(3.0f));
		CHECK(PathSystem::Step(follower, 10.0f, 2.0f));		// Past the start: turned again, at 3
		CHECK(follower.RuntimeDistance == doctest::Approx(3.0f));
		CHECK_FALSE(follower.RuntimeBackward);
		// A huge step passes both ends several times and still lands on the path, going the right way:
		// 3 + 3 * 13 = 42 m along a 20 m round trip is 2 m into the third trip, going forward.
		CHECK(PathSystem::Step(follower, 10.0f, 13.0f));
		CHECK(follower.RuntimeDistance == doctest::Approx(2.0f).epsilon(1e-4));
		CHECK_FALSE(follower.RuntimeBackward);
	}

	SUBCASE("stop")
	{
		follower.EndMode = PathEndMode::Stop;
		CHECK_FALSE(PathSystem::Step(follower, 10.0f, 2.0f));
		CHECK(follower.Playing);
		CHECK(PathSystem::Step(follower, 10.0f, 2.0f));
		CHECK(follower.RuntimeDistance == doctest::Approx(10.0f));
		CHECK_FALSE(follower.Playing);
		CHECK_FALSE(PathSystem::Step(follower, 10.0f, 2.0f));	// Stopped: stays, says nothing more
		CHECK(follower.RuntimeDistance == doctest::Approx(10.0f));
		// Played backward from the end, it stops at the start; starting at 0 going forward doesn't stop it.
		follower.Playing = true;
		follower.Speed = -4.0f;
		CHECK_FALSE(PathSystem::Step(follower, 10.0f, 2.0f));
		CHECK(PathSystem::Step(follower, 10.0f, 2.0f));
		CHECK(follower.RuntimeDistance == doctest::Approx(0.0f));
		follower.Playing = true;
		follower.Speed = 1.0f;
		CHECK_FALSE(PathSystem::Step(follower, 10.0f, 0.5f));
		CHECK(follower.RuntimeDistance == doctest::Approx(0.5f));
	}

	SUBCASE("start distance, paused, no length and bad numbers")
	{
		follower.StartDistance = 25.0f;
		follower.Playing = false;
		CHECK_FALSE(PathSystem::Step(follower, 10.0f, 1.0f));
		CHECK(follower.RuntimeDistance == doctest::Approx(10.0f));	// Clamped onto the path, not moved
		follower.Playing = true;
		CHECK_FALSE(PathSystem::Step(follower, 0.0f, 1.0f));
		CHECK(follower.RuntimeDistance == 0.0f);
		follower.Speed = std::numeric_limits<float>::quiet_NaN();
		CHECK_FALSE(PathSystem::Step(follower, 10.0f, 1.0f));
		CHECK(follower.Speed == PathFollowerComponent().Speed);		// Clamped back to the default
		CHECK(std::isfinite(follower.RuntimeDistance));
		CHECK_FALSE(PathSystem::Step(follower, 10.0f, std::numeric_limits<float>::infinity()));
		CHECK(std::isfinite(follower.RuntimeDistance));
	}
}

TEST_CASE("PathSystem: facing along the path")
{
	PathSample sample;
	sample.Position = { 1, 0, 0 };
	sample.Direction = { 1, 0, 0 };
	const glm::mat4 world = glm::translate(glm::mat4(1.0f), glm::vec3(0, 5, 0));

	const PathSystem::Placement none = PathSystem::Place(sample, world, PathFacing::None, false);
	CHECK(Near(none.Position, { 1, 5, 0 }));
	CHECK_FALSE(none.Rotation.has_value());

	// 3D: forward (-Z) points along +X, up stays up; backward faces the other way.
	const PathSystem::Placement forward = PathSystem::Place(sample, world, PathFacing::Forward3D, false);
	REQUIRE(forward.Rotation);
	CHECK(Near(*forward.Rotation * glm::vec3(0, 0, -1), { 1, 0, 0 }, 1e-4f));
	CHECK(Near(*forward.Rotation * glm::vec3(0, 1, 0), { 0, 1, 0 }, 1e-4f));
	const PathSystem::Placement back = PathSystem::Place(sample, world, PathFacing::Forward3D, true);
	CHECK(Near(*back.Rotation * glm::vec3(0, 0, -1), { -1, 0, 0 }, 1e-4f));

	// Straight up still gives a turn, with no NaN.
	sample.Direction = { 0, 1, 0 };
	const PathSystem::Placement up = PathSystem::Place(sample, world, PathFacing::Forward3D, false);
	REQUIRE(up.Rotation);
	CHECK(Near(*up.Rotation * glm::vec3(0, 0, -1), { 0, 1, 0 }, 1e-4f));

	// 2D: turned around Z only, its right (+X) along the path.
	sample.Direction = glm::normalize(glm::vec3(1, 1, 0));
	const PathSystem::Placement flat = PathSystem::Place(sample, world, PathFacing::Forward2D, false);
	REQUIRE(flat.Rotation);
	CHECK(Near(*flat.Rotation * glm::vec3(1, 0, 0), sample.Direction, 1e-4f));
	CHECK(Near(*flat.Rotation * glm::vec3(0, 0, 1), { 0, 0, 1 }, 1e-4f));
}

TEST_CASE("Path Follower: moves along a path in play, in world meters")
{
	Ref<Scene> edited = CreateRef<Scene>("Paths");
	Entity pathEntity = edited->CreateEntity("Track");
	pathEntity.GetTransform().Translation = { 0, 1, 0 };
	PathComponent& path = pathEntity.AddComponent<PathComponent>();
	path.Points = { Smooth(0, 0, 0), Smooth(10, 0, 0) };

	Entity cart = edited->CreateEntity("Cart");
	cart.GetTransform().Scale = glm::vec3(2.0f);
	PathFollowerComponent& follower = cart.AddComponent<PathFollowerComponent>();
	follower.Path = pathEntity.GetUUID();
	follower.Speed = 4.0f;
	follower.EndMode = PathEndMode::Stop;
	follower.StartDistance = 1.0f;

	Ref<Scene> game = Scene::Copy(edited);
	game->OnRuntimeStart();
	Entity gameCart = game->TryGetEntityByUUID(cart.GetUUID());
	REQUIRE(gameCart);
	game->OnUpdateRuntime(Timestep(0.5f));
	CHECK(Near(game->GetWorldPosition(gameCart), { 3, 1, 0 }, 1e-3f));
	// Facing forward_3d: its forward along +X; its scale kept.
	const glm::quat turn = glm::quat_cast(glm::mat3(game->GetWorldTransform(gameCart)) / 2.0f);
	CHECK(Near(turn * glm::vec3(0, 0, -1), { 1, 0, 0 }, 1e-3f));
	CHECK(glm::length(glm::vec3(game->GetWorldTransform(gameCart)[0])) == doctest::Approx(2.0f));

	// Scaling the path doubles its length in the world, not the follower's speed.
	game->TryGetEntityByUUID(pathEntity.GetUUID()).GetTransform().Scale = glm::vec3(2.0f);
	game->OnUpdateRuntime(Timestep(0.5f));
	CHECK(Near(game->GetWorldPosition(gameCart), { 5, 1, 0 }, 1e-3f));
	for (int i = 0; i < 10; i++)
		game->OnUpdateRuntime(Timestep(0.5f));
	CHECK(Near(game->GetWorldPosition(gameCart), { 20, 1, 0 }, 1e-3f));
	CHECK_FALSE(gameCart.GetComponent<PathFollowerComponent>().Playing);

	// A follower whose path is gone, or a path on its own entity, stays where it is.
	PathFollowerComponent& stray = game->CreateEntity("Stray").AddComponent<PathFollowerComponent>();
	stray.Path = 12345;
	game->OnUpdateRuntime(Timestep(0.5f));
	CHECK(stray.RuntimeDistance == 0.0f);

	// A path under its own follower would move with it and be chased forever: the follower stays put.
	Entity chaser = game->CreateEntity("Chaser");
	Entity ownTrack = game->CreateEntity("Own Track");
	game->SetParent(ownTrack, chaser);
	ownTrack.AddComponent<PathComponent>().Points = { Smooth(0, 0, 0), Smooth(10, 0, 0) };
	PathFollowerComponent& chasing = chaser.AddComponent<PathFollowerComponent>();
	chasing.Path = ownTrack.GetUUID();
	chasing.StartDistance = 5.0f;
	for (int i = 0; i < 5; i++)
		game->OnUpdateRuntime(Timestep(0.5f));
	CHECK(Near(game->GetWorldPosition(chaser), { 0, 0, 0 }));
	CHECK_FALSE(chasing.RuntimeStarted);
	game->OnRuntimeStop();

	// The edited scene never moved.
	CHECK(Near(edited->GetWorldPosition(cart), { 0, 0, 0 }));
}

TEST_CASE("Path and Path Follower: saved, loaded and copied")
{
	Scene scene("Paths");
	Entity rig = scene.CreateEntity("Rig");
	Entity pathEntity = scene.CreateEntity("Track");
	scene.SetParent(pathEntity, rig);
	PathComponent& path = pathEntity.AddComponent<PathComponent>();
	path.Points = { Smooth(0, 0, 0), PathPoint { { 4, 0, 2 }, PathPointMode::Bezier, { -1, 0, 0 }, { 1, 0, 0.5f } }, Smooth(8, 1, 0) };
	path.Closed = true;
	Entity cart = scene.CreateEntity("Cart");
	scene.SetParent(cart, rig);
	PathFollowerComponent& follower = cart.AddComponent<PathFollowerComponent>();
	follower.Path = pathEntity.GetUUID();
	follower.Speed = -1.5f;
	follower.EndMode = PathEndMode::PingPong;
	follower.Facing = PathFacing::Forward2D;
	follower.StartDistance = 2.0f;
	follower.Playing = false;

	const Json json = SceneSerializer::SerializeToJson(scene);
	Scene loaded("Loaded");
	REQUIRE(SceneSerializer::DeserializeFromJson(loaded, json));
	Entity loadedPath = loaded.TryGetEntityByUUID(pathEntity.GetUUID());
	REQUIRE(loadedPath);
	const PathComponent& readPath = loadedPath.GetComponent<PathComponent>();
	CHECK(readPath.Points == path.Points);
	CHECK(readPath.Closed);
	Entity loadedCart = loaded.TryGetEntityByUUID(cart.GetUUID());
	REQUIRE(loadedCart);
	const PathFollowerComponent& read = loadedCart.GetComponent<PathFollowerComponent>();
	CHECK(read.Path == pathEntity.GetUUID());
	CHECK(read.Speed == -1.5f);
	CHECK(read.EndMode == PathEndMode::PingPong);
	CHECK(read.Facing == PathFacing::Forward2D);
	CHECK(read.StartDistance == 2.0f);
	CHECK_FALSE(read.Playing);
	CHECK(SceneSerializer::SerializeToJson(loaded)["Entities"].dump() == json["Entities"].dump());

	// A smooth point saves no handles: they come from its neighbors.
	for (const Json& entity : json["Entities"])
	{
		if (entity.contains("Path"))
		{
			CHECK_FALSE(entity["Path"]["Points"][0].contains("In"));
			CHECK(entity["Path"]["Points"][1].contains("In"));
		}
	}

	// A copy of the whole rig follows the copy's path.
	Entity rigCopy = scene.DuplicateEntity(rig);
	Entity cartCopy, pathCopy;
	for (Entity child : rigCopy.GetChildren())
		(child.GetName() == "Cart" ? cartCopy : pathCopy) = child;
	REQUIRE(cartCopy);
	REQUIRE(pathCopy);
	CHECK(cartCopy.GetComponent<PathFollowerComponent>().Path == pathCopy.GetUUID());

	// Damaged values load as defaults; too many points are cut at the limit; bad entries are skipped.
	Json broken = json;
	for (Json& entity : broken["Entities"])
	{
		if (entity.contains("PathFollower"))
		{
			entity["PathFollower"]["EndMode"] = "sideways";
			entity["PathFollower"]["Facing"] = 7;
			entity["PathFollower"]["Speed"] = "fast";
		}
		if (entity.contains("Path"))
		{
			Json points = Json::array();
			points.push_back(42);
			for (size_t i = 0; i < PathComponent::MaxPoints + 5; i++)
				points.push_back(Json { { "Position", { float(i), 0, 0 } } });
			entity["Path"]["Points"] = points;
		}
	}
	Scene fixed("Fixed");
	REQUIRE(SceneSerializer::DeserializeFromJson(fixed, broken));
	Entity fixedCart = fixed.TryGetEntityByUUID(cart.GetUUID());
	REQUIRE(fixedCart);
	const PathFollowerComponent& defaults = fixedCart.GetComponent<PathFollowerComponent>();
	CHECK(defaults.EndMode == PathFollowerComponent().EndMode);
	CHECK(defaults.Facing == PathFollowerComponent().Facing);
	CHECK(defaults.Speed == PathFollowerComponent().Speed);
	CHECK(fixed.TryGetEntityByUUID(pathEntity.GetUUID()).GetComponent<PathComponent>().Points.size() == PathComponent::MaxPoints);
}
