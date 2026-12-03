#include <doctest/doctest.h>

#include "Bellows/Physics/PhysicsWorld.h"
#include "Bellows/Scene/Entity.h"
#include "Bellows/Scene/Scene.h"

#include <glm/gtc/quaternion.hpp>

#include <algorithm>

using namespace Bellows;

namespace {

	Entity CreateBox(Scene& scene, const char* name, const glm::vec3& position, const glm::vec3& halfExtents, RigidBodyType type = RigidBodyType::Static)
	{
		Entity box = scene.CreateEntity(name);
		box.GetTransform().Translation = position;
		box.AddComponent<RigidBodyComponent>().Type = type;
		box.AddComponent<BoxColliderComponent>().HalfExtents = halfExtents;
		return box;
	}

	QueryShape Sphere(float radius)
	{
		QueryShape shape;
		shape.Type = QueryShape::Kind::Sphere;
		shape.Radius = radius;
		return shape;
	}

	QueryShape Box(const glm::vec3& halfExtents, const glm::quat& rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f))
	{
		QueryShape shape;
		shape.Type = QueryShape::Kind::Box;
		shape.HalfExtents = halfExtents;
		shape.Rotation = rotation;
		return shape;
	}

	QueryShape Capsule(float radius, float height)
	{
		QueryShape shape;
		shape.Type = QueryShape::Kind::Capsule;
		shape.Radius = radius;
		shape.HalfHeight = 0.5f * height - radius;
		return shape;
	}

	bool Contains(const std::vector<UUID>& entities, Entity entity)
	{
		return std::find(entities.begin(), entities.end(), entity.GetUUID()) != entities.end();
	}

}

