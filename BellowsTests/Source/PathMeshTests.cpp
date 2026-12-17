#include <doctest/doctest.h>

#include "Bellows/Physics/PhysicsWorld.h"
#include "Bellows/Scene/Entity.h"
#include "Bellows/Scene/PathMeshBuilder.h"
#include "Bellows/Scene/Scene.h"
#include "Bellows/Scene/SceneSerializer.h"

#include <glm/gtc/constants.hpp>

#include <cmath>
#include <limits>
#include <vector>

using namespace Bellows;

namespace {

	bool Near(const glm::vec3& a, const glm::vec3& b, float tolerance = 1e-4f) { return glm::length(a - b) <= tolerance; }

	PathCurve Line(float length)
	{
		return PathCurve({ PathPoint { { 0, 0, 0 } }, PathPoint { { length, 0, 0 } } }, false);
	}

	// Every triangle's face (by its corners' order, counter-clockwise in front) agrees with its vertices' normals.
	void CheckWinding(const PathMeshData& data)
	{
		size_t agreeing = 0, triangles = 0;
		for (size_t i = 0; i + 2 < data.Indices.size(); i += 3)
		{
			const Vertex& a = data.Vertices[data.Indices[i]];
			const Vertex& b = data.Vertices[data.Indices[i + 1]];
			const Vertex& c = data.Vertices[data.Indices[i + 2]];
			const glm::vec3 face = glm::cross(b.Position - a.Position, c.Position - a.Position);
			if (glm::length(face) < 1e-8f)
				continue;
			triangles++;
			if (glm::dot(face, a.Normal + b.Normal + c.Normal) > 0.0f)
				agreeing++;
		}
		CHECK(triangles > 0);
		CHECK(agreeing == triangles);
	}

	// A model 2 m long along Z: a flat plank 1 m wide, facing up.
	Ref<Mesh> Plank()
	{
		std::vector<Vertex> vertices(4);
		vertices[0].Position = { -0.5f, 0, -1 };
		vertices[1].Position = { 0.5f, 0, -1 };
		vertices[2].Position = { 0.5f, 0, 1 };
		vertices[3].Position = { -0.5f, 0, 1 };
		for (Vertex& v : vertices)
		{
			v.Normal = { 0, 1, 0 };
			v.TexCoord = { v.Position.x + 0.5f, v.Position.z * 0.5f + 0.5f };
		}
		// Counter-clockwise seen from above.
		return CreateRef<Mesh>("Plank", vertices, std::vector<uint32_t> { 0, 2, 1, 0, 3, 2 }, std::vector<Submesh> {}, std::vector<Ref<Material>> {});
	}

}

TEST_CASE("PathMeshBuilder: frames along a path")
{
	const PathCurve line = Line(10.0f);
	const PathFrame frame = PathMeshBuilder::FrameAt(line, 4.0f);
	CHECK(Near(frame.Position, { 4, 0, 0 }));
	CHECK(Near(frame.Forward, { 1, 0, 0 }));
	CHECK(Near(frame.Right, { 0, 0, 1 }));		// Facing +X with Y up, the right is +Z
	CHECK(Near(frame.Up, { 0, 1, 0 }));

	// Climbing, the up tilts back but stays level across.
	const PathCurve ramp({ PathPoint { { 0, 0, 0 } }, PathPoint { { 10, 10, 0 } } }, false);
	const PathFrame tilted = PathMeshBuilder::FrameAt(ramp, 3.0f);
	CHECK(Near(tilted.Right, { 0, 0, 1 }));
	CHECK(std::abs(glm::dot(tilted.Up, tilted.Forward)) < 1e-5f);
	CHECK(tilted.Up.y > 0.7f);

	// Straight up: a frame with no NaN.
	const PathCurve shaft({ PathPoint { { 0, 0, 0 } }, PathPoint { { 0, 10, 0 } } }, false);
	const PathFrame upright = PathMeshBuilder::FrameAt(shaft, 5.0f);
	CHECK(std::isfinite(upright.Right.x));
	CHECK(glm::length(upright.Right) == doctest::Approx(1.0f));
}

