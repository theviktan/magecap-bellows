#include <doctest/doctest.h>

#include "Bellows/Math/Math.h"
#include "Bellows/Physics/Physics2DWorld.h"
#include "Bellows/Scene/Components.h"
#include "Bellows/Scene/Entity.h"
#include "Bellows/Scene/Scene.h"
#include "Bellows/Scene/SceneSerializer.h"

#include <glm/gtc/quaternion.hpp>

#include <cmath>
#include <vector>

using namespace Bellows;

namespace {

	// A 2D scene with its physics at 60 Hz and a static ground strip whose top is at y = 0.
	struct World2D
	{
		Ref<Scene> World = CreateRef<Scene>("Physics 2D");
		Entity Ground;

		World2D()
		{
			World->GetSettings().FixedTimestep = 1.0f / 60.0f;
			World->GetSettings().PhysicsInterpolation = false;
			Ground = World->CreateEntity("Ground");
			Ground.GetTransform().Translation = { 0.0f, -0.5f, 0.0f };
			Ground.AddComponent<RigidBody2DComponent>().Type = RigidBodyType::Static;
			Ground.AddComponent<BoxCollider2DComponent>().HalfExtents = { 20.0f, 0.5f };
		}

		~World2D()
		{
			World->OnRuntimeStop();
		}

		Entity AddBox(const char* name, glm::vec3 position, RigidBodyType type = RigidBodyType::Dynamic)
		{
			Entity box = World->CreateEntity(name);
			box.GetTransform().Translation = position;
			box.AddComponent<RigidBody2DComponent>().Type = type;
			box.AddComponent<BoxCollider2DComponent>();
			return box;
		}

		void Run(float seconds, float frame = 1.0f / 60.0f)
		{
			for (float time = 0.0f; time < seconds - 1e-4f; time += frame)
				World->OnUpdateRuntime(frame);
		}

		std::vector<ContactEvent> RunCollecting(float seconds)
		{
			std::vector<ContactEvent> events;
			for (float time = 0.0f; time < seconds - 1e-4f; time += 1.0f / 60.0f)
			{
				World->OnUpdateRuntime(1.0f / 60.0f);
				const auto& step = World->GetPhysics2DWorld()->GetContactEvents();
				events.insert(events.end(), step.begin(), step.end());
			}
			return events;
		}
	};

	int Count(const std::vector<ContactEvent>& events, ContactEventType type)
	{
		int count = 0;
		for (const ContactEvent& event : events)
			count += event.Type == type;
		return count;
	}

	float AngleAroundZ(Entity entity)
	{
		const glm::vec3 axis = entity.GetTransform().GetRotation() * glm::vec3(1.0f, 0.0f, 0.0f);
		return std::atan2(axis.y, axis.x);
	}

}

TEST_CASE("A 2D box falls onto the ground and rests on it, keeping its Z")
{
	World2D world;
	Entity box = world.AddBox("Box", { 2.0f, 5.0f, 3.0f });
	world.World->OnRuntimeStart();
	REQUIRE(world.World->GetPhysics2DWorld()->HasBody(box));
	CHECK(world.World->GetPhysics2DWorld()->GetBodyCount() == 2);

	world.Run(0.5f);
	CHECK(box.GetTransform().Translation.y < 5.0f);	// Falling
	world.Run(3.0f);
	const glm::vec3 rest = box.GetTransform().Translation;
	CHECK(rest.y == doctest::Approx(0.5f).epsilon(0.02));	// Its bottom on the ground's top
	CHECK(rest.x == doctest::Approx(2.0f).epsilon(0.01));	// Box2D's soft contacts can nudge it a centimeter as it lands
	CHECK(rest.z == 3.0f);
	CHECK(std::abs(AngleAroundZ(box)) < 0.01f);
}

