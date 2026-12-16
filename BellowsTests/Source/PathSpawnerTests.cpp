#include <doctest/doctest.h>

#include "TestUtilities.h"

#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Math/Math.h"
#include "Bellows/Scene/Entity.h"
#include "Bellows/Scene/PathSpawner.h"
#include "Bellows/Scene/Scene.h"
#include "Bellows/Scene/SceneSerializer.h"

#include <glm/gtc/constants.hpp>

#include <cmath>
#include <filesystem>
#include <set>
#include <vector>

using namespace Bellows;

namespace {

	bool Near(const glm::vec3& a, const glm::vec3& b, float tolerance = 1e-4f) { return glm::length(a - b) <= tolerance; }

	PathCurve Line(float length)
	{
		return PathCurve({ PathPoint { { 0, 0, 0 } }, PathPoint { { length, 0, 0 } } }, false);
	}

	glm::vec3 PositionOf(const glm::mat4& m) { return glm::vec3(m[3]); }

	// A project folder of its own, emptied first.
	struct SpawnerProject
	{
		std::filesystem::path Assets;

		explicit SpawnerProject(const std::string& name)
			: Assets(BellowsTests::GetTestOutputDirectory() / name)
		{
			std::error_code error;
			std::filesystem::remove_all(Assets, error);
			std::filesystem::create_directories(Assets / "Prefabs");
			AssetManager::SetAssetDirectory(Assets);
		}
		~SpawnerProject() { AssetManager::SetAssetDirectory({}); }
	};

	size_t CountSpawnedChildren(Entity entity)
	{
		size_t count = 0;
		for (Entity child : entity.GetChildren())
			count += child.HasComponent<PathSpawnedComponent>() ? 1 : 0;
		return count;
	}

}

TEST_CASE("PathSpawner: places copies every spacing meters")
{
	PathSpawnerSettings settings;
	settings.Spacing = 2.0f;
	const std::vector<glm::mat4> placements = PathSpawner::Placements(Line(10.0f), settings);
	REQUIRE(placements.size() == 6);
	for (size_t i = 0; i < placements.size(); i++)
		CHECK(Near(PositionOf(placements[i]), { 2.0f * float(i), 0, 0 }));
	// Facing the path: each copy's forward (-Z) along +X, its up still up, no scale.
	const glm::mat4& first = placements.front();
	CHECK(Near(glm::normalize(glm::vec3(first * glm::vec4(0, 0, -1, 0))), { 1, 0, 0 }));
	CHECK(Near(glm::vec3(first * glm::vec4(0, 1, 0, 0)), { 0, 1, 0 }));

	// Not facing it: they keep the path's own turn.
	settings.FacePath = false;
	CHECK(Near(glm::vec3(PathSpawner::Placements(Line(10.0f), settings)[0] * glm::vec4(0, 0, -1, 0)), { 0, 0, -1 }));
	settings.FacePath = true;

	// A start offset, and sides: left is -Z for a path along +X, right +Z, both doubles them.
	settings.StartOffset = 1.0f;
	settings.Side = PathSpawnSide::Both;
	settings.SideDistance = 3.0f;
	const std::vector<glm::mat4> sides = PathSpawner::Placements(Line(10.0f), settings);
	REQUIRE(sides.size() == 10);
	CHECK(Near(PositionOf(sides[0]), { 1, 0, -3 }));
	CHECK(Near(PositionOf(sides[1]), { 1, 0, 3 }));
	settings.Side = PathSpawnSide::Right;
	CHECK(Near(PositionOf(PathSpawner::Placements(Line(10.0f), settings)[0]), { 1, 0, 3 }));

	// No length: nothing.
	CHECK(PathSpawner::Placements(PathCurve(), settings).empty());
}

