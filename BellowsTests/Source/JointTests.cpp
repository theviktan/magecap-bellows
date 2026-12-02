#include <doctest/doctest.h>

#include "Bellows/Physics/PhysicsWorld.h"
#include "Bellows/Scene/Entity.h"
#include "Bellows/Scene/Scene.h"
#include "Bellows/Scene/SceneSerializer.h"

#include <glm/gtc/constants.hpp>

using namespace Bellows;

namespace {

	Entity CreateBox(Scene& scene, const char* name, const glm::vec3& position, const glm::vec3& halfExtents = glm::vec3(0.5f))
	{
		Entity box = scene.CreateEntity(name);
		box.GetTransform().Translation = position;
		box.AddComponent<RigidBodyComponent>();
		box.AddComponent<BoxColliderComponent>().HalfExtents = halfExtents;
		return box;
	}

	void Simulate(Scene& scene, float seconds)
	{
		const float timestep = scene.GetSettings().FixedTimestep;
		for (float t = 0.0f; t < seconds; t += timestep)
			scene.OnUpdateRuntime(timestep);
	}

	glm::vec3 Position(Scene& scene, Entity entity)
	{
		return glm::vec3(scene.GetWorldTransform(entity)[3]);
	}

}

TEST_CASE("A hinge joint swings a body about its axis, within its limits, and drives it with a motor")
{
	Ref<Scene> scene = CreateRef<Scene>();
	// A 1 m pendulum: the box's middle hangs 1 m out along +X from a hinge at the origin, turning about Z.
	Entity bob = CreateBox(*scene, "Bob", { 1.0f, 0.0f, 0.0f }, glm::vec3(0.1f));
	JointComponent& joint = bob.AddComponent<JointComponent>();
	joint.Type = JointType::Hinge;
	joint.Anchor = { -1.0f, 0.0f, 0.0f };
	joint.Axis = { 0.0f, 0.0f, 1.0f };

	SUBCASE("It swings down, staying 1 m from the hinge, and the angle is read back")
	{
		scene->OnRuntimeStart();
		REQUIRE(scene->GetPhysicsWorld()->HasJoint(bob));
		Simulate(*scene, 0.4f);
		const glm::vec3 position = Position(*scene, bob);
		CHECK(glm::length(position) == doctest::Approx(1.0f).epsilon(0.01));
		CHECK(position.y < -0.3f);
		CHECK(std::abs(position.z) < 1e-3f);
		// Swinging down about +Z from +X is turning by a negative angle.
		CHECK(scene->GetPhysicsWorld()->GetJointAngle(bob) < -15.0f);
		scene->OnRuntimeStop();
	}

	SUBCASE("Limits stop it")
	{
		joint.UseLimits = true;
		joint.MinAngle = -30.0f;
		joint.MaxAngle = 10.0f;
		scene->OnRuntimeStart();
		float lowest = 0.0f;
		const float timestep = scene->GetSettings().FixedTimestep;
		for (float t = 0.0f; t < 2.0f; t += timestep)
		{
			scene->OnUpdateRuntime(timestep);
			lowest = std::min(lowest, scene->GetPhysicsWorld()->GetJointAngle(bob));
		}
		// It reaches the stop at 180 degrees a second, 3 a step: it may pass it by about a step's travel
		// before the stop pushes it back, and it comes to rest on it.
		CHECK(lowest > -33.5f);
		CHECK(lowest < -29.5f);
		CHECK(scene->GetPhysicsWorld()->GetJointAngle(bob) == doctest::Approx(-30.0f).epsilon(0.02));
		const glm::vec3 position = Position(*scene, bob);
		CHECK(std::atan2(position.y, position.x) == doctest::Approx(glm::radians(-30.0f)).epsilon(0.02));
		scene->OnRuntimeStop();
	}

	SUBCASE("A velocity motor turns it steadily; a position motor holds it at an angle")
	{
		scene->GetSettings().Gravity = glm::vec3(0.0f);
		joint.Motor = JointMotor::Velocity;
		joint.MotorTarget = 90.0f;
		scene->OnRuntimeStart();
		// A point mass on a 1 m arm is the slowest case for the solver: up to speed in under a second.
		Simulate(*scene, 1.0f);
		CHECK(glm::degrees(scene->GetPhysicsWorld()->GetAngularVelocity(bob).z) == doctest::Approx(90.0f).epsilon(0.02));
		scene->OnRuntimeStop();

		joint.Motor = JointMotor::Position;
		joint.MotorTarget = 45.0f;
		scene->OnRuntimeStart();
		Simulate(*scene, 3.0f);
		CHECK(scene->GetPhysicsWorld()->GetJointAngle(bob) == doctest::Approx(45.0f).epsilon(0.02));
		scene->OnRuntimeStop();
	}

	SUBCASE("A motor's target changes during play without remaking the joint")
	{
		scene->GetSettings().Gravity = glm::vec3(0.0f);
		joint.Motor = JointMotor::Position;
		joint.MotorTarget = 30.0f;
		scene->OnRuntimeStart();
		Simulate(*scene, 2.0f);
		CHECK(scene->GetPhysicsWorld()->GetJointAngle(bob) == doctest::Approx(30.0f).epsilon(0.03));
		bob.GetComponent<JointComponent>().MotorTarget = -60.0f;
		scene->GetPhysicsWorld()->ApplyJointSettings(bob);
		Simulate(*scene, 3.0f);
		// Angles still count from where play started: a remade joint would count from 30 degrees.
		CHECK(scene->GetPhysicsWorld()->GetJointAngle(bob) == doctest::Approx(-60.0f).epsilon(0.03));
		scene->OnRuntimeStop();
	}
}