TEST_CASE("2D contacts enter and exit once per pair of entities, and triggers report without colliding")
{
	World2D world;
	Entity box = world.AddBox("Box", { 0.0f, 3.0f, 0.0f });
	box.AddComponent<CircleCollider2DComponent>().Offset = { 0.3f, -0.2f };	// Two shapes touching the ground
	Entity zone = world.World->CreateEntity("Zone");
	zone.GetTransform().Translation = { 6.0f, 2.0f, 0.0f };
	RigidBody2DComponent& zoneBody = zone.AddComponent<RigidBody2DComponent>();
	zoneBody.Type = RigidBodyType::Static;
	zoneBody.IsTrigger = true;
	zone.AddComponent<BoxCollider2DComponent>().HalfExtents = { 1.0f, 1.0f };
	Entity ball = world.World->CreateEntity("Ball");
	ball.GetTransform().Translation = { 6.0f, 5.0f, 0.0f };
	ball.AddComponent<RigidBody2DComponent>();
	ball.AddComponent<CircleCollider2DComponent>().Radius = 0.25f;
	world.World->OnRuntimeStart();

	const std::vector<ContactEvent> events = world.RunCollecting(3.0f);
	// The box with both shapes on the ground: one enter. The ball through the zone: in and out, and onto the ground.
	int boxGround = 0, boxGroundExit = 0, ballZoneEnter = 0, ballZoneExit = 0;
	for (const ContactEvent& event : events)
	{
		const bool boxAndGround = (event.EntityA == box.GetUUID() && event.EntityB == world.Ground.GetUUID())
			|| (event.EntityB == box.GetUUID() && event.EntityA == world.Ground.GetUUID());
		const bool ballAndZone = (event.EntityA == ball.GetUUID() && event.EntityB == zone.GetUUID())
			|| (event.EntityB == ball.GetUUID() && event.EntityA == zone.GetUUID());
		boxGround += boxAndGround && event.Type == ContactEventType::CollisionEnter;
		boxGroundExit += boxAndGround && event.Type == ContactEventType::CollisionExit;
		ballZoneEnter += ballAndZone && event.Type == ContactEventType::TriggerEnter;
		ballZoneExit += ballAndZone && event.Type == ContactEventType::TriggerExit;
		CHECK_FALSE((ballAndZone && (event.Type == ContactEventType::CollisionEnter || event.Type == ContactEventType::CollisionExit)));
	}
	CHECK(boxGround == 1);
	CHECK(boxGroundExit == 0);	// Resting long enough to fall asleep, it still touches
	CHECK(ballZoneEnter == 1);
	CHECK(ballZoneExit == 1);
	CHECK(ball.GetTransform().Translation.y == doctest::Approx(0.25f).epsilon(0.02));	// Passed through the zone

	// Lifted off the ground, the box's touch ends: one exit.
	box.GetTransform().Translation = { 0.0f, 10.0f, 0.0f };
	world.World->TeleportSimulatedBody(box);
	const std::vector<ContactEvent> after = world.RunCollecting(0.2f);
	CHECK(Count(after, ContactEventType::CollisionExit) == 1);
}

