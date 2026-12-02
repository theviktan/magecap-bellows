#include <doctest/doctest.h>

#include "Bellows/Physics/PhysicsWorld.h"
#include "Bellows/Scene/Entity.h"
#include "Bellows/Scene/Scene.h"
#include "Bellows/Scene/SceneSerializer.h"

#include <glm/gtc/constants.hpp>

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

	// A 40 m floor whose top is at y = 0.
	Entity CreateFloor(Scene& scene)
	{
		return CreateBox(scene, "Floor", { 0.0f, -0.5f, 0.0f }, { 20.0f, 0.5f, 20.0f });
	}

	// A 1.8 m character (radius 0.3) standing with its feet at 'feet'.
	Entity CreateCharacter(Scene& scene, const glm::vec3& feet)
	{
		Entity character = scene.CreateEntity("Hero");
		character.GetTransform().Translation = feet;
		character.AddComponent<CharacterControllerComponent>();
		return character;
	}

	// Steps the scene; every contact event of every step goes into 'events' when given.
	void Simulate(Scene& scene, float seconds, std::vector<ContactEvent>* events = nullptr)
	{
		const float timestep = scene.GetSettings().FixedTimestep;
		for (float t = 0.0f; t < seconds; t += timestep)
		{
			scene.OnUpdateRuntime(timestep);
			if (events)
			{
				const std::vector<ContactEvent>& step = scene.GetPhysicsWorld()->GetContactEvents();
				events->insert(events->end(), step.begin(), step.end());
			}
		}
	}

	glm::vec3 Position(Scene& scene, Entity entity)
	{
		return glm::vec3(scene.GetWorldTransform(entity)[3]);
	}

	int CountEvents(const std::vector<ContactEvent>& events, ContactEventType type, UUID a, UUID b)
	{
		int count = 0;
		for (const ContactEvent& event : events)
		{
			if (event.Type == type && ((event.EntityA == a && event.EntityB == b) || (event.EntityA == b && event.EntityB == a)))
				count++;
		}
		return count;
	}

}

TEST_CASE("A character controller falls with gravity, lands on the ground and stands there")
{
	Ref<Scene> scene = CreateRef<Scene>();
	Entity floor = CreateFloor(*scene);
	Entity hero = CreateCharacter(*scene, { 0.0f, 2.0f, 0.0f });
	scene->OnRuntimeStart();
	REQUIRE(scene->GetPhysicsWorld()->HasCharacter(hero));
	CHECK(scene->GetPhysicsWorld()->GetCharacterCount() == 1);

	Simulate(*scene, 0.2f);
	const CharacterControllerComponent& controller = hero.GetComponent<CharacterControllerComponent>();
	CHECK_FALSE(controller.RuntimeGrounded);
	CHECK(controller.RuntimeVelocity.y < -1.0f);
	CHECK(Position(*scene, hero).y < 2.0f);

	Simulate(*scene, 1.5f);
	// Its feet rest on the floor, a padding's width (2 cm) above it at most, and it no longer falls.
	CHECK(Position(*scene, hero).y == doctest::Approx(0.0f).epsilon(0.03));
	CHECK(controller.RuntimeGrounded);
	CHECK_FALSE(controller.RuntimeOnSteepSlope);
	CHECK(controller.RuntimeVelocity.y == 0.0f);
	CHECK(controller.RuntimeGroundEntity == floor.GetUUID());
	CHECK(controller.RuntimeGroundNormal.y == doctest::Approx(1.0f));
	CHECK(glm::length(controller.RuntimeActualVelocity) < 0.01f);

	// Standing still, it stays exactly where it is.
	const glm::vec3 standing = Position(*scene, hero);
	Simulate(*scene, 1.0f);
	CHECK(glm::length(Position(*scene, hero) - standing) < 1e-4f);
	scene->OnRuntimeStop();
}