TEST_CASE("Shape casts sweep a sphere, a box or a capsule and report the first thing they meet")
{
	Ref<Scene> scene = CreateRef<Scene>();
	// A floor whose top is at y = 0, and a wall whose face is at x = 5.
	Entity floor = CreateBox(*scene, "Floor", { 0.0f, -0.5f, 0.0f }, { 20.0f, 0.5f, 20.0f });
	Entity wall = CreateBox(*scene, "Wall", { 5.5f, 2.0f, 0.0f }, { 0.5f, 2.0f, 5.0f });
	scene->OnRuntimeStart();
	PhysicsWorld& physics = *scene->GetPhysicsWorld();
	RaycastHit hit;

	SUBCASE("A sphere stops where its surface meets the wall's")
	{
		REQUIRE(physics.ShapeCast(Sphere(0.5f), { 0.0f, 1.0f, 0.0f }, { 1.0f, 0.0f, 0.0f }, 20.0f, hit));
		CHECK(hit.Entity == wall.GetUUID());
		CHECK(hit.Distance == doctest::Approx(4.5f).epsilon(0.002));
		CHECK(hit.Point.x == doctest::Approx(5.0f).epsilon(0.002));
		CHECK(hit.Point.y == doctest::Approx(1.0f).epsilon(0.002));
		CHECK(hit.Normal.x == doctest::Approx(-1.0f).epsilon(0.001));
		// Too short to reach it, it meets nothing; a direction's length doesn't matter.
		CHECK_FALSE(physics.ShapeCast(Sphere(0.5f), { 0.0f, 1.0f, 0.0f }, { 1.0f, 0.0f, 0.0f }, 4.0f, hit));
		REQUIRE(physics.ShapeCast(Sphere(0.5f), { 0.0f, 1.0f, 0.0f }, { 7.0f, 0.0f, 0.0f }, 20.0f, hit));
		CHECK(hit.Distance == doctest::Approx(4.5f).epsilon(0.002));
	}

	SUBCASE("A ray would slip past a wall's end that a sphere hits")
	{
		// 0.3 m beyond the wall's end along z: a ray misses, a ball of radius 0.5 clips it.
		RaycastHit rayHit;
		const glm::vec3 origin(0.0f, 1.0f, 5.3f);
		CHECK_FALSE((physics.Raycast(origin, { 1.0f, 0.0f, 0.0f }, 20.0f, rayHit) && rayHit.Entity == wall.GetUUID()));
		REQUIRE(physics.ShapeCast(Sphere(0.5f), origin, { 1.0f, 0.0f, 0.0f }, 20.0f, hit));
		CHECK(hit.Entity == wall.GetUUID());
		CHECK(hit.Distance > 4.5f);
	}

	SUBCASE("A box turned 45 degrees meets the wall with its corner, sooner")
	{
		REQUIRE(physics.ShapeCast(Box(glm::vec3(0.5f)), { 0.0f, 1.0f, 0.0f }, { 1.0f, 0.0f, 0.0f }, 20.0f, hit));
		CHECK(hit.Distance == doctest::Approx(4.5f).epsilon(0.002));
		const glm::quat turned = glm::angleAxis(glm::radians(45.0f), glm::vec3(0.0f, 1.0f, 0.0f));
		REQUIRE(physics.ShapeCast(Box(glm::vec3(0.5f), turned), { 0.0f, 1.0f, 0.0f }, { 1.0f, 0.0f, 0.0f }, 20.0f, hit));
		// The corner reaches 0.707 m out; Jolt rounds a box's edges by up to 5 cm.
		CHECK(hit.Distance > 5.0f - 0.7072f - 0.002f);
		CHECK(hit.Distance < 5.0f - 0.7072f + 0.03f);
	}

	SUBCASE("A capsule dropped onto the floor stops with its bottom on it")
	{
		// A 2 m capsule whose middle is 3 m up: its bottom is 2 m above the floor.
		REQUIRE(physics.ShapeCast(Capsule(0.4f, 2.0f), { 0.0f, 3.0f, 0.0f }, { 0.0f, -1.0f, 0.0f }, 10.0f, hit));
		CHECK(hit.Entity == floor.GetUUID());
		CHECK(hit.Distance == doctest::Approx(2.0f).epsilon(0.002));
		CHECK(hit.Normal.y == doctest::Approx(1.0f).epsilon(0.001));
		CHECK(hit.Point.y == doctest::Approx(0.0f).epsilon(0.002));
	}

	SUBCASE("Starting inside something, it meets it at distance 0")
	{
		REQUIRE(physics.ShapeCast(Sphere(0.5f), { 0.0f, 0.2f, 0.0f }, { 1.0f, 0.0f, 0.0f }, 20.0f, hit));
		CHECK(hit.Entity == floor.GetUUID());
		CHECK(hit.Distance == 0.0f);
	}

	SUBCASE("It passes through the entity it ignores, and triggers unless asked for them")
	{
		Entity trigger = CreateBox(*scene, "Trigger", { 2.5f, 1.0f, 0.0f }, { 0.25f, 1.0f, 5.0f });
		trigger.GetComponent<RigidBodyComponent>().IsTrigger = true;
		Entity crate = CreateBox(*scene, "Crate", { 3.5f, 1.0f, 0.0f }, glm::vec3(0.25f), RigidBodyType::Dynamic);
		crate.GetComponent<RigidBodyComponent>().GravityScale = 0.0f;
		scene->OnUpdateRuntime(scene->GetSettings().FixedTimestep);

		REQUIRE(physics.ShapeCast(Sphere(0.25f), { 0.0f, 1.0f, 0.0f }, { 1.0f, 0.0f, 0.0f }, 20.0f, hit));
		CHECK(hit.Entity == crate.GetUUID());
		REQUIRE(physics.ShapeCast(Sphere(0.25f), { 0.0f, 1.0f, 0.0f }, { 1.0f, 0.0f, 0.0f }, 20.0f, hit, 0, true));
		CHECK(hit.Entity == trigger.GetUUID());
		REQUIRE(physics.ShapeCast(Sphere(0.25f), { 0.0f, 1.0f, 0.0f }, { 1.0f, 0.0f, 0.0f }, 20.0f, hit, crate.GetUUID()));
		CHECK(hit.Entity == wall.GetUUID());
	}

	SUBCASE("Shapes that can't be made, and directions that go nowhere, meet nothing")
	{
		CHECK_FALSE(physics.ShapeCast(Sphere(0.0f), { 0.0f, 1.0f, 0.0f }, { 1.0f, 0.0f, 0.0f }, 20.0f, hit));
		CHECK_FALSE(physics.ShapeCast(Sphere(std::numeric_limits<float>::quiet_NaN()), { 0.0f, 1.0f, 0.0f }, { 1.0f, 0.0f, 0.0f }, 20.0f, hit));
		CHECK_FALSE(physics.ShapeCast(Box({ 0.5f, -1.0f, 0.5f }), { 0.0f, 1.0f, 0.0f }, { 1.0f, 0.0f, 0.0f }, 20.0f, hit));
		CHECK_FALSE(physics.ShapeCast(Capsule(0.5f, 0.5f), { 0.0f, 1.0f, 0.0f }, { 1.0f, 0.0f, 0.0f }, 20.0f, hit));
		CHECK_FALSE(physics.ShapeCast(Sphere(0.5f), { 0.0f, 1.0f, 0.0f }, glm::vec3(0.0f), 20.0f, hit));
		CHECK_FALSE(physics.ShapeCast(Sphere(0.5f), { 0.0f, 1.0f, 0.0f }, { 1.0f, 0.0f, 0.0f }, 0.0f, hit));
	}
	scene->OnRuntimeStop();
}