TEST_CASE("2D bodies: kinematic ones push, fixed rotation holds, mass weighs, scale sizes and gravity can pull sideways")
{
	SUBCASE("a kinematic platform moved by its entity carries a box up")
	{
		World2D world;
		Entity lift = world.AddBox("Lift", { 0.0f, 1.0f, 0.0f }, RigidBodyType::Kinematic);
		lift.GetComponent<BoxCollider2DComponent>().HalfExtents = { 2.0f, 0.25f };
		Entity box = world.AddBox("Box", { 0.0f, 2.0f, 0.0f });
		world.World->OnRuntimeStart();
		world.Run(1.0f);
		CHECK(box.GetTransform().Translation.y == doctest::Approx(1.75f).epsilon(0.02));
		for (int frame = 0; frame < 60; frame++)
		{
			lift.GetTransform().Translation.y += 2.0f / 60.0f;
			world.World->OnUpdateRuntime(1.0f / 60.0f);
		}
		CHECK(box.GetTransform().Translation.y > 3.4f);
	}

	SUBCASE("a kinematic platform moved sideways carries a box asleep on it")
	{
		World2D world;
		Entity lift = world.AddBox("Lift", { 0.0f, 1.0f, 0.0f }, RigidBodyType::Kinematic);
		lift.GetComponent<BoxCollider2DComponent>().HalfExtents = { 2.0f, 0.25f };
		Entity box = world.AddBox("Box", { 0.0f, 2.0f, 0.0f });
		box.GetComponent<RigidBody2DComponent>().Friction = 1.0f;
		world.World->OnRuntimeStart();
		world.Run(2.0f);
		for (int frame = 0; frame < 60; frame++)
		{
			lift.GetTransform().Translation.x += 1.0f / 60.0f;
			world.World->OnUpdateRuntime(1.0f / 60.0f);
		}
		world.Run(0.5f);
		CHECK(box.GetTransform().Translation.x == doctest::Approx(1.0f).epsilon(0.1));
		CHECK(box.GetTransform().Translation.y == doctest::Approx(1.75f).epsilon(0.02));
	}

	SUBCASE("a kinematic platform a script moves carries its box too; teleporting it jumps it")
	{
		// Scripts move entities through Scene::TeleportSimulatedBody: a kinematic body isn't jumped
		// there, it follows at the next step, so what rests on it rides along.
		World2D world;
		Entity lift = world.AddBox("Lift", { 0.0f, 1.0f, 0.0f }, RigidBodyType::Kinematic);
		lift.GetComponent<BoxCollider2DComponent>().HalfExtents = { 2.0f, 0.25f };
		Entity box = world.AddBox("Box", { 0.0f, 2.0f, 0.0f });
		box.GetComponent<RigidBody2DComponent>().Friction = 1.0f;
		world.World->OnRuntimeStart();
		world.Run(2.0f);
		for (int frame = 0; frame < 60; frame++)
		{
			lift.GetTransform().Translation.x += 1.0f / 60.0f;
			world.World->TeleportSimulatedBody(lift);
			world.World->OnUpdateRuntime(1.0f / 60.0f);
		}
		world.Run(0.5f);
		CHECK(box.GetTransform().Translation.x == doctest::Approx(1.0f).epsilon(0.1));

		Physics2DWorld& physics = *world.World->GetPhysics2DWorld();
		RaycastHit hit;
		lift.GetTransform().Translation = { 20.0f, 1.0f, 0.0f };
		world.World->TeleportSimulatedBody(lift, true);
		REQUIRE(physics.Raycast({ 20.0f, 5.0f }, { 0.0f, -1.0f }, 10.0f, hit));
		CHECK(hit.Entity == lift.GetUUID());
	}

	SUBCASE("fixed rotation doesn't turn; a free body does")
	{
		World2D world;
		Entity fixedBox = world.AddBox("Fixed", { -3.0f, 4.0f, 0.0f });
		fixedBox.GetComponent<RigidBody2DComponent>().FixedRotation = true;
		Entity freeBox = world.AddBox("Free", { 3.0f, 4.0f, 0.0f });
		world.World->OnRuntimeStart();
		world.World->GetPhysics2DWorld()->SetAngularVelocity(fixedBox, 5.0f);
		world.World->GetPhysics2DWorld()->SetAngularVelocity(freeBox, 5.0f);
		world.Run(0.1f);
		CHECK(std::abs(AngleAroundZ(fixedBox)) < 1e-4f);
		CHECK(std::abs(AngleAroundZ(freeBox)) > 0.2f);
	}

	SUBCASE("the same impulse moves a heavier body slower")
	{
		World2D world;
		world.World->GetSettings().Gravity = glm::vec3(0.0f);
		Entity light = world.AddBox("Light", { 0.0f, 5.0f, 0.0f });
		Entity heavy = world.AddBox("Heavy", { 0.0f, 8.0f, 0.0f });
		heavy.GetComponent<RigidBody2DComponent>().Mass = 4.0f;
		world.World->OnRuntimeStart();
		world.World->GetPhysics2DWorld()->AddImpulse(light, { 2.0f, 0.0f });
		world.World->GetPhysics2DWorld()->AddImpulse(heavy, { 2.0f, 0.0f });
		CHECK(world.World->GetPhysics2DWorld()->GetLinearVelocity(light).x == doctest::Approx(2.0f));
		CHECK(world.World->GetPhysics2DWorld()->GetLinearVelocity(heavy).x == doctest::Approx(0.5f));
	}

	SUBCASE("a scaled entity's collider is scaled with it")
	{
		World2D world;
		Entity big = world.AddBox("Big", { 0.0f, 4.0f, 0.0f });
		big.GetTransform().Scale = { 2.0f, 3.0f, 1.0f };
		world.World->OnRuntimeStart();
		world.Run(3.0f);
		CHECK(big.GetTransform().Translation.y == doctest::Approx(1.5f).epsilon(0.02));
		CHECK(big.GetTransform().Scale == glm::vec3(2.0f, 3.0f, 1.0f));
	}

	SUBCASE("gravity is the scene's on X and Y")
	{
		World2D world;
		world.World->GetSettings().Gravity = glm::vec3(4.0f, 0.0f, -50.0f);
		Entity box = world.AddBox("Box", { 0.0f, 5.0f, 0.0f });
		world.World->OnRuntimeStart();
		world.Run(1.0f);
		CHECK(box.GetTransform().Translation.x == doctest::Approx(2.0f).epsilon(0.05));	// 0.5 * 4 * 1^2
		CHECK(box.GetTransform().Translation.y == doctest::Approx(5.0f));
		CHECK(box.GetTransform().Translation.z == 0.0f);
	}
}