TEST_CASE("A character controller walks at its velocity, and a wall stops it while it slides along")
{
	Ref<Scene> scene = CreateRef<Scene>();
	CreateFloor(*scene);
	// A wall across +X, its face at x = 2.
	Entity wall = CreateBox(*scene, "Wall", { 2.5f, 1.0f, 0.0f }, { 0.5f, 1.0f, 10.0f });
	Entity hero = CreateCharacter(*scene, { 0.0f, 0.0f, 0.0f });
	scene->OnRuntimeStart();
	Simulate(*scene, 0.2f);
	CharacterControllerComponent& controller = hero.GetComponent<CharacterControllerComponent>();
	REQUIRE(controller.RuntimeGrounded);

	SUBCASE("Walking on open ground, it covers velocity times the time")
	{
		controller.RuntimeVelocity = { 0.0f, 0.0f, -2.0f };
		Simulate(*scene, 1.0f);
		const glm::vec3 position = Position(*scene, hero);
		CHECK(position.z == doctest::Approx(-2.0f).epsilon(0.03));
		CHECK(std::abs(position.x) < 1e-3f);
		CHECK(position.y == doctest::Approx(0.0f).epsilon(0.03));
		CHECK(controller.RuntimeActualVelocity.z == doctest::Approx(-2.0f).epsilon(0.03));
		// Its velocity is still what the script set.
		CHECK(controller.RuntimeVelocity == glm::vec3(0.0f, 0.0f, -2.0f));
	}

	SUBCASE("Walking into the wall at a slant, it stops at the wall and slides along it, and hears the collision once")
	{
		std::vector<ContactEvent> events;
		controller.RuntimeVelocity = { 3.0f, 0.0f, 1.0f };
		Simulate(*scene, 1.5f, &events);
		const glm::vec3 position = Position(*scene, hero);
		// Its side (0.3 m out) stays at the wall's face, 2 cm of padding off it.
		CHECK(position.x < 2.0f - 0.3f + 0.001f);
		CHECK(position.x > 2.0f - 0.3f - 0.05f);
		CHECK(position.z > 1.3f);
		CHECK(std::abs(controller.RuntimeActualVelocity.x) < 0.05f);
		CHECK(CountEvents(events, ContactEventType::CollisionEnter, hero.GetUUID(), wall.GetUUID()) == 1);
		CHECK(CountEvents(events, ContactEventType::CollisionExit, hero.GetUUID(), wall.GetUUID()) == 0);

		// Walking away, it leaves the wall once.
		events.clear();
		controller.RuntimeVelocity = { -3.0f, 0.0f, 0.0f };
		Simulate(*scene, 0.5f, &events);
		CHECK(CountEvents(events, ContactEventType::CollisionExit, hero.GetUUID(), wall.GetUUID()) == 1);
		CHECK(CountEvents(events, ContactEventType::CollisionEnter, hero.GetUUID(), wall.GetUUID()) == 0);
	}
	scene->OnRuntimeStop();
}

TEST_CASE("A character controller steps up stairs as high as its step height, and not higher")
{
	Ref<Scene> scene = CreateRef<Scene>();
	CreateFloor(*scene);
	// A 20 cm step from x = 1 on, and a 50 cm block from x = 1 on along z = 5.
	CreateBox(*scene, "Step", { 3.0f, 0.1f, 0.0f }, { 2.0f, 0.1f, 1.0f });
	CreateBox(*scene, "Block", { 3.0f, 0.25f, 5.0f }, { 2.0f, 0.25f, 1.0f });
	Entity onStep = CreateCharacter(*scene, { 0.0f, 0.0f, 0.0f });
	Entity atBlock = CreateCharacter(*scene, { 0.0f, 0.0f, 5.0f });
	scene->OnRuntimeStart();
	Simulate(*scene, 0.2f);
	onStep.GetComponent<CharacterControllerComponent>().RuntimeVelocity = { 2.0f, 0.0f, 0.0f };
	atBlock.GetComponent<CharacterControllerComponent>().RuntimeVelocity = { 2.0f, 0.0f, 0.0f };
	Simulate(*scene, 1.5f);

	// Up the step: on its top, 20 cm up, and on the ground still.
	CHECK(Position(*scene, onStep).x > 2.5f);
	CHECK(Position(*scene, onStep).y == doctest::Approx(0.2f).epsilon(0.05));
	CHECK(onStep.GetComponent<CharacterControllerComponent>().RuntimeGrounded);
	// The block is taller than 30 cm: it stops there.
	CHECK(Position(*scene, atBlock).x < 0.71f);
	CHECK(Position(*scene, atBlock).y == doctest::Approx(0.0f).epsilon(0.03));

	SUBCASE("With a higher step height, it climbs the block too")
	{
		atBlock.GetComponent<CharacterControllerComponent>().StepHeight = 0.6f;
		Simulate(*scene, 1.0f);
		CHECK(Position(*scene, atBlock).x > 1.5f);
		CHECK(Position(*scene, atBlock).y == doctest::Approx(0.5f).epsilon(0.05));
	}
	scene->OnRuntimeStop();
}