TEST_CASE("Fixed, ball and slider joints")
{
	Ref<Scene> scene = CreateRef<Scene>();

	SUBCASE("A fixed joint holds a body where it is, or two bodies together as they fall")
	{
		Entity held = CreateBox(*scene, "Held", { 0.0f, 3.0f, 0.0f });
		held.AddComponent<JointComponent>().Type = JointType::Fixed;
		Entity first = CreateBox(*scene, "First", { 5.0f, 3.0f, 0.0f });
		Entity second = CreateBox(*scene, "Second", { 6.5f, 3.2f, 0.0f });
		JointComponent& pair = second.AddComponent<JointComponent>();
		pair.Type = JointType::Fixed;
		pair.ConnectedEntity = first.GetUUID();
		scene->OnRuntimeStart();
		Simulate(*scene, 0.5f);
		CHECK(glm::distance(Position(*scene, held), glm::vec3(0.0f, 3.0f, 0.0f)) < 0.01f);
		CHECK(Position(*scene, first).y < 2.0f);
		const glm::vec3 offset = Position(*scene, second) - Position(*scene, first);
		CHECK(glm::distance(offset, glm::vec3(1.5f, 0.2f, 0.0f)) < 0.01f);
		scene->OnRuntimeStop();
	}

	SUBCASE("A ball joint lets a rod swing any way about its anchor, within its swing limit")
	{
		// A 2 m rod hanging straight down from a ball joint at y = 0, pushed sideways.
		Entity rod = CreateBox(*scene, "Rod", { 0.0f, -1.0f, 0.0f }, { 0.05f, 1.0f, 0.05f });
		JointComponent& ball = rod.AddComponent<JointComponent>();
		ball.Type = JointType::Ball;
		ball.Anchor = { 0.0f, 1.0f, 0.0f };
		ball.Axis = { 0.0f, -1.0f, 0.0f };
		ball.UseLimits = true;
		ball.SwingLimit = 20.0f;
		ball.TwistLimit = 10.0f;
		scene->OnRuntimeStart();
		scene->GetPhysicsWorld()->SetLinearVelocity(rod, { 6.0f, 0.0f, 3.0f });
		float widest = 0.0f;
		const float timestep = scene->GetSettings().FixedTimestep;
		for (float t = 0.0f; t < 1.5f; t += timestep)
		{
			scene->OnUpdateRuntime(timestep);
			const glm::vec3 middle = Position(*scene, rod);
			CHECK(glm::length(middle) == doctest::Approx(1.0f).epsilon(0.02));
			widest = std::max(widest, glm::degrees(std::acos(std::clamp(-middle.y / glm::length(middle), -1.0f, 1.0f))));
		}
		// A fast swing may pass the cone's edge by about a step's travel before it's pushed back.
		CHECK(widest > 15.0f);
		CHECK(widest < 24.0f);
		scene->OnRuntimeStop();
	}

	SUBCASE("A slider keeps a body on its axis and between its stops")
	{
		scene->GetSettings().Gravity = glm::vec3(0.0f, -9.81f, 0.0f);
		Entity drawer = CreateBox(*scene, "Drawer", { 0.0f, 2.0f, 0.0f });
		JointComponent& slider = drawer.AddComponent<JointComponent>();
		slider.Type = JointType::Slider;
		slider.Axis = { 1.0f, 0.0f, 0.0f };
		slider.UseLimits = true;
		slider.MinPosition = 0.0f;
		slider.MaxPosition = 0.6f;
		scene->OnRuntimeStart();
		scene->GetPhysicsWorld()->SetLinearVelocity(drawer, { 3.0f, 0.0f, 0.0f });
		Simulate(*scene, 1.0f);
		const glm::vec3 position = Position(*scene, drawer);
		CHECK(position.x == doctest::Approx(0.6f).epsilon(0.02));
		CHECK(position.y == doctest::Approx(2.0f).epsilon(0.005));
		CHECK(scene->GetPhysicsWorld()->GetJointPosition(drawer) == doctest::Approx(0.6f).epsilon(0.02));
		scene->OnRuntimeStop();
	}

	SUBCASE("A slider's velocity motor drives it along")
	{
		scene->GetSettings().Gravity = glm::vec3(0.0f);
		Entity piston = CreateBox(*scene, "Piston", { 0.0f, 0.0f, 0.0f });
		JointComponent& slider = piston.AddComponent<JointComponent>();
		slider.Type = JointType::Slider;
		slider.Axis = { 0.0f, 0.0f, 1.0f };
		slider.Motor = JointMotor::Velocity;
		slider.MotorTarget = 0.5f;
		scene->OnRuntimeStart();
		Simulate(*scene, 1.0f);
		CHECK(scene->GetPhysicsWorld()->GetLinearVelocity(piston).z == doctest::Approx(0.5f).epsilon(0.02));
		scene->OnRuntimeStop();
	}
}