TEST_CASE("2D rays hit the nearest collider and can pass through one entity")
{
	World2D world;
	Entity box = world.AddBox("Box", { 0.0f, 3.0f, 0.0f }, RigidBodyType::Static);
	world.World->OnRuntimeStart();
	Physics2DWorld& physics = *world.World->GetPhysics2DWorld();
	RaycastHit hit;
	REQUIRE(physics.Raycast({ 0.0f, 10.0f }, { 0.0f, -1.0f }, 100.0f, hit));
	CHECK(hit.Entity == box.GetUUID());
	CHECK(hit.Distance == doctest::Approx(6.5f));
	CHECK(hit.Point.y == doctest::Approx(3.5f));
	CHECK(hit.Normal.y == doctest::Approx(1.0f));
	REQUIRE(physics.Raycast({ 0.0f, 10.0f }, { 0.0f, -5.0f }, 100.0f, hit, box.GetUUID()));
	CHECK(hit.Entity == world.Ground.GetUUID());
	CHECK(hit.Distance == doctest::Approx(10.0f));
	CHECK_FALSE(physics.Raycast({ 0.0f, 10.0f }, { 0.0f, 1.0f }, 100.0f, hit));
	CHECK_FALSE(physics.Raycast({ 0.0f, 10.0f }, { 0.0f, -1.0f }, 3.0f, hit));
	CHECK_FALSE(physics.Raycast({ 0.0f, 10.0f }, { 0.0f, 0.0f }, 100.0f, hit));
	CHECK_FALSE(physics.Raycast({ std::nanf(""), 10.0f }, { 0.0f, -1.0f }, 100.0f, hit));
}

TEST_CASE("2D rays pass through triggers, as 3D rays do")
{
	World2D world;
	Entity zone = world.AddBox("Zone", { 0.0f, 3.0f, 0.0f }, RigidBodyType::Static);
	zone.GetComponent<RigidBody2DComponent>().IsTrigger = true;
	world.World->OnRuntimeStart();
	RaycastHit hit;
	REQUIRE(world.World->GetPhysics2DWorld()->Raycast({ 0.0f, 10.0f }, { 0.0f, -1.0f }, 100.0f, hit));
	CHECK(hit.Entity == world.Ground.GetUUID());
}