TEST_CASE("A character controller walks up slopes up to its max slope, and slides down steeper ones")
{
	Ref<Scene> scene = CreateRef<Scene>();
	CreateFloor(*scene);
	// Two 10 m ramps rising toward +X from x = 1: one at 30 degrees, one at 60.
	auto ramp = [&](const char* name, float degrees, float z)
	{
		const float angle = glm::radians(degrees);
		const glm::vec3 middle(1.0f + 5.0f * std::cos(angle), 5.0f * std::sin(angle), z);
		Entity slope = CreateBox(*scene, name, middle - glm::vec3(-std::sin(angle), std::cos(angle), 0.0f) * 0.1f, { 5.0f, 0.1f, 1.0f });
		slope.GetTransform().SetRotationEuler({ 0.0f, 0.0f, angle });
		return slope;
	};
	ramp("Gentle", 30.0f, 0.0f);
	ramp("Steep", 60.0f, 6.0f);
	Entity walker = CreateCharacter(*scene, { 0.0f, 0.0f, 0.0f });
	Entity climber = CreateCharacter(*scene, { 0.0f, 0.0f, 6.0f });
	scene->OnRuntimeStart();
	Simulate(*scene, 0.2f);
	walker.GetComponent<CharacterControllerComponent>().RuntimeVelocity = { 2.0f, 0.0f, 0.0f };
	climber.GetComponent<CharacterControllerComponent>().RuntimeVelocity = { 2.0f, 0.0f, 0.0f };
	Simulate(*scene, 2.0f);

	// Up the gentle ramp: well above the floor, on ground it can walk on.
	CHECK(Position(*scene, walker).y > 1.0f);
	CHECK(walker.GetComponent<CharacterControllerComponent>().RuntimeGrounded);
	CHECK(walker.GetComponent<CharacterControllerComponent>().RuntimeGroundNormal.y == doctest::Approx(std::cos(glm::radians(30.0f))).epsilon(0.02));
	// The steep one stops it near its foot.
	CHECK(Position(*scene, climber).y < 0.5f);
	CHECK(Position(*scene, climber).x < 1.5f);

	SUBCASE("Put on the steep ramp, it slides down it")
	{
		const float angle = glm::radians(60.0f);
		const glm::vec3 onRamp = glm::vec3(1.0f + 3.0f * std::cos(angle), 3.0f * std::sin(angle), 6.0f) + glm::vec3(-std::sin(angle), std::cos(angle), 0.0f) * 0.32f
			- glm::vec3(0.0f, 0.3f, 0.0f);
		climber.GetComponent<CharacterControllerComponent>().RuntimeVelocity = glm::vec3(0.0f);
		climber.GetTransform().Translation = onRamp;
		scene->TeleportSimulatedBody(climber);
		Simulate(*scene, 0.3f);
		CHECK(climber.GetComponent<CharacterControllerComponent>().RuntimeOnSteepSlope);
		CHECK_FALSE(climber.GetComponent<CharacterControllerComponent>().RuntimeGrounded);
		CHECK(Position(*scene, climber).y < onRamp.y - 0.1f);
	}
	scene->OnRuntimeStop();
}