TEST_CASE("Overlaps find every entity touching a shape, nearest first and once each")
{
	Ref<Scene> scene = CreateRef<Scene>();
	Entity floor = CreateBox(*scene, "Floor", { 0.0f, -0.5f, 0.0f }, { 20.0f, 0.5f, 20.0f });
	Entity near = CreateBox(*scene, "Near", { 1.0f, 0.5f, 0.0f }, glm::vec3(0.25f));
	Entity far = CreateBox(*scene, "Far", { 2.5f, 0.5f, 0.0f }, glm::vec3(0.25f), RigidBodyType::Dynamic);
	Entity outside = CreateBox(*scene, "Outside", { 6.0f, 0.5f, 0.0f }, glm::vec3(0.25f));
	Entity zone = CreateBox(*scene, "Zone", { -1.5f, 0.5f, 0.0f }, glm::vec3(0.5f));
	zone.GetComponent<RigidBodyComponent>().IsTrigger = true;
	// Two colliders on one entity: a compound body.
	Entity pair = scene->CreateEntity("Pair");
	pair.GetTransform().Translation = { 0.0f, 0.5f, -1.5f };
	pair.AddComponent<RigidBodyComponent>().Type = RigidBodyType::Static;
	pair.AddComponent<BoxColliderComponent>().HalfExtents = glm::vec3(0.25f);
	pair.AddComponent<SphereColliderComponent>().Radius = 0.3f;
	Entity hero = scene->CreateEntity("Hero");
	hero.GetTransform().Translation = { 0.0f, 0.0f, 1.5f };
	hero.AddComponent<CharacterControllerComponent>();
	scene->OnRuntimeStart();
	scene->OnUpdateRuntime(scene->GetSettings().FixedTimestep);
	PhysicsWorld& physics = *scene->GetPhysicsWorld();

	SUBCASE("A sphere finds what it touches, nearest first, the floor and a character included")
	{
		const std::vector<UUID> found = physics.Overlap(Sphere(3.0f), { 0.0f, 0.5f, 0.0f });
		CHECK(Contains(found, floor));
		CHECK(Contains(found, near));
		CHECK(Contains(found, far));
		CHECK(Contains(found, pair));
		CHECK(Contains(found, hero));
		CHECK_FALSE(Contains(found, outside));
		CHECK_FALSE(Contains(found, zone));
		// Once each: the pair has two colliders.
		CHECK(std::count(found.begin(), found.end(), pair.GetUUID()) == 1);
		// The floor is right under the center; 'Far' is the farthest of them.
		CHECK(found.front() == floor.GetUUID());
		CHECK(found.back() == far.GetUUID());
		const auto nearAt = std::find(found.begin(), found.end(), near.GetUUID());
		const auto farAt = std::find(found.begin(), found.end(), far.GetUUID());
		CHECK(nearAt < farAt);
	}

	SUBCASE("Triggers count only when asked, and the ignored entity never does")
	{
		CHECK(Contains(physics.Overlap(Sphere(3.0f), { 0.0f, 0.5f, 0.0f }, 0, true), zone));
		CHECK_FALSE(Contains(physics.Overlap(Sphere(3.0f), { 0.0f, 0.5f, 0.0f }, hero.GetUUID()), hero));
	}

	SUBCASE("A box and a capsule find only what's inside them")
	{
		// A thin box up off the floor around 'Near' only.
		const std::vector<UUID> inBox = physics.Overlap(Box({ 0.3f, 0.3f, 0.3f }), { 1.0f, 0.5f, 0.0f });
		REQUIRE(inBox.size() == 1);
		CHECK(inBox.front() == near.GetUUID());
		// Turned 45 degrees, a box beside 'Near' reaches it with its corner.
		const glm::quat turned = glm::angleAxis(glm::radians(45.0f), glm::vec3(0.0f, 1.0f, 0.0f));
		CHECK(physics.Overlap(Box({ 0.3f, 0.2f, 0.3f }), { 1.62f, 0.5f, 0.0f }).empty());
		CHECK(Contains(physics.Overlap(Box({ 0.3f, 0.2f, 0.3f }, turned), { 1.62f, 0.5f, 0.0f }), near));
		// A capsule standing where the character stands finds it, off the ground.
		const std::vector<UUID> inCapsule = physics.Overlap(Capsule(0.2f, 1.0f), { 0.0f, 1.0f, 1.5f });
		REQUIRE(inCapsule.size() == 1);
		CHECK(inCapsule.front() == hero.GetUUID());
	}

	SUBCASE("Nothing there, or a shape that can't be made, finds nothing")
	{
		CHECK(physics.Overlap(Sphere(0.5f), { 0.0f, 10.0f, 0.0f }).empty());
		CHECK(physics.Overlap(Sphere(-1.0f), { 0.0f, 0.5f, 0.0f }).empty());
		CHECK(physics.Overlap(Sphere(1.0f), { std::numeric_limits<float>::infinity(), 0.5f, 0.0f }).empty());
	}
	scene->OnRuntimeStop();
}