TEST_CASE("2D bodies leave with their entity: turned off, destroyed, or without a collider")
{
	World2D world;
	Entity box = world.AddBox("Box", { 0.0f, 4.0f, 0.0f });
	Entity bare = world.World->CreateEntity("No Collider");
	bare.AddComponent<RigidBody2DComponent>();
	world.World->OnRuntimeStart();
	Physics2DWorld& physics = *world.World->GetPhysics2DWorld();
	CHECK_FALSE(physics.HasBody(bare));

	world.World->SetActive(box, false);
	world.Run(0.5f);
	CHECK_FALSE(physics.HasBody(box));
	CHECK(box.GetTransform().Translation.y == doctest::Approx(4.0f));	// Turned off, it stays put
	world.World->SetActive(box, true);
	world.Run(3.0f);
	CHECK(physics.HasBody(box));
	CHECK(box.GetTransform().Translation.y == doctest::Approx(0.5f).epsilon(0.02));

	world.World->DestroyEntity(box);
	const std::vector<ContactEvent> events = world.RunCollecting(0.1f);
	CHECK(physics.GetBodyCount() == 1);
	CHECK(Count(events, ContactEventType::CollisionExit) == 0);

	// Its RigidBody2D removed during play (the Inspector does it without the script API's help).
	Entity removed = world.AddBox("Removed", { 2.0f, 4.0f, 0.0f });
	world.Run(0.1f);
	REQUIRE(physics.HasBody(removed));
	removed.RemoveComponent<RigidBody2DComponent>();
	world.Run(0.5f);
	CHECK_FALSE(physics.HasBody(removed));
	CHECK(physics.GetBodyCount() == 1);
}

TEST_CASE("2D bodies move smoothly between physics steps at any frame rate, and turn the short way")
{
	World2D world;
	world.World->GetSettings().PhysicsInterpolation = true;
	Entity box = world.AddBox("Box", { 0.0f, 20.0f, 0.0f });
	world.World->OnRuntimeStart();
	std::vector<float> heights;
	for (int frame = 0; frame < 60; frame++)
	{
		world.World->OnUpdateRuntime(1.0f / 144.0f);
		heights.push_back(box.GetTransform().Translation.y);
	}
	int still = 0;
	for (size_t i = 4; i < heights.size(); i++)
		still += heights[i] == heights[i - 1];
	CHECK(still == 0);

	// Teleported, it's shown where it was put, with nothing blended across the jump.
	box.GetTransform().Translation = { 5.0f, 10.0f, 0.0f };
	world.World->TeleportSimulatedBody(box);
	world.World->OnUpdateRuntime(1.0f / 144.0f);
	CHECK(box.GetTransform().Translation.x == doctest::Approx(5.0f));
	CHECK(box.GetTransform().Translation.y > 9.9f);
}

TEST_CASE("A 2D body keeps its entity's tilt and turns it around Z")
{
	World2D world;
	world.World->GetSettings().Gravity = glm::vec3(0.0f);
	Entity box = world.AddBox("Box", { 0.0f, 5.0f, 0.0f });
	// Turned 30 degrees around Z, and tipped 20 around X (a sprite leaning toward the camera).
	box.GetTransform().SetRotation(glm::angleAxis(glm::radians(30.0f), glm::vec3(0, 0, 1)) * glm::angleAxis(glm::radians(20.0f), glm::vec3(1, 0, 0)));
	world.World->OnRuntimeStart();
	world.World->GetPhysics2DWorld()->SetAngularVelocity(box, glm::radians(90.0f));
	world.Run(0.5f);
	CHECK(glm::degrees(AngleAroundZ(box)) == doctest::Approx(75.0f).epsilon(0.02));
	// The tip stays: the box's own Y axis still leans 20 degrees out of the X-Y plane.
	const glm::vec3 up = box.GetTransform().GetRotation() * glm::vec3(0.0f, 1.0f, 0.0f);
	CHECK(glm::degrees(std::asin(up.z)) == doctest::Approx(20.0f).epsilon(0.01));
}