TEST_CASE("A character controller jumps only from the ground, rises, and lands again")
{
	Ref<Scene> scene = CreateRef<Scene>();
	CreateFloor(*scene);
	Entity hero = CreateCharacter(*scene, { 0.0f, 0.0f, 0.0f });
	scene->OnRuntimeStart();
	Simulate(*scene, 0.2f);
	CharacterControllerComponent& controller = hero.GetComponent<CharacterControllerComponent>();
	REQUIRE(controller.RuntimeGrounded);

	// A jump at 5 m/s under 9.81 m/s^2 peaks at 1.27 m; in 60 steps a second, at about 1.23 m.
	controller.RuntimeVelocity.y = 5.0f;
	float highest = 0.0f;
	const float timestep = scene->GetSettings().FixedTimestep;
	for (float t = 0.0f; t < 0.4f; t += timestep)
	{
		scene->OnUpdateRuntime(timestep);
		highest = std::max(highest, Position(*scene, hero).y);
	}
	CHECK_FALSE(controller.RuntimeGrounded);
	for (float t = 0.0f; t < 1.0f; t += timestep)
	{
		scene->OnUpdateRuntime(timestep);
		highest = std::max(highest, Position(*scene, hero).y);
	}
	CHECK(highest == doctest::Approx(1.23f).epsilon(0.01));
	CHECK(controller.RuntimeGrounded);
	CHECK(Position(*scene, hero).y == doctest::Approx(0.0f).epsilon(0.03));
	scene->OnRuntimeStop();
}

TEST_CASE("A character controller stops rising when its head meets a ceiling")
{
	Ref<Scene> scene = CreateRef<Scene>();
	CreateFloor(*scene);
	// A ceiling 2.2 m up: 40 cm over a standing head.
	CreateBox(*scene, "Ceiling", { 0.0f, 2.7f, 0.0f }, { 5.0f, 0.5f, 5.0f });
	Entity hero = CreateCharacter(*scene, { 0.0f, 0.0f, 0.0f });
	scene->OnRuntimeStart();
	Simulate(*scene, 0.2f);
	CharacterControllerComponent& controller = hero.GetComponent<CharacterControllerComponent>();
	controller.RuntimeVelocity.y = 6.0f;
	Simulate(*scene, 0.15f);
	// The head reached the ceiling and its rise stopped there, instead of hanging under it.
	CHECK(Position(*scene, hero).y > 0.3f);
	CHECK(Position(*scene, hero).y < 0.41f);
	CHECK(controller.RuntimeVelocity.y <= 0.0f);
	Simulate(*scene, 1.0f);
	CHECK(controller.RuntimeGrounded);
	scene->OnRuntimeStop();
}

TEST_CASE("A character controller rides a moving platform")
{
	Ref<Scene> scene = CreateRef<Scene>();
	// A kinematic 4 m platform whose top is at y = 1, and the character on it.
	Entity platform = CreateBox(*scene, "Platform", { 0.0f, 0.5f, 0.0f }, { 2.0f, 0.5f, 2.0f }, RigidBodyType::Kinematic);
	Entity hero = CreateCharacter(*scene, { 0.0f, 1.0f, 0.0f });
	scene->OnRuntimeStart();
	Simulate(*scene, 0.2f);
	REQUIRE(hero.GetComponent<CharacterControllerComponent>().RuntimeGrounded);
	REQUIRE(hero.GetComponent<CharacterControllerComponent>().RuntimeGroundEntity == platform.GetUUID());

	// The platform slides 1.5 m along +X over 1.5 s, as a script moving it each frame would.
	const float timestep = scene->GetSettings().FixedTimestep;
	for (float t = 0.0f; t < 1.5f; t += timestep)
	{
		platform.GetTransform().Translation.x += 1.0f * timestep;
		scene->OnUpdateRuntime(timestep);
	}
	// It went with the platform (the platform's last move is a step ahead of it), still standing on it.
	CHECK(Position(*scene, hero).x == doctest::Approx(1.5f).epsilon(0.05));
	CHECK(Position(*scene, hero).y == doctest::Approx(1.0f).epsilon(0.03));
	CHECK(hero.GetComponent<CharacterControllerComponent>().RuntimeGrounded);
	// Its own velocity is still none: the ride isn't its walking.
	CHECK(hero.GetComponent<CharacterControllerComponent>().RuntimeVelocity == glm::vec3(0.0f));
	scene->OnRuntimeStop();
}