TEST_CASE("Distance, spring and rope joints")
{
	Ref<Scene> scene = CreateRef<Scene>();
	const glm::vec3 hook(0.0f, 5.0f, 0.0f);
	Entity weight = CreateBox(*scene, "Weight", { 0.0f, 3.0f, 0.0f }, glm::vec3(0.1f));
	JointComponent& joint = weight.AddComponent<JointComponent>();
	joint.ConnectedAnchor = hook;

	SUBCASE("A distance joint keeps it exactly as far from the hook as it started, swinging")
	{
		joint.Type = JointType::Distance;
		scene->OnRuntimeStart();
		scene->GetPhysicsWorld()->SetLinearVelocity(weight, { 2.0f, 0.0f, 0.0f });
		const float timestep = scene->GetSettings().FixedTimestep;
		for (float t = 0.0f; t < 1.0f; t += timestep)
		{
			scene->OnUpdateRuntime(timestep);
			CHECK(glm::distance(Position(*scene, weight), hook) == doctest::Approx(2.0f).epsilon(0.01));
		}
		scene->OnRuntimeStop();
	}

	SUBCASE("A rope lets it fall freely until it's taut")
	{
		joint.Type = JointType::Rope;
		joint.AutoLength = false;
		joint.Length = 3.5f;
		scene->OnRuntimeStart();
		Simulate(*scene, 0.3f);
		// 0.3 s of free fall: 0.44 m down from y = 3.
		CHECK(Position(*scene, weight).y == doctest::Approx(3.0f - 0.5f * 9.81f * 0.09f).epsilon(0.02));
		Simulate(*scene, 2.0f);
		CHECK(glm::distance(Position(*scene, weight), hook) == doctest::Approx(3.5f).epsilon(0.01));
		scene->OnRuntimeStop();
	}

	SUBCASE("A spring stretches, bounces back and settles near its length")
	{
		joint.Type = JointType::Spring;
		joint.SpringFrequency = 2.0f;
		joint.SpringDamping = 0.1f;
		scene->OnRuntimeStart();
		float farthest = 0.0f, nearestAfter = 100.0f;
		const float timestep = scene->GetSettings().FixedTimestep;
		for (float t = 0.0f; t < 1.0f; t += timestep)
		{
			scene->OnUpdateRuntime(timestep);
			const float d = glm::distance(Position(*scene, weight), hook);
			farthest = std::max(farthest, d);
			if (t > 0.3f)
				nearestAfter = std::min(nearestAfter, d);
		}
		// It sags past its 2 m and swings back up toward it.
		CHECK(farthest > 2.05f);
		CHECK(nearestAfter < farthest - 0.03f);
		Simulate(*scene, 8.0f);
		// At rest the spring holds the weight's pull: stretched by g / (2 pi f)^2.
		const float sag = 9.81f / std::pow(glm::two_pi<float>() * 2.0f, 2.0f);
		CHECK(glm::distance(Position(*scene, weight), hook) == doctest::Approx(2.0f + sag).epsilon(0.02));
		scene->OnRuntimeStop();
	}
}