TEST_CASE("2D physics components are saved and loaded")
{
	Scene scene("Saved 2D");
	Entity entity = scene.CreateEntity("Body");
	RigidBody2DComponent& body = entity.AddComponent<RigidBody2DComponent>();
	body.Type = RigidBodyType::Kinematic;
	body.Mass = 3.0f;
	body.LinearDamping = 0.5f;
	body.AngularDamping = 0.25f;
	body.GravityScale = -1.0f;
	body.Friction = 0.1f;
	body.Restitution = 0.8f;
	body.IsTrigger = true;
	body.FixedRotation = true;
	body.ContinuousCollision = true;
	body.OneWay = true;
	entity.AddComponent<BoxCollider2DComponent>() = { glm::vec2(1.0f, 2.0f), glm::vec2(0.5f, -0.5f) };
	entity.AddComponent<CircleCollider2DComponent>() = { 0.75f, glm::vec2(0.1f, 0.2f) };
	entity.AddComponent<CapsuleCollider2DComponent>() = { 0.3f, 0.6f, glm::vec2(-0.1f, 0.0f) };

	const Json json = SceneSerializer::SerializeToJson(scene);
	Scene loaded("Loaded");
	REQUIRE(SceneSerializer::DeserializeFromJson(loaded, json));
	Entity read = loaded.TryGetEntityByUUID(entity.GetUUID());
	REQUIRE(read);
	const RigidBody2DComponent& readBody = read.GetComponent<RigidBody2DComponent>();
	CHECK(readBody.Type == RigidBodyType::Kinematic);
	CHECK(readBody.Mass == 3.0f);
	CHECK(readBody.LinearDamping == 0.5f);
	CHECK(readBody.AngularDamping == 0.25f);
	CHECK(readBody.GravityScale == -1.0f);
	CHECK(readBody.Friction == 0.1f);
	CHECK(readBody.Restitution == 0.8f);
	CHECK(readBody.IsTrigger);
	CHECK(readBody.FixedRotation);
	CHECK(readBody.ContinuousCollision);
	CHECK(readBody.OneWay);
	CHECK(read.GetComponent<BoxCollider2DComponent>().HalfExtents == glm::vec2(1.0f, 2.0f));
	CHECK(read.GetComponent<BoxCollider2DComponent>().Offset == glm::vec2(0.5f, -0.5f));
	CHECK(read.GetComponent<CircleCollider2DComponent>().Radius == 0.75f);
	CHECK(read.GetComponent<CapsuleCollider2DComponent>().HalfHeight == 0.6f);
	CHECK(read.GetComponent<CapsuleCollider2DComponent>().Offset == glm::vec2(-0.1f, 0.0f));
	CHECK(SceneSerializer::SerializeToJson(loaded)["Entities"].dump() == json["Entities"].dump());
}