TEST_CASE("PathMeshBuilder: sample distances keep every point")
{
	// A sharp Bezier corner at 5 m: a sample sits exactly on it so the mesh's corner stays sharp.
	const PathCurve corner({ PathPoint { { 0, 0, 0 }, PathPointMode::Bezier }, PathPoint { { 5, 0, 0 }, PathPointMode::Bezier },
		PathPoint { { 5, 0, 5 }, PathPointMode::Bezier } }, false);
	const std::vector<float> distances = PathMeshBuilder::SampleDistances(corner, 0.3f);
	CHECK(distances.front() == 0.0f);
	CHECK(distances.back() == doctest::Approx(10.0f));
	CHECK(std::find_if(distances.begin(), distances.end(), [](float d) { return std::abs(d - 5.0f) < 1e-4f; }) != distances.end());
	for (size_t i = 1; i < distances.size(); i++)
	{
		CHECK(distances[i] > distances[i - 1]);
		CHECK(distances[i] - distances[i - 1] <= 0.3f + 1e-4f);
	}
	CHECK(PathMeshBuilder::SampleDistances(PathCurve(), 1.0f).empty());
}

TEST_CASE("PathMeshBuilder: a flat strip")
{
	PathMeshSettings settings;
	settings.Shape = PathMeshShape::Strip;
	settings.Width = 4.0f;
	settings.Offset = { 0.0f, 0.0f };
	settings.Spacing = 1.0f;
	settings.TileLength = 2.0f;
	const PathMeshData data = PathMeshBuilder::Extrude(Line(10.0f), settings);
	REQUIRE(data.Error.empty());
	CHECK(data.Vertices.size() == 11 * 2);
	CHECK(data.Indices.size() == 10 * 6);
	REQUIRE(data.Submeshes.size() == 1);
	CHECK(data.Submeshes[0].IndexCount == data.Indices.size());
	for (const Vertex& v : data.Vertices)
	{
		CHECK(std::abs(std::abs(v.Position.z) - 2.0f) < 1e-4f);	// 4 m across
		CHECK(std::abs(v.Position.y) < 1e-5f);
		CHECK(Near(v.Normal, { 0, 1, 0 }));
		CHECK(v.TexCoord.y == doctest::Approx(v.Position.x / 2.0f));	// One texture copy every 2 m
		CHECK(v.Tangent.w != 0.0f);
	}
	CheckWinding(data);

	// The offset lifts it, and moves it across.
	settings.Offset = { 1.0f, 0.5f };
	for (const Vertex& v : PathMeshBuilder::Extrude(Line(10.0f), settings).Vertices)
	{
		CHECK(v.Position.y == doctest::Approx(0.5f));
		CHECK((std::abs(v.Position.z - 3.0f) < 1e-4f || std::abs(v.Position.z + 1.0f) < 1e-4f));
	}
}

TEST_CASE("PathMeshBuilder: a tube, a channel and a custom shape")
{
	PathMeshSettings settings;
	settings.Offset = { 0.0f, 0.0f };
	settings.Spacing = 0.5f;

	SUBCASE("tube")
	{
		settings.Shape = PathMeshShape::Tube;
		settings.Radius = 0.5f;
		settings.Sides = 8;
		const PathMeshData data = PathMeshBuilder::Extrude(Line(4.0f), settings);
		REQUIRE(data.Error.empty());
		CHECK(data.Vertices.size() == 9 * 9);
		for (const Vertex& v : data.Vertices)
		{
			// Sitting on the path: its center 0.5 m up, every vertex 0.5 m from it, facing out.
			const glm::vec3 fromCenter = v.Position - glm::vec3(v.Position.x, 0.5f, 0.0f);
			CHECK(glm::length(fromCenter) == doctest::Approx(0.5f));
			CHECK(glm::dot(glm::normalize(fromCenter), v.Normal) > 0.999f);
		}
		CheckWinding(data);
	}

	SUBCASE("channel")
	{
		settings.Shape = PathMeshShape::Channel;
		settings.Width = 2.0f;
		settings.Depth = 1.0f;
		const PathMeshData data = PathMeshBuilder::Extrude(Line(4.0f), settings);
		REQUIRE(data.Error.empty());
		// Floor up, the sides facing in (the left side, at -Z, faces +Z).
		bool floor = false, left = false, right = false;
		for (const Vertex& v : data.Vertices)
		{
			floor |= Near(v.Normal, { 0, 1, 0 }) && std::abs(v.Position.y) < 1e-5f;
			left |= Near(v.Normal, { 0, 0, 1 }) && std::abs(v.Position.z + 1.0f) < 1e-5f;
			right |= Near(v.Normal, { 0, 0, -1 }) && std::abs(v.Position.z - 1.0f) < 1e-5f;
		}
		CHECK(floor);
		CHECK(left);
		CHECK(right);
		CheckWinding(data);
	}

	SUBCASE("custom: a curb")
	{
		settings.Shape = PathMeshShape::Custom;
		settings.CustomShape = { { -1, 0 }, { -1, 0.2f }, { 1, 0.2f }, { 1, 0 } };
		const PathMeshData data = PathMeshBuilder::Extrude(Line(4.0f), settings);
		REQUIRE(data.Error.empty());
		float top = 0.0f;
		for (const Vertex& v : data.Vertices)
			top = std::max(top, v.Position.y);
		CHECK(top == doctest::Approx(0.2f));
		CheckWinding(data);

		// One point, or all at one place: nothing to sweep, said plainly.
		settings.CustomShape = { { 0, 0 }, { 0, 0 } };
		const PathMeshData empty = PathMeshBuilder::Extrude(Line(4.0f), settings);
		CHECK(empty.Vertices.empty());
		CHECK_FALSE(empty.Error.empty());
	}
}