TEST_CASE("PathSpawner: a closed path doesn't put two copies at its start")
{
	std::vector<PathPoint> points;
	for (int i = 0; i < 8; i++)
	{
		const float a = float(i) * glm::two_pi<float>() / 8.0f;
		points.push_back(PathPoint { { 10.0f * std::cos(a), 0.0f, 10.0f * std::sin(a) } });
	}
	const PathCurve ring(points, true);
	PathSpawnerSettings settings;
	settings.Spacing = ring.GetLength() / 10.0f;
	const std::vector<glm::mat4> placements = PathSpawner::Placements(ring, settings);
	CHECK(placements.size() == 10);
	for (size_t i = 1; i < placements.size(); i++)
		CHECK(glm::length(PositionOf(placements[i]) - PositionOf(placements.front())) > settings.Spacing * 0.5f);
}

TEST_CASE("PathSpawner: jitter is random, bounded and the same for the same seed")
{
	PathSpawnerSettings settings;
	settings.Spacing = 1.0f;
	settings.RotationJitter = 45.0f;
	settings.ScaleJitter = 0.25f;
	settings.PositionJitter = 0.5f;
	settings.Seed = 7;
	const std::vector<glm::mat4> a = PathSpawner::Placements(Line(50.0f), settings);
	const std::vector<glm::mat4> b = PathSpawner::Placements(Line(50.0f), settings);
	REQUIRE(a.size() == 51);
	CHECK(a == b);

	std::set<int> scales;
	for (const glm::mat4& m : a)
	{
		const float scale = glm::length(glm::vec3(m[1]));
		CHECK(scale >= 0.75f - 1e-4f);
		CHECK(scale <= 1.25f + 1e-4f);
		scales.insert(int(scale * 100.0f));
		CHECK(std::abs(m[3].z) <= 0.5f + 1e-4f);
		// The turn stays about the up: up still points up, forward within 45 degrees of the path.
		CHECK(Near(glm::normalize(glm::vec3(m[1])), { 0, 1, 0 }, 1e-4f));
		const glm::vec3 forward = glm::normalize(glm::vec3(m * glm::vec4(0, 0, -1, 0)));
		CHECK(glm::dot(forward, glm::vec3(1, 0, 0)) >= std::cos(glm::radians(45.0f)) - 1e-4f);
	}
	CHECK(scales.size() > 10);	// Not all the same

	settings.Seed = 8;
	CHECK(PathSpawner::Placements(Line(50.0f), settings) != a);
	// A copy's jitter doesn't change when the path gets longer.
	settings.Seed = 7;
	CHECK(PathSpawner::Placements(Line(80.0f), settings)[10] == a[10]);
	// Jitter's numbers stay from -1 to 1.
	for (uint64_t i = 0; i < 1000; i++)
	{
		const float value = PathSpawner::Jitter(3, i, 1);
		CHECK(value >= -1.0f);
		CHECK(value <= 1.0f);
	}
}

TEST_CASE("PathSpawner: at most MaxCopies, and damaged settings")
{
	PathSpawnerSettings settings;
	settings.Spacing = PathSpawnerSettings::MinSpacing;
	bool truncated = false;
	CHECK(PathSpawner::Placements(Line(5000.0f), settings, &truncated).size() == PathSpawnerSettings::MaxCopies);
	CHECK(truncated);

	settings.Spacing = std::nanf("");
	settings.ScaleJitter = 5.0f;
	settings.RotationJitter = -10.0f;
	settings.Item = static_cast<PathSpawnItem>(4);
	settings.Side = static_cast<PathSpawnSide>(9);
	settings.Clamp();
	CHECK(settings.Spacing == PathSpawnerSettings().Spacing);
	CHECK(settings.ScaleJitter == PathSpawnerSettings::MaxScaleJitter);
	CHECK(settings.RotationJitter == 0.0f);
	CHECK(settings.Item == PathSpawnItem::Model);
	CHECK(settings.Side == PathSpawnSide::Center);
}