TEST_CASE("Triggers notice a character controller, raycasts hit it, and it pushes dynamic bodies")
{
	Ref<Scene> scene = CreateRef<Scene>();
	CreateFloor(*scene);
	Entity coin = CreateBox(*scene, "Coin", { 2.0f, 0.5f, 0.0f }, glm::vec3(0.3f));
	coin.GetComponent<RigidBodyComponent>().IsTrigger = true;
	Entity hero = CreateCharacter(*scene, { 0.0f, 0.0f, 0.0f });
	scene->OnRuntimeStart();
	Simulate(*scene, 0.2f);

	SUBCASE("Walking through a trigger, it enters and leaves it once each")
	{
		std::vector<ContactEvent> events;
		hero.GetComponent<CharacterControllerComponent>().RuntimeVelocity = { 2.0f, 0.0f, 0.0f };
		Simulate(*scene, 2.0f, &events);
		CHECK(Position(*scene, hero).x > 3.5f);
		CHECK(CountEvents(events, ContactEventType::TriggerEnter, hero.GetUUID(), coin.GetUUID()) == 1);
		CHECK(CountEvents(events, ContactEventType::TriggerExit, hero.GetUUID(), coin.GetUUID()) == 1);
		// The trigger doesn't stop it, and isn't a collision.
		CHECK(CountEvents(events, ContactEventType::CollisionEnter, hero.GetUUID(), coin.GetUUID()) == 0);
	}

	SUBCASE("A raycast hits it, and one that ignores it goes on to the floor")
	{
		RaycastHit hit;
		REQUIRE(scene->GetPhysicsWorld()->Raycast({ 0.0f, 5.0f, 0.0f }, { 0.0f, -1.0f, 0.0f }, 10.0f, hit));
		CHECK(hit.Entity == hero.GetUUID());
		CHECK(hit.Point.y == doctest::Approx(1.8f).epsilon(0.03));
		REQUIRE(scene->GetPhysicsWorld()->Raycast({ 0.0f, 5.0f, 0.0f }, { 0.0f, -1.0f, 0.0f }, 10.0f, hit, hero.GetUUID()));
		CHECK(hit.Entity != hero.GetUUID());
		CHECK(hit.Point.y == doctest::Approx(0.0f).epsilon(0.01));
	}

	SUBCASE("Walking into a light box pushes it; with no push strength it can't")
	{
		Entity crate = CreateBox(*scene, "Crate", { 0.0f, 0.25f, 1.5f }, glm::vec3(0.25f), RigidBodyType::Dynamic);
		crate.GetComponent<RigidBodyComponent>().Mass = 5.0f;
		Simulate(*scene, 0.3f);
		hero.GetComponent<CharacterControllerComponent>().RuntimeVelocity = { 0.0f, 0.0f, 1.5f };
		Simulate(*scene, 1.5f);
		CHECK(Position(*scene, crate).z > 2.0f);

		hero.GetComponent<CharacterControllerComponent>().PushStrength = 0.0f;
		Simulate(*scene, 0.2f);
		const float crateZ = Position(*scene, crate).z;
		Simulate(*scene, 1.0f);
		CHECK(Position(*scene, crate).z < crateZ + 0.05f);
	}
	scene->OnRuntimeStop();
}

TEST_CASE("A character controller is moved by scripts' teleports, made again when its settings change, and none while turned off")
{
	Ref<Scene> scene = CreateRef<Scene>();
	CreateFloor(*scene);
	Entity hero = CreateCharacter(*scene, { 0.0f, 0.0f, 0.0f });
	// A RigidBody and collider beside it are ignored, not a second body fighting it.
	hero.AddComponent<RigidBodyComponent>();
	hero.AddComponent<BoxColliderComponent>();
	scene->OnRuntimeStart();
	Simulate(*scene, 0.2f);
	REQUIRE(scene->GetPhysicsWorld()->HasCharacter(hero));
	CHECK_FALSE(scene->GetPhysicsWorld()->HasBody(hero));

	SUBCASE("Teleported, it goes there and falls from there")
	{
		hero.GetTransform().Translation = { 5.0f, 3.0f, 5.0f };
		scene->TeleportSimulatedBody(hero);
		Simulate(*scene, 1.5f);
		const glm::vec3 position = Position(*scene, hero);
		CHECK(position.x == doctest::Approx(5.0f));
		CHECK(position.z == doctest::Approx(5.0f));
		CHECK(position.y == doctest::Approx(0.0f).epsilon(0.03));
	}

	SUBCASE("A bigger capsule takes effect at the next step: a raycast meets its new top")
	{
		hero.GetComponent<CharacterControllerComponent>().Height = 3.0f;
		hero.GetComponent<CharacterControllerComponent>().Offset = { 0.0f, 1.5f, 0.0f };
		Simulate(*scene, 0.2f);
		RaycastHit hit;
		REQUIRE(scene->GetPhysicsWorld()->Raycast({ 0.0f, 5.0f, 0.0f }, { 0.0f, -1.0f, 0.0f }, 10.0f, hit));
		CHECK(hit.Entity == hero.GetUUID());
		CHECK(hit.Point.y == doctest::Approx(3.0f).epsilon(0.03));
		CHECK(Position(*scene, hero).y == doctest::Approx(0.0f).epsilon(0.03));
	}

	SUBCASE("Turning it off takes it out of physics; on again, it's back where it is")
	{
		scene->SetActive(hero, false);
		Simulate(*scene, 0.1f);
		CHECK_FALSE(scene->GetPhysicsWorld()->HasCharacter(hero));
		scene->SetActive(hero, true);
		Simulate(*scene, 0.1f);
		CHECK(scene->GetPhysicsWorld()->HasCharacter(hero));
	}

	SUBCASE("Removing the component removes it")
	{
		hero.RemoveComponent<CharacterControllerComponent>();
		hero.RemoveComponent<RigidBodyComponent>();
		Simulate(*scene, 0.1f);
		CHECK(scene->GetPhysicsWorld()->GetCharacterCount() == 0);
	}
	scene->OnRuntimeStop();
}