TEST_CASE("PathMeshBuilder: a closed path's mesh meets itself")
{
	std::vector<PathPoint> points;
	for (int i = 0; i < 6; i++)
	{
		const float a = float(i) * glm::two_pi<float>() / 6.0f;
		points.push_back(PathPoint { { 10.0f * std::cos(a), 0.0f, 10.0f * std::sin(a) } });
	}
	const PathCurve ring(points, true);
	PathMeshSettings settings;
	settings.Offset = { 0.0f, 0.0f };
	const PathMeshData data = PathMeshBuilder::Extrude(ring, settings);
	REQUIRE(data.Error.empty());
	// The last cross-section is the first's, so the seam has no gap.
	CHECK(Near(data.Vertices.front().Position, data.Vertices[data.Vertices.size() - 2].Position, 1e-3f));
	CHECK(Near(data.Vertices[1].Position, data.Vertices.back().Position, 1e-3f));
	CheckWinding(data);
}

TEST_CASE("PathMeshBuilder: a model bent along a path")
{
	const Ref<Mesh> plank = Plank();
	PathMeshSettings settings;
	settings.Mode = PathMeshMode::Bend;

	// 9.4 m of path and 2 m planks: 4.7 planks' worth, so 5 copies, each stretched to 1.88 m.
	const PathCurve line = Line(9.4f);
	const PathMeshData data = PathMeshBuilder::Bend(line, settings, *plank);
	REQUIRE(data.Error.empty());
	CHECK(data.Vertices.size() == 5 * 4);
	CHECK(data.Indices.size() == 5 * 6);
	float minX = 100.0f, maxX = -100.0f;
	for (const Vertex& v : data.Vertices)
	{
		minX = std::min(minX, v.Position.x);
		maxX = std::max(maxX, v.Position.x);
		CHECK(std::abs(std::abs(v.Position.z) - 0.5f) < 1e-4f);	// The plank's width stays across the path
		CHECK(Near(v.Normal, { 0, 1, 0 }));
	}
	CHECK(minX == doctest::Approx(0.0f));
	CHECK(maxX == doctest::Approx(9.4f));
	CheckWinding(data);

	// Bent round a corner, every vertex stays within half a plank of the curve.
	const PathCurve bend({ PathPoint { { 0, 0, 0 } }, PathPoint { { 6, 0, 0 } }, PathPoint { { 6, 0, 6 } } }, false);
	const PathMeshData curved = PathMeshBuilder::Bend(bend, settings, *plank);
	REQUIRE(curved.Error.empty());
	for (const Vertex& v : curved.Vertices)
	{
		const float along = bend.GetNearestDistance(v.Position);
		CHECK(glm::length(bend.SampleAtDistance(along).Position - v.Position) <= 0.5f + 1e-3f);
	}

	// No model, a flat model, or no length: nothing built, and a reason.
	CHECK_FALSE(PathMeshBuilder::Build(line, settings, nullptr).Error.empty());
	std::vector<Vertex> flat(3);
	flat[1].Position = { 1, 0, 0 };
	flat[2].Position = { 0, 1, 0 };
	const Ref<Mesh> sideways = CreateRef<Mesh>("Flat", flat, std::vector<uint32_t> { 0, 1, 2 }, std::vector<Submesh> {}, std::vector<Ref<Material>> {});
	CHECK(PathMeshBuilder::Bend(line, settings, *sideways).Vertices.empty());
	CHECK_FALSE(PathMeshBuilder::Bend(PathCurve(), settings, *plank).Error.empty());
}