TEST_CASE("Path Spawner: models in a scene, kept in step with the path")
{
	Scene scene("Fences");
	Entity fence = scene.CreateEntity("Fence");
	PathComponent& path = fence.AddComponent<PathComponent>();
	path.Points = { PathPoint { { 0, 0, 0 } }, PathPoint { { 10, 0, 0 } } };
	PathSpawnerComponent& spawner = fence.AddComponent<PathSpawnerComponent>();
	spawner.Spacing = 2.5f;

	scene.OnUpdateEditor(Timestep(0.016f));
	CHECK(spawner.RuntimePlacements.size() == 5);
	path.Points[1].Position = { 20, 0, 0 };
	scene.OnUpdateEditor(Timestep(0.016f));
	CHECK(spawner.RuntimePlacements.size() == 9);
	spawner.Side = PathSpawnSide::Both;
	scene.OnUpdateEditor(Timestep(0.016f));
	CHECK(spawner.RuntimePlacements.size() == 18);
	CHECK(fence.GetChildren().empty());		// Models make no entities
}

TEST_CASE("Path Spawner: prefabs placed as child entities that are never saved")
{
	SpawnerProject project("PathSpawnerPrefabs");
	{
		Scene maker("Maker");
		Entity post = maker.CreateEntity("Post");
		post.AddComponent<PointLightComponent>().Intensity = 3.0f;
		// Raised and grown in the prefab: the copies keep that on top of where the path puts them.
		post.GetTransform().Translation = { 0, 1, 0 };
		post.GetTransform().Scale = glm::vec3(2.0f);
		REQUIRE(SceneSerializer::SavePrefab(post, project.Assets / "Prefabs" / "Post.bprefab"));
	}

	Ref<Scene> scene = CreateRef<Scene>("Fences");
	Entity fence = scene->CreateEntity("Fence");
	fence.GetTransform().Translation = { 0, 0, 5 };
	fence.AddComponent<PathComponent>().Points = { PathPoint { { 0, 0, 0 } }, PathPoint { { 10, 0, 0 } } };
	PathSpawnerComponent& spawner = fence.AddComponent<PathSpawnerComponent>();
	spawner.Item = PathSpawnItem::Prefab;
	spawner.PrefabPath = "Prefabs/Post.bprefab";
	spawner.Spacing = 5.0f;

	scene->OnUpdateEditor(Timestep(0.016f));
	REQUIRE(spawner.RuntimeError.empty());
	CHECK(spawner.RuntimeSpawned.size() == 3);
	CHECK(CountSpawnedChildren(fence) == 3);
	std::vector<Entity> posts = fence.GetChildren();
	REQUIRE(posts.size() == 3);
	CHECK(posts[1].GetName() == "Post");
	CHECK(posts[1].HasComponent<PointLightComponent>());
	CHECK(Near(scene->GetWorldPosition(posts[1]), { 5, 1, 5 }));
	CHECK(glm::length(glm::vec3(scene->GetWorldTransform(posts[1])[1])) == doctest::Approx(2.0f));
	CHECK(scene->GetPathSpawnOwner(posts[1]) == fence);
	CHECK_FALSE(scene->GetPathSpawnOwner(fence));

	// Saved, the scene has the fence but none of its posts; loaded, the spawner places them again.
	const Json json = SceneSerializer::SerializeToJson(*scene);
	CHECK(json["Entities"].size() == 1);
	Ref<Scene> loaded = CreateRef<Scene>("Loaded");
	REQUIRE(SceneSerializer::DeserializeFromJson(*loaded, json));
	Entity loadedFence = loaded->TryGetEntityByUUID(fence.GetUUID());
	REQUIRE(loadedFence);
	CHECK(loadedFence.GetChildren().empty());
	loaded->OnUpdateEditor(Timestep(0.016f));
	CHECK(CountSpawnedChildren(loadedFence) == 3);

	// Changing the settings replaces the copies.
	spawner.Spacing = 2.0f;
	scene->OnUpdateEditor(Timestep(0.016f));
	scene->OnUpdateEditor(Timestep(0.016f));
	CHECK(CountSpawnedChildren(fence) == 6);
	CHECK(fence.GetChildren().size() == 6);

	// A duplicate doesn't copy the posts: it places its own.
	Entity copy = scene->DuplicateEntity(fence);
	CHECK(copy.GetChildren().empty());
	scene->OnUpdateEditor(Timestep(0.016f));
	CHECK(CountSpawnedChildren(copy) == 6);
	CHECK(CountSpawnedChildren(fence) == 6);

	// A prefab that can't be found places nothing, and says why.
	spawner.PrefabPath = "Prefabs/Missing.bprefab";
	scene->OnUpdateEditor(Timestep(0.016f));
	scene->OnUpdateEditor(Timestep(0.016f));
	CHECK(CountSpawnedChildren(fence) == 0);
	CHECK_FALSE(spawner.RuntimeError.empty());

	// Back to models: the prefab's copies go.
	spawner.PrefabPath = "Prefabs/Post.bprefab";
	scene->OnUpdateEditor(Timestep(0.016f));
	CHECK(CountSpawnedChildren(fence) == 6);
	spawner.Item = PathSpawnItem::Model;
	scene->OnUpdateEditor(Timestep(0.016f));
	scene->OnUpdateEditor(Timestep(0.016f));
	CHECK(fence.GetChildren().empty());
	CHECK(spawner.RuntimePlacements.size() == 6);
}