TEST_CASE("Joints break, keep joined bodies apart, and follow their bodies coming and going")
{
	Ref<Scene> scene = CreateRef<Scene>();

	SUBCASE("A joint pulled harder than its Break Force breaks, and stays broken this play")
	{
		Entity sign = CreateBox(*scene, "Sign", { 0.0f, 2.0f, 0.0f });
		sign.GetComponent<RigidBodyComponent>().Mass = 50.0f;
		JointComponent& joint = sign.AddComponent<JointComponent>();
		joint.Type = JointType::Fixed;
		joint.BreakForce = 600.0f;	// The sign weighs 490 N
		scene->OnRuntimeStart();
		Simulate(*scene, 0.5f);
		CHECK(scene->GetPhysicsWorld()->HasJoint(sign));
		CHECK_FALSE(joint.RuntimeBroken);
		scene->GetPhysicsWorld()->AddImpulse(sign, { 0.0f, -50.0f, 0.0f });
		Simulate(*scene, 0.2f);
		CHECK(joint.RuntimeBroken);
		CHECK_FALSE(scene->GetPhysicsWorld()->HasJoint(sign));
		Simulate(*scene, 0.5f);
		CHECK(Position(*scene, sign).y < 1.0f);
		CHECK_FALSE(scene->GetPhysicsWorld()->HasJoint(sign));
		scene->OnRuntimeStop();
	}

	SUBCASE("Joined bodies don't collide unless Collide Connected is on")
	{
		// Two overlapping boxes held by a ball joint: colliding, they'd push each other apart.
		scene->GetSettings().Gravity = glm::vec3(0.0f);
		Entity first = CreateBox(*scene, "First", { 0.0f, 0.0f, 0.0f });
		Entity second = CreateBox(*scene, "Second", { 0.6f, 0.0f, 0.0f });
		JointComponent& joint = second.AddComponent<JointComponent>();
		joint.Type = JointType::Ball;
		joint.ConnectedEntity = first.GetUUID();
		const auto touched = [&]()
		{
			bool any = false;
			const float timestep = scene->GetSettings().FixedTimestep;
			for (float t = 0.0f; t < 0.3f; t += timestep)
			{
				scene->OnUpdateRuntime(timestep);
				for (const ContactEvent& event : scene->GetPhysicsWorld()->GetContactEvents())
					any = any || event.Type == ContactEventType::CollisionEnter;
			}
			return any;
		};
		scene->OnRuntimeStart();
		CHECK_FALSE(touched());
		scene->OnRuntimeStop();

		second.GetComponent<JointComponent>().CollideConnected = true;
		scene->OnRuntimeStart();
		CHECK(touched());
		scene->OnRuntimeStop();
	}

	SUBCASE("A joint goes with a body that's destroyed or turned off, and comes back with it")
	{
		Entity anchorBody = CreateBox(*scene, "Anchor", { 0.0f, 2.0f, 0.0f });
		anchorBody.GetComponent<RigidBodyComponent>().Type = RigidBodyType::Static;
		Entity lamp = CreateBox(*scene, "Lamp", { 0.0f, 0.5f, 0.0f }, glm::vec3(0.2f));
		JointComponent& joint = lamp.AddComponent<JointComponent>();
		joint.Type = JointType::Rope;
		joint.ConnectedEntity = anchorBody.GetUUID();
		joint.ConnectedAnchor = { 0.0f, -0.5f, 0.0f };
		scene->OnRuntimeStart();
		PhysicsWorld* physics = scene->GetPhysicsWorld();
		REQUIRE(physics->HasJoint(lamp));

		scene->SetActive(anchorBody, false);
		Simulate(*scene, 0.1f);
		CHECK_FALSE(physics->HasJoint(lamp));
		scene->SetActive(anchorBody, true);
		Simulate(*scene, 0.1f);
		CHECK(physics->HasJoint(lamp));

		scene->DestroyEntity(anchorBody);
		Simulate(*scene, 0.1f);
		// The anchor gone, the rope is tied to the world, as a missing connection is: Connected Anchor is
		// then a point in the world.
		CHECK(physics->HasJoint(lamp));
		Simulate(*scene, 1.0f);
		CHECK(glm::distance(Position(*scene, lamp), glm::vec3(0.0f, -0.5f, 0.0f)) < 1.1f);
		scene->DestroyEntity(lamp);
		Simulate(*scene, 0.1f);
		CHECK(physics->GetJointCount() == 0);
		scene->OnRuntimeStop();
	}

	SUBCASE("Joints that can't be made say why and make nothing")
	{
		Entity loose = scene->CreateEntity("Loose");
		loose.AddComponent<JointComponent>();
		Entity wall = CreateBox(*scene, "Wall", { 3.0f, 0.0f, 0.0f });
		wall.GetComponent<RigidBodyComponent>().Type = RigidBodyType::Static;
		Entity post = CreateBox(*scene, "Post", { 6.0f, 0.0f, 0.0f });
		post.GetComponent<RigidBodyComponent>().Type = RigidBodyType::Static;
		post.AddComponent<JointComponent>().ConnectedEntity = wall.GetUUID();
		Entity self = CreateBox(*scene, "Self", { 9.0f, 0.0f, 0.0f });
		self.AddComponent<JointComponent>().ConnectedEntity = self.GetUUID();
		scene->OnRuntimeStart();
		Simulate(*scene, 0.1f);
		CHECK(scene->GetPhysicsWorld()->GetJointCount() == 0);
		// Given a body during play, the loose one's joint is made.
		loose.AddComponent<RigidBodyComponent>();
		loose.AddComponent<SphereColliderComponent>();
		Simulate(*scene, 0.1f);
		CHECK(scene->GetPhysicsWorld()->HasJoint(loose));
		CHECK(scene->GetPhysicsWorld()->GetJointCount() == 1);
		scene->OnRuntimeStop();
	}
}