TEST_CASE("PathMeshBuilder: too big to build, and damaged settings")
{
	PathMeshSettings settings;
	settings.Shape = PathMeshShape::Tube;
	settings.Sides = PathMeshSettings::MaxSides;
	settings.Spacing = PathMeshSettings::MinSpacing;
	const PathMeshData huge = PathMeshBuilder::Extrude(Line(5000.0f), settings);
	CHECK(huge.Vertices.empty());
	CHECK(huge.Error.find("4,000,000") != std::string::npos);

	const float nan = std::numeric_limits<float>::quiet_NaN();
	settings.Width = nan;
	settings.Radius = -3.0f;
	settings.Sides = 1;
	settings.Spacing = 0.0f;
	settings.TileLength = nan;
	settings.Offset = { nan, std::numeric_limits<float>::infinity() };
	settings.Mode = static_cast<PathMeshMode>(9);
	settings.CustomShape.assign(PathMeshSettings::MaxCustomPoints + 3, glm::vec2(nan));
	settings.Clamp();
	const PathMeshSettings defaults;
	CHECK(settings.Width == defaults.Width);
	CHECK(settings.Radius == PathMeshSettings::MinSize);
	CHECK(settings.Sides == PathMeshSettings::MinSides);
	CHECK(settings.Spacing == PathMeshSettings::MinSpacing);
	CHECK(settings.TileLength == defaults.TileLength);
	CHECK(settings.Offset == defaults.Offset);
	CHECK(settings.Mode == defaults.Mode);
	CHECK(settings.CustomShape.size() == PathMeshSettings::MaxCustomPoints);
	CHECK(settings.CustomShape[0] == glm::vec2(0.0f));
}

TEST_CASE("Path Mesh: built in a scene, rebuilt when its path changes, and collides in play")
{
	Ref<Scene> edited = CreateRef<Scene>("Roads");
	Entity road = edited->CreateEntity("Road");
	road.GetTransform().Translation = { 0, 1, 0 };
	PathComponent& path = road.AddComponent<PathComponent>();
	path.Points = { PathPoint { { 0, 0, 0 } }, PathPoint { { 10, 0, 0 } } };
	PathMeshComponent& mesh = road.AddComponent<PathMeshComponent>();
	mesh.Width = 4.0f;
	mesh.Offset = { 0.0f, 0.0f };
	mesh.Spacing = 1.0f;

	// The editor's update builds it, without a GPU too.
	edited->OnUpdateEditor(Timestep(0.016f));
	REQUIRE(mesh.RuntimeMesh);
	CHECK(mesh.RuntimeMesh->GetVertices().size() == 22);
	const uint64_t version = mesh.RuntimeVersion;
	const Mesh* built = mesh.RuntimeMesh.get();
	edited->OnUpdateEditor(Timestep(0.016f));
	CHECK(mesh.RuntimeMesh.get() == built);		// Nothing changed: not built again
	CHECK(mesh.RuntimeVersion == version);

	path.Points[1].Position = { 20, 0, 0 };
	edited->OnUpdateEditor(Timestep(0.016f));
	CHECK(mesh.RuntimeVersion == version + 1);
	CHECK(mesh.RuntimeMesh->GetVertices().size() == 42);
	mesh.Width = 2.0f;
	edited->OnUpdateEditor(Timestep(0.016f));
	CHECK(mesh.RuntimeVersion == version + 2);

	// Nothing to build: no mesh, and no crash.
	mesh.Shape = PathMeshShape::Custom;
	mesh.CustomShape.clear();
	edited->OnUpdateEditor(Timestep(0.016f));
	CHECK_FALSE(mesh.RuntimeMesh);
	mesh.Shape = PathMeshShape::Strip;

	// In play, a ray straight down onto the road hits it, 1 m up (the entity's height); off the road it misses.
	Ref<Scene> game = Scene::Copy(edited);
	game->OnRuntimeStart();
	game->OnUpdateRuntime(Timestep(0.02f));
	game->OnUpdateRuntime(Timestep(0.02f));
	RaycastHit hit;
	REQUIRE(game->GetPhysicsWorld()->Raycast({ 5, 10, 0 }, { 0, -1, 0 }, 50.0f, hit));
	CHECK(hit.Entity == road.GetUUID());
	CHECK(hit.Point.y == doctest::Approx(1.0f).epsilon(1e-3));
	CHECK_FALSE(game->GetPhysicsWorld()->Raycast({ 5, 10, 5 }, { 0, -1, 0 }, 50.0f, hit));

	// A script moving a point during play moves the collider with it, in the same frame.
	Entity gameRoad = game->TryGetEntityByUUID(road.GetUUID());
	for (PathPoint& point : gameRoad.GetComponent<PathComponent>().Points)
		point.Position.z = 5.0f;
	game->OnUpdateRuntime(Timestep(0.02f));
	REQUIRE(game->GetPhysicsWorld()->Raycast({ 5, 10, 5 }, { 0, -1, 0 }, 50.0f, hit));
	CHECK(hit.Entity == road.GetUUID());

	// Collider off: the ray falls through.
	gameRoad.GetComponent<PathMeshComponent>().Collider = false;
	game->OnUpdateRuntime(Timestep(0.02f));
	CHECK_FALSE(game->GetPhysicsWorld()->Raycast({ 5, 10, 5 }, { 0, -1, 0 }, 50.0f, hit));
	game->OnRuntimeStop();
}