TEST_CASE("One-way 2D platforms: bodies jump up through them and land on top, pass the sides, and drop through on request")
{
	World2D world;
	// A thin one-way platform whose top is at y = 3.25, and a box on the ground under it.
	Entity platform = world.AddBox("Platform", { 0.0f, 3.0f, 0.0f }, RigidBodyType::Static);
	platform.GetComponent<RigidBody2DComponent>().OneWay = true;
	platform.GetComponent<BoxCollider2DComponent>().HalfExtents = { 2.0f, 0.25f };
	Entity box = world.AddBox("Box", { 0.0f, 0.5f, 0.0f });
	box.GetComponent<RigidBody2DComponent>().FixedRotation = true;
	world.World->OnRuntimeStart();
	Physics2DWorld& physics = *world.World->GetPhysics2DWorld();
	world.Run(0.5f);
	REQUIRE(box.GetTransform().Translation.y == doctest::Approx(0.5f).epsilon(0.02));

	SUBCASE("Up through from below, then landing on its top")
	{
		physics.SetLinearVelocity(box, { 0.0f, 10.0f });
		std::vector<ContactEvent> events = world.RunCollecting(0.25f);
		CHECK(box.GetTransform().Translation.y > 2.5f);		// Into it, not stopped under it (at 2.25)
		events = world.RunCollecting(2.5f);
		CHECK(box.GetTransform().Translation.y == doctest::Approx(3.75f).epsilon(0.02));
		CHECK(Count(events, ContactEventType::CollisionEnter) == 1);	// Only the landing touches it

		// Asked to drop through, it falls back to the ground, and then lands on platforms again.
		physics.DropThrough(box, 0.25f);
		CHECK(physics.IsDroppingThrough(box));
		world.Run(1.5f);
		CHECK_FALSE(physics.IsDroppingThrough(box));
		CHECK(box.GetTransform().Translation.y == doctest::Approx(0.5f).epsilon(0.02));
		physics.SetLinearVelocity(box, { 0.0f, 10.0f });
		world.Run(2.5f);
		CHECK(box.GetTransform().Translation.y == doctest::Approx(3.75f).epsilon(0.02));
	}

	SUBCASE("Falling fast from high up still lands")
	{
		box.GetTransform().Translation = { 0.0f, 40.0f, 0.0f };
		physics.TeleportToEntity(box);
		physics.SetLinearVelocity(box, { 0.0f, -20.0f });
		world.Run(3.0f);
		CHECK(box.GetTransform().Translation.y == doctest::Approx(3.75f).epsilon(0.02));
	}

	SUBCASE("Bodies cross it from the side")
	{
		box.GetComponent<RigidBody2DComponent>().GravityScale = 0.0f;
		physics.ApplyBodySettings(box);
		box.GetTransform().Translation = { -5.0f, 3.0f, 0.0f };
		physics.TeleportToEntity(box);
		physics.SetLinearVelocity(box, { 6.0f, 0.0f });
		const std::vector<ContactEvent> events = world.RunCollecting(2.0f);
		CHECK(box.GetTransform().Translation.x > 5.0f);
		CHECK(Count(events, ContactEventType::CollisionEnter) == 0);
	}

	SUBCASE("Turned solid during play, it blocks from below; turned upside down, bodies fall through it")
	{
		platform.GetComponent<RigidBody2DComponent>().OneWay = false;
		physics.ApplyBodySettings(platform);
		physics.SetLinearVelocity(box, { 0.0f, 10.0f });
		world.Run(0.25f);
		CHECK(box.GetTransform().Translation.y < 2.3f);	// Its top stopped at the platform's bottom

		platform.GetComponent<RigidBody2DComponent>().OneWay = true;
		physics.ApplyBodySettings(platform);
		platform.GetTransform().SetRotation(glm::angleAxis(glm::pi<float>(), glm::vec3(0.0f, 0.0f, 1.0f)));
		world.Run(1.0f);
		box.GetTransform().Translation = { 0.0f, 6.0f, 0.0f };
		physics.TeleportToEntity(box);
		world.Run(2.0f);
		CHECK(box.GetTransform().Translation.y == doctest::Approx(0.5f).epsilon(0.02));
	}

	SUBCASE("A box rides a kinematic one-way platform as it rises")
	{
		platform.GetComponent<RigidBody2DComponent>().Type = RigidBodyType::Kinematic;
		world.World->OnRuntimeStop();
		world.World->OnRuntimeStart();
		Physics2DWorld& restarted = *world.World->GetPhysics2DWorld();
		restarted.SetLinearVelocity(box, { 0.0f, 10.0f });
		world.Run(2.5f);
		REQUIRE(box.GetTransform().Translation.y == doctest::Approx(3.75f).epsilon(0.02));
		for (int frame = 0; frame < 60; frame++)
		{
			platform.GetTransform().Translation.y += 2.0f / 60.0f;
			world.Run(1.0f / 60.0f);
		}
		world.Run(1.0f);	// It flies a little as the platform stops, and lands again
		CHECK(box.GetTransform().Translation.y == doctest::Approx(5.75f).epsilon(0.02));
	}
}