TEST_CASE("Joints save, and a copied tree's joint joins the copy")
{
	Ref<Scene> scene = CreateRef<Scene>();
	Entity rig = scene->CreateEntity("Rig");
	Entity base = CreateBox(*scene, "Base", { 0.0f, 0.0f, 0.0f });
	Entity arm = CreateBox(*scene, "Arm", { 0.0f, 1.0f, 0.0f });
	scene->SetParent(base, rig, false);
	scene->SetParent(arm, rig, false);
	JointComponent& joint = arm.AddComponent<JointComponent>();
	joint.Type = JointType::Slider;
	joint.ConnectedEntity = base.GetUUID();
	joint.Anchor = { 0.1f, 0.2f, 0.3f };
	joint.Axis = { 1.0f, 0.0f, 0.0f };
	joint.ConnectedAnchor = { 4.0f, 5.0f, 6.0f };
	joint.CollideConnected = true;
	joint.UseLimits = true;
	joint.MinAngle = -20.0f;
	joint.MaxAngle = 70.0f;
	joint.MinPosition = -0.5f;
	joint.MaxPosition = 2.5f;
	joint.SwingLimit = 30.0f;
	joint.TwistLimit = 15.0f;
	joint.AutoLength = false;
	joint.Length = 3.0f;
	joint.SpringFrequency = 4.0f;
	joint.SpringDamping = 0.5f;
	joint.Motor = JointMotor::Position;
	joint.MotorTarget = 1.25f;
	joint.MotorMaxForce = 250.0f;
	joint.BreakForce = 900.0f;
	joint.BreakTorque = 80.0f;

	SUBCASE("Saving keeps every field, and a damaged file keeps what it can")
	{
		const Json json = SceneSerializer::SerializeToJson(*scene);
		Scene loaded("Loaded");
		REQUIRE(SceneSerializer::DeserializeFromJson(loaded, json));
		Entity readArm = loaded.FindEntityByName("Arm");
		const JointComponent& read = readArm.GetComponent<JointComponent>();
		CHECK(read.Type == JointType::Slider);
		CHECK(read.ConnectedEntity == base.GetUUID());
		CHECK(read.Anchor == glm::vec3(0.1f, 0.2f, 0.3f));
		CHECK(read.Axis == glm::vec3(1.0f, 0.0f, 0.0f));
		CHECK(read.ConnectedAnchor == glm::vec3(4.0f, 5.0f, 6.0f));
		CHECK(read.CollideConnected);
		CHECK(read.UseLimits);
		CHECK(read.MinAngle == -20.0f);
		CHECK(read.MaxAngle == 70.0f);
		CHECK(read.MinPosition == -0.5f);
		CHECK(read.MaxPosition == 2.5f);
		CHECK(read.SwingLimit == 30.0f);
		CHECK(read.TwistLimit == 15.0f);
		CHECK_FALSE(read.AutoLength);
		CHECK(read.Length == 3.0f);
		CHECK(read.SpringFrequency == 4.0f);
		CHECK(read.SpringDamping == 0.5f);
		CHECK(read.Motor == JointMotor::Position);
		CHECK(read.MotorTarget == 1.25f);
		CHECK(read.MotorMaxForce == 250.0f);
		CHECK(read.BreakForce == 900.0f);
		CHECK(read.BreakTorque == 80.0f);

		Json damaged = json;
		for (Json& entity : damaged["Entities"])
		{
			if (entity.contains("Joint"))
			{
				entity["Joint"]["Type"] = "Wobbly";
				entity["Joint"]["Motor"] = "Jet";
				entity["Joint"]["MaxAngle"] = 720.0;
				entity["Joint"]["Length"] = -3.0;
				entity["Joint"]["SpringFrequency"] = 1.0e9;
			}
		}
		Scene kept("Kept");
		REQUIRE(SceneSerializer::DeserializeFromJson(kept, damaged));
		Entity keptArm = kept.FindEntityByName("Arm");
		const JointComponent& safe = keptArm.GetComponent<JointComponent>();
		CHECK(safe.Type == JointType::Hinge);
		CHECK(safe.Motor == JointMotor::Off);
		CHECK(safe.MaxAngle == 180.0f);
		CHECK(safe.Length == 0.001f);
		CHECK(safe.SpringFrequency == 100.0f);
	}

	SUBCASE("Duplicating or pasting the tree joins the copy's arm to the copy's base")
	{
		Entity copy = scene->DuplicateEntity(rig);
		Entity copiedBase = scene->TryGetEntityByUUID(copy.GetComponent<RelationshipComponent>().Children[0]);
		Entity copiedArm = scene->TryGetEntityByUUID(copy.GetComponent<RelationshipComponent>().Children[1]);
		REQUIRE(copiedArm.HasComponent<JointComponent>());
		CHECK(copiedArm.GetComponent<JointComponent>().ConnectedEntity == copiedBase.GetUUID());
		CHECK(copiedBase.GetUUID() != base.GetUUID());

		Entity pasted = SceneSerializer::DeserializeEntityTree(*scene, SceneSerializer::SerializeEntityTree(rig), true);
		Entity pastedBase = scene->TryGetEntityByUUID(pasted.GetComponent<RelationshipComponent>().Children[0]);
		Entity pastedArm = scene->TryGetEntityByUUID(pasted.GetComponent<RelationshipComponent>().Children[1]);
		CHECK(pastedArm.GetComponent<JointComponent>().ConnectedEntity == pastedBase.GetUUID());
		CHECK(pastedBase.GetUUID() != base.GetUUID());
	}

	SUBCASE("Play works on a copy: the edited scene's joint is never marked broken")
	{
		Ref<Scene> playing = Scene::Copy(scene);
		playing->OnRuntimeStart();
		Simulate(*playing, 0.1f);
		CHECK(playing->GetPhysicsWorld()->GetJointCount() == 1);
		playing->OnRuntimeStop();
		CHECK_FALSE(arm.GetComponent<JointComponent>().RuntimeBroken);
	}
}