TEST_CASE("Path Mesh: saved and loaded")
{
	Scene scene("Roads");
	Entity river = scene.CreateEntity("River");
	river.AddComponent<PathComponent>();
	PathMeshComponent& mesh = river.AddComponent<PathMeshComponent>();
	mesh.Mode = PathMeshMode::Bend;
	mesh.Shape = PathMeshShape::Custom;
	mesh.Width = 3.5f;
	mesh.Depth = 0.75f;
	mesh.Radius = 0.4f;
	mesh.Sides = 20;
	mesh.CustomShape = { { -2, 1 }, { 0, -0.5f }, { 2, 1 } };
	mesh.Offset = { 0.25f, -0.1f };
	mesh.Spacing = 0.5f;
	mesh.MeshPath = "Models/Rail.glb";
	mesh.MaterialPath = "Materials/Water.bmat";
	mesh.TileLength = 6.0f;
	mesh.CastShadows = false;
	mesh.Visible = false;
	mesh.Collider = false;

	const Json json = SceneSerializer::SerializeToJson(scene);
	Scene loaded("Loaded");
	REQUIRE(SceneSerializer::DeserializeFromJson(loaded, json));
	Entity loadedRiver = loaded.TryGetEntityByUUID(river.GetUUID());
	REQUIRE(loadedRiver);
	const PathMeshSettings& read = loadedRiver.GetComponent<PathMeshComponent>();
	CHECK(read == static_cast<const PathMeshSettings&>(mesh));
	CHECK(SceneSerializer::SerializeToJson(loaded)["Entities"].dump() == json["Entities"].dump());

	// Damaged values load as defaults.
	Json broken = json;
	for (Json& entity : broken["Entities"])
	{
		if (!entity.contains("PathMesh"))
			continue;
		entity["PathMesh"]["Mode"] = "melt";
		entity["PathMesh"]["Shape"] = 3;
		entity["PathMesh"]["Width"] = -1;
		entity["PathMesh"]["CustomShape"] = Json::array({ 1, Json::array({ 1 }), Json::array({ "a", 2 }), Json::array({ 0.5, 0.5 }) });
	}
	Scene fixed("Fixed");
	REQUIRE(SceneSerializer::DeserializeFromJson(fixed, broken));
	Entity fixedRiver = fixed.TryGetEntityByUUID(river.GetUUID());
	REQUIRE(fixedRiver);
	const PathMeshComponent& repaired = fixedRiver.GetComponent<PathMeshComponent>();
	CHECK(repaired.Mode == PathMeshSettings().Mode);
	CHECK(repaired.Shape == PathMeshSettings().Shape);
	CHECK(repaired.Width == PathMeshSettings::MinSize);
	REQUIRE(repaired.CustomShape.size() == 1);
	CHECK(repaired.CustomShape[0] == glm::vec2(0.5f, 0.5f));
}