TEST_CASE("Character controllers are saved with the scene, and a damaged file keeps their numbers in range")
{
	Ref<Scene> scene = CreateRef<Scene>();
	Entity hero = scene->CreateEntity("Hero");
	CharacterControllerComponent& controller = hero.AddComponent<CharacterControllerComponent>();
	controller.Radius = 0.45f;
	controller.Height = 2.2f;
	controller.Offset = { 0.0f, 1.1f, 0.1f };
	controller.MaxSlope = 35.0f;
	controller.StepHeight = 0.4f;
	controller.GravityScale = 2.0f;
	controller.Mass = 90.0f;
	controller.PushStrength = 250.0f;

	const Json json = SceneSerializer::SerializeToJson(*scene);
	Scene loaded("Loaded");
	REQUIRE(SceneSerializer::DeserializeFromJson(loaded, json));
	Entity copy = loaded.FindEntityByName("Hero");
	REQUIRE(copy);
	REQUIRE(copy.HasComponent<CharacterControllerComponent>());
	const CharacterControllerComponent& read = copy.GetComponent<CharacterControllerComponent>();
	CHECK(read.Radius == 0.45f);
	CHECK(read.Height == 2.2f);
	CHECK(read.Offset == glm::vec3(0.0f, 1.1f, 0.1f));
	CHECK(read.MaxSlope == 35.0f);
	CHECK(read.StepHeight == 0.4f);
	CHECK(read.GravityScale == 2.0f);
	CHECK(read.Mass == 90.0f);
	CHECK(read.PushStrength == 250.0f);

	// Out of range, a number is kept in range; of the wrong kind, it reads as its default.
	Json damaged = json;
	for (Json& entity : damaged["Entities"])
	{
		if (!entity.contains("CharacterController"))
			continue;
		Json& c = entity["CharacterController"];
		c["Radius"] = 500.0;
		c["Height"] = 0.1;
		c["Offset"] = "up";
		c["MaxSlope"] = 120.0;
		c["StepHeight"] = -1.0;
		c["Mass"] = 0.0;
		c["PushStrength"] = "lots";
	}
	Scene kept("Kept");
	REQUIRE(SceneSerializer::DeserializeFromJson(kept, damaged));
	Entity keptHero = kept.FindEntityByName("Hero");
	REQUIRE(keptHero);
	const CharacterControllerComponent& safe = keptHero.GetComponent<CharacterControllerComponent>();
	CHECK(safe.Radius == 100.0f);
	CHECK(safe.Height == 200.0f);
	const CharacterControllerComponent defaults;
	CHECK(safe.Offset == defaults.Offset);
	CHECK(safe.MaxSlope == 89.0f);
	CHECK(safe.StepHeight == 0.0f);
	CHECK(safe.Mass == 0.1f);
	CHECK(safe.PushStrength == defaults.PushStrength);
}