TEST_CASE("Path Spawner: saved and loaded")
{
	Scene scene("Trees");
	Entity row = scene.CreateEntity("Row");
	row.AddComponent<PathComponent>();
	PathSpawnerComponent& spawner = row.AddComponent<PathSpawnerComponent>();
	spawner.Item = PathSpawnItem::Prefab;
	spawner.MeshPath = "Models/Tree.glb";
	spawner.MaterialPath = "Materials/Bark.bmat";
	spawner.PrefabPath = "Prefabs/Tree.bprefab";
	spawner.Spacing = 4.5f;
	spawner.StartOffset = 1.5f;
	spawner.Side = PathSpawnSide::Left;
	spawner.SideDistance = 2.25f;
	spawner.FacePath = false;
	spawner.RotationJitter = 30.0f;
	spawner.ScaleJitter = 0.2f;
	spawner.PositionJitter = 0.4f;
	spawner.Seed = 99;
	spawner.CastShadows = false;
	spawner.Visible = false;

	const Json json = SceneSerializer::SerializeToJson(scene);
	Scene loaded("Loaded");
	REQUIRE(SceneSerializer::DeserializeFromJson(loaded, json));
	Entity loadedRow = loaded.TryGetEntityByUUID(row.GetUUID());
	REQUIRE(loadedRow);
	CHECK(static_cast<const PathSpawnerSettings&>(loadedRow.GetComponent<PathSpawnerComponent>()) == static_cast<const PathSpawnerSettings&>(spawner));
	CHECK(SceneSerializer::SerializeToJson(loaded)["Entities"].dump() == json["Entities"].dump());

	Json broken = json;
	for (Json& entity : broken["Entities"])
	{
		if (!entity.contains("PathSpawner"))
			continue;
		entity["PathSpawner"]["Item"] = "goat";
		entity["PathSpawner"]["Side"] = false;
		entity["PathSpawner"]["Spacing"] = 0;
	}
	Scene fixed("Fixed");
	REQUIRE(SceneSerializer::DeserializeFromJson(fixed, broken));
	Entity fixedRow = fixed.TryGetEntityByUUID(row.GetUUID());
	REQUIRE(fixedRow);
	const PathSpawnerComponent& repaired = fixedRow.GetComponent<PathSpawnerComponent>();
	CHECK(repaired.Item == PathSpawnItem::Model);
	CHECK(repaired.Side == PathSpawnSide::Center);
	CHECK(repaired.Spacing == PathSpawnerSettings::MinSpacing);
}
