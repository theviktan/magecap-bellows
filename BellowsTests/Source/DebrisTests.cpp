#include <doctest/doctest.h>

#include "TestUtilities.h"

#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Core/Application.h"
#include "Bellows/Math/Math.h"
#include "Bellows/Physics/PhysicsWorld.h"
#include "Bellows/Renderer/Image.h"
#include "Bellows/Renderer/Mesh.h"
#include "Bellows/Renderer/RenderDevice.h"
#include "Bellows/Renderer/Renderer.h"
#include "Bellows/Renderer/SceneRenderer.h"
#include "Bellows/Scene/Components.h"
#include "Bellows/Scene/DebrisSystem.h"
#include "Bellows/Scene/Entity.h"
#include "Bellows/Scene/ParticleSystem.h"
#include "Bellows/Scene/Scene.h"
#include "Bellows/Scene/SceneSerializer.h"

#include <glm/gtc/constants.hpp>
#include <glm/gtc/epsilon.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>

using namespace Bellows;

namespace {

	const glm::vec3 c_Gravity(0.0f, -9.81f, 0.0f);

	// A mesh emitter that sends nothing on its own, so a test decides what is born.
	ParticleEmitterComponent QuietDebris()
	{
		ParticleEmitterComponent emitter;
		emitter.Look = ParticleLook::Mesh;
		emitter.Rate = 0.0f;
		emitter.Burst = 0;
		emitter.Lifetime = 100.0f;
		emitter.LifetimeVariation = 0.0f;
		emitter.SpeedVariation = 0.0f;
		emitter.GravityScale = 1.0f;
		emitter.StartSize = 1.0f;
		emitter.EndSize = 1.0f;
		emitter.Clamp();
		ParticleSystem::Reset(emitter, 1);
		return emitter;
	}

	// The ground: the plane y = 0, met by a ball swept along a line, as the physics world's sweep would.
	bool SweepGround(const glm::vec3& origin, const glm::vec3& direction, float distance, float radius,
		glm::vec3& outPoint, glm::vec3& outNormal, float& outDistance)
	{
		if (direction.y >= 0.0f)
			return false;
		const float travel = std::max((origin.y - radius) / -direction.y, 0.0f);
		if (travel > distance)
			return false;
		outDistance = travel;
		outPoint = origin + direction * travel - glm::vec3(0.0f, radius, 0.0f);
		outNormal = glm::vec3(0.0f, 1.0f, 0.0f);
		return true;
	}

	// Steps the emitter like the scene does, with light collisions against the ground; returns the landings.
	std::vector<DebrisSystem::Landing> Fall(ParticleEmitterComponent& emitter, float seconds, int steps)
	{
		std::vector<DebrisSystem::Landing> landings;
		for (int i = 0; i < steps; i++)
		{
			ParticleSystem::Update(emitter, glm::mat4(1.0f), c_Gravity, seconds);
			std::vector<DebrisSystem::Landing> step;
			DebrisSystem::Collide(emitter, &SweepGround, seconds, step);
			for (const DebrisSystem::Landing& landing : step)
				DebrisSystem::AddDust(emitter, landing);
			DebrisSystem::UpdateDust(emitter, seconds);
			landings.insert(landings.end(), step.begin(), step.end());
		}
		return landings;
	}

}

TEST_CASE("Mesh particles tumble, pick their models and stay on the CPU")
{
	ParticleEmitterComponent emitter = QuietDebris();
	emitter.Meshes = { "Builtin/Cube", "Builtin/Sphere", "Builtin/Cylinder" };
	emitter.SpinSpeed = 90.0f;
	emitter.SpinVariation = 0.0f;
	emitter.SimulateOnGpu = true;
	emitter.Clamp();
	CHECK_FALSE(emitter.SimulateOnGpu);

	ParticleSystem::Emit(emitter, 60);
	ParticleSystem::Update(emitter, glm::mat4(1.0f), glm::vec3(0.0f), 0.0f);
	REQUIRE(emitter.RuntimeParticles.size() == 60);
	std::array<int, 3> picked {};
	for (const Particle& particle : emitter.RuntimeParticles)
	{
		REQUIRE(particle.Mesh < 3);
		picked[particle.Mesh]++;
		CHECK(std::abs(glm::length(particle.Orientation) - 1.0f) < 1e-4f);
		CHECK(glm::length(particle.AngularVelocity) == doctest::Approx(glm::radians(90.0f)).epsilon(1e-3));
	}
	// Every model is used, and the chunks start turned every which way.
	CHECK(picked[0] > 5);
	CHECK(picked[1] > 5);
	CHECK(picked[2] > 5);
	CHECK(glm::abs(glm::dot(emitter.RuntimeParticles[0].Orientation, emitter.RuntimeParticles[1].Orientation)) < 0.9999f);

	// A quarter turn a second: after one second each has turned 90 degrees about its own axis.
	const Particle before = emitter.RuntimeParticles[0];
	for (int i = 0; i < 10; i++)
		ParticleSystem::Update(emitter, glm::mat4(1.0f), glm::vec3(0.0f), 0.1f);
	const Particle& after = emitter.RuntimeParticles[0];
	const glm::quat turned = after.Orientation * glm::inverse(before.Orientation);
	CHECK(glm::angle(turned) == doctest::Approx(glm::radians(90.0f)).epsilon(1e-3));
	CHECK(glm::abs(glm::dot(glm::axis(turned), glm::normalize(before.AngularVelocity))) == doctest::Approx(1.0f).epsilon(1e-3));

	// Sprite emitters' particle sequences don't change: the mesh look draws extra random numbers only for itself.
	ParticleEmitterComponent sprite;
	sprite.Rate = 0.0f;
	sprite.Burst = 0;
	ParticleSystem::Reset(sprite, 7);
	ParticleSystem::Emit(sprite, 3);
	ParticleSystem::Update(sprite, glm::mat4(1.0f), glm::vec3(0.0f), 0.0f);
	REQUIRE(sprite.RuntimeParticles.size() == 3);
	CHECK(sprite.RuntimeParticles[2].Orientation == glm::quat(1.0f, 0.0f, 0.0f, 0.0f));
	CHECK(sprite.RuntimeParticles[2].AngularVelocity == glm::vec3(0.0f));

	// Colliding chunks live in world space, and full rigid bodies are held to 200.
	emitter.WorldSpace = false;
	emitter.MaxParticles = 5000;
	emitter.Collision = ParticleCollision::Full;
	emitter.Clamp();
	CHECK(emitter.WorldSpace);
	CHECK(emitter.MaxParticles == ParticleEmitterComponent::MaxRigidChunks);
}

TEST_CASE("A chunk's shape: drawn turned about its middle, and resting at the right height")
{
	ParticleEmitterComponent emitter = QuietDebris();
	emitter.Meshes = { "Rocks/Slab.glb" };
	// Before its model loads, a chunk is a 1-meter cube.
	DebrisSystem::SetShapes(emitter, {});
	REQUIRE(emitter.RuntimeChunkHalfSizes.size() == 1);
	CHECK(emitter.RuntimeChunkHalfSizes[0] == glm::vec3(0.5f));

	// A slab 2 m wide, 0.2 m thick and 1 m deep, whose middle is off its origin.
	emitter.RuntimeChunkCenters = { glm::vec3(1.0f, 0.1f, 0.0f) };
	emitter.RuntimeChunkHalfSizes = { glm::vec3(1.0f, 0.1f, 0.5f) };
	emitter.StartSize = emitter.EndSize = 2.0f;
	Particle particle;
	particle.Lifetime = 1.0f;
	particle.Position = glm::vec3(5.0f, 3.0f, 0.0f);
	particle.Orientation = glm::angleAxis(glm::half_pi<float>(), glm::vec3(0.0f, 0.0f, 1.0f));
	const glm::mat4 transform = DebrisSystem::GetChunkTransform(emitter, particle, glm::mat4(1.0f));
	// The model's middle lands on the particle, and its +X (scaled twice) now points up.
	CHECK(glm::all(glm::epsilonEqual(glm::vec3(transform * glm::vec4(1.0f, 0.1f, 0.0f, 1.0f)), particle.Position, 1e-4f)));
	CHECK(glm::all(glm::epsilonEqual(glm::vec3(transform * glm::vec4(2.0f, 0.1f, 0.0f, 1.0f)), particle.Position + glm::vec3(0.0f, 2.0f, 0.0f), 1e-4f)));

	// Lying flat it rests 0.2 m up (half its doubled thickness); stood on its end, 2 m up.
	particle.Orientation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
	CHECK(DebrisSystem::GetRestHeight(emitter, particle, glm::vec3(0.0f, 1.0f, 0.0f)) == doctest::Approx(0.2f));
	particle.Orientation = glm::angleAxis(glm::half_pi<float>(), glm::vec3(0.0f, 0.0f, 1.0f));
	CHECK(DebrisSystem::GetRestHeight(emitter, particle, glm::vec3(0.0f, 1.0f, 0.0f)) == doctest::Approx(2.0f));

	// Lying flat turns it the least it takes: tipped 30 degrees, it rolls back 30 degrees onto its side.
	const glm::quat tipped = glm::angleAxis(glm::radians(30.0f), glm::vec3(0.0f, 0.0f, 1.0f));
	const glm::quat flat = DebrisSystem::LieFlat(tipped, glm::vec3(0.0f, 1.0f, 0.0f));
	CHECK(glm::abs(glm::dot(flat, glm::quat(1.0f, 0.0f, 0.0f, 0.0f))) == doctest::Approx(1.0f).epsilon(1e-5));
	const glm::quat stood = glm::angleAxis(glm::radians(80.0f), glm::vec3(0.0f, 0.0f, 1.0f));
	const glm::mat3 lying = glm::mat3_cast(DebrisSystem::LieFlat(stood, glm::vec3(0.0f, 1.0f, 0.0f)));
	CHECK(std::abs(lying[0].y) == doctest::Approx(1.0f).epsilon(1e-5));

	// A local-space emitter's chunks are placed by its entity.
	emitter.WorldSpace = false;
	const glm::mat4 entity = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 10.0f, 0.0f));
	CHECK(glm::vec3(DebrisSystem::GetChunkTransform(emitter, particle, entity) * glm::vec4(1.0f, 0.1f, 0.0f, 1.0f)).y == doctest::Approx(13.0f));
}

TEST_CASE("Light collisions bounce chunks, rest them on the ground and report each landing once")
{
	ParticleEmitterComponent emitter = QuietDebris();
	emitter.Collision = ParticleCollision::Light;
	emitter.Bounce = 0.4f;
	emitter.Friction = 0.5f;
	emitter.MinImpactSpeed = 1.0f;
	emitter.Dust = true;
	emitter.StartSize = emitter.EndSize = 0.2f;	// A 20 cm cube
	emitter.Speed = 0.0f;
	emitter.Clamp();
	DebrisSystem::SetShapes(emitter, {});

	// Dropped from 2 m, it hits the ground at about 6 m/s and bounces lower each time, then rests.
	ParticleSystem::Emit(emitter, 1);
	ParticleSystem::Update(emitter, glm::mat4(1.0f), glm::vec3(0.0f), 0.0f);
	REQUIRE(emitter.RuntimeParticles.size() == 1);
	emitter.RuntimeParticles[0].Position = glm::vec3(0.0f, 2.0f, 0.0f);
	emitter.RuntimeParticles[0].AngularVelocity = glm::vec3(0.0f);
	emitter.RuntimeParticles[0].Orientation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);

	float highest = 0.0f;
	bool bounced = false;
	std::vector<DebrisSystem::Landing> landings;
	for (int i = 0; i < 300 && !emitter.RuntimeParticles[0].Resting; i++)
	{
		const std::vector<DebrisSystem::Landing> step = Fall(emitter, 1.0f / 60.0f, 1);
		landings.insert(landings.end(), step.begin(), step.end());
		const Particle& chunk = emitter.RuntimeParticles[0];
		CHECK(chunk.Position.y >= 0.099f);	// Never sinks into the ground
		if (!landings.empty())
		{
			bounced = bounced || chunk.Velocity.y > 0.0f;
			highest = std::max(highest, chunk.Position.y);
		}
	}
	const Particle& chunk = emitter.RuntimeParticles[0];
	CHECK(chunk.Resting);
	CHECK(bounced);
	// A 40% bounce off ~6 m/s rises about 0.3 m, well below where it fell from.
	CHECK(highest > 0.2f);
	CHECK(highest < 0.6f);
	CHECK(chunk.Position.y == doctest::Approx(0.101f).epsilon(1e-3));
	CHECK(chunk.Velocity == glm::vec3(0.0f));
	REQUIRE(landings.size() == 1);
	CHECK(landings[0].Speed == doctest::Approx(6.2f).epsilon(0.05));
	CHECK(landings[0].Normal == glm::vec3(0.0f, 1.0f, 0.0f));
	CHECK(landings[0].Position.y == doctest::Approx(0.0f).epsilon(1e-3));

	// Dropped turned on a corner, it comes to rest and tips over onto a side, lying on the ground.
	ParticleEmitterComponent tumbling = QuietDebris();
	tumbling.Collision = ParticleCollision::Light;
	tumbling.StartSize = tumbling.EndSize = 0.2f;
	tumbling.Speed = 0.0f;
	tumbling.Bounce = 0.0f;
	tumbling.Clamp();
	DebrisSystem::SetShapes(tumbling, {});
	ParticleSystem::Emit(tumbling, 1);
	ParticleSystem::Update(tumbling, glm::mat4(1.0f), glm::vec3(0.0f), 0.0f);
	tumbling.RuntimeParticles[0].Position = glm::vec3(0.0f, 1.0f, 0.0f);
	tumbling.RuntimeParticles[0].AngularVelocity = glm::vec3(0.0f);
	tumbling.RuntimeParticles[0].Orientation = glm::angleAxis(glm::radians(40.0f), glm::normalize(glm::vec3(1.0f, 0.0f, 1.0f)));
	Fall(tumbling, 1.0f / 60.0f, 120);
	const Particle& settled = tumbling.RuntimeParticles[0];
	REQUIRE(settled.Resting);
	CHECK(std::abs(glm::mat3_cast(settled.Orientation)[0].y) + std::abs(glm::mat3_cast(settled.Orientation)[1].y)
		+ std::abs(glm::mat3_cast(settled.Orientation)[2].y) == doctest::Approx(1.0f).epsilon(1e-4));
	CHECK(settled.Position.y == doctest::Approx(0.101f).epsilon(1e-3));

	// Its landing made a puff of dust, which spreads and fades away.
	CHECK(emitter.RuntimeDust.size() <= ParticleEmitterComponent::DustPerLanding);
	CHECK_FALSE(emitter.RuntimeDust.empty());
	Fall(emitter, 0.1f, 20);
	CHECK(emitter.RuntimeDust.empty());
	CHECK(emitter.RuntimeParticles[0].Resting);
	CHECK(emitter.RuntimeParticles[0].Position.y == doctest::Approx(0.101f).epsilon(1e-3));

	// Thrown sideways along the ground, friction stops it; with none it slides much further.
	const auto slide = [](float friction)
	{
		ParticleEmitterComponent sliding = QuietDebris();
		sliding.Collision = ParticleCollision::Light;
		sliding.Bounce = 0.0f;
		sliding.Friction = friction;
		sliding.StartSize = sliding.EndSize = 0.2f;
		sliding.Speed = 0.0f;
		sliding.Clamp();
		DebrisSystem::SetShapes(sliding, {});
		ParticleSystem::Emit(sliding, 1);
		ParticleSystem::Update(sliding, glm::mat4(1.0f), glm::vec3(0.0f), 0.0f);
		Particle& thrown = sliding.RuntimeParticles[0];
		thrown.Position = glm::vec3(0.0f, 0.11f, 0.0f);
		thrown.Velocity = glm::vec3(4.0f, 0.0f, 0.0f);
		thrown.AngularVelocity = glm::vec3(0.0f);
		Fall(sliding, 1.0f / 60.0f, 120);
		return sliding.RuntimeParticles[0];
	};
	const Particle rough = slide(0.8f);
	const Particle smooth = slide(0.0f);
	CHECK(rough.Resting);
	CHECK(rough.Position.x > 0.3f);
	CHECK(rough.Position.x < 2.0f);
	CHECK(smooth.Position.x > 4.0f);
	CHECK_FALSE(smooth.Resting);

	// Without collisions (or with a sprite look) chunks fall straight through.
	ParticleEmitterComponent ghost = QuietDebris();
	ghost.Speed = 0.0f;
	ParticleSystem::Emit(ghost, 1);
	Fall(ghost, 1.0f / 60.0f, 60);
	REQUIRE(ghost.RuntimeParticles.size() == 1);
	CHECK(ghost.RuntimeParticles[0].Position.y < -3.0f);

	// A hit softer than MinImpactSpeed isn't a landing.
	ParticleEmitterComponent soft = QuietDebris();
	soft.Collision = ParticleCollision::Light;
	soft.MinImpactSpeed = 50.0f;
	soft.Dust = true;
	soft.StartSize = soft.EndSize = 0.2f;
	soft.Speed = 0.0f;
	soft.Clamp();
	DebrisSystem::SetShapes(soft, {});
	ParticleSystem::Emit(soft, 1);
	ParticleSystem::Update(soft, glm::mat4(1.0f), glm::vec3(0.0f), 0.0f);
	soft.RuntimeParticles[0].Position = glm::vec3(0.0f, 2.0f, 0.0f);
	CHECK(Fall(soft, 1.0f / 60.0f, 120).empty());
	CHECK(soft.RuntimeDust.empty());
}

TEST_CASE("A scene's mesh emitter: chunks land on colliders in play, pass through in the editor, and are saved")
{
	Ref<Scene> edited = CreateRef<Scene>("Debris");
	Scene& scene = *edited;
	Entity floor = scene.CreateEntity("Floor");
	floor.AddComponent<RigidBodyComponent>().Type = RigidBodyType::Static;
	floor.AddComponent<BoxColliderComponent>().HalfExtents = glm::vec3(10.0f, 0.5f, 10.0f);
	floor.GetTransform().Translation = glm::vec3(0.0f, -0.5f, 0.0f);	// Its top is y = 0

	// A fixed ID: an emitter's random sequence comes from its entity's ID, and where forty chunks land
	// decides how high their pile stands below. With a new random ID each run, the pile's height varied
	// from run to run (checked over 210 IDs: 0.28 to 0.62 m in a Debug build).
	Entity rubble = scene.CreateEntityWithUUID(UUID(1), "Rubble");
	rubble.GetTransform().Translation = glm::vec3(0.0f, 3.0f, 0.0f);
	ParticleEmitterComponent& emitter = rubble.AddComponent<ParticleEmitterComponent>();
	emitter.Look = ParticleLook::Mesh;
	emitter.Meshes = { "Builtin/Cube" };
	emitter.Looping = false;
	emitter.Rate = 0.0f;
	emitter.Burst = 12;
	emitter.Lifetime = 20.0f;
	emitter.Speed = 2.0f;
	emitter.SpreadAngle = 60.0f;
	emitter.StartSize = emitter.EndSize = 0.25f;
	emitter.GravityScale = 1.0f;
	emitter.Collision = ParticleCollision::Light;
	emitter.Dust = true;
	emitter.DustColor = glm::vec4(0.5f, 0.4f, 0.3f, 0.7f);
	emitter.LandingSound = "Sounds/Thud.wav";
	emitter.LandingPitchVariation = 0.3f;
	emitter.Clamp();
	REQUIRE(emitter.WorldSpace);

	// In the editor there are no colliders yet: the preview falls through the floor.
	for (int i = 0; i < 90; i++)
		scene.OnUpdateEditor(Timestep(1.0f / 60.0f));
	{
		const ParticleEmitterComponent& preview = rubble.GetComponent<ParticleEmitterComponent>();
		REQUIRE(preview.RuntimeParticles.size() == 12);
		for (const Particle& chunk : preview.RuntimeParticles)
			CHECK(chunk.Position.y < -1.0f);
	}

	// In play every chunk comes down onto the floor and rests on it, as the model's half size above it.
	Ref<Scene> game = Scene::Copy(edited);
	game->OnRuntimeStart();
	Entity gameRubble = game->FindEntityByName("Rubble");
	REQUIRE(gameRubble);
	for (int i = 0; i < 400; i++)
		game->OnUpdateRuntime(Timestep(1.0f / 60.0f));
	const ParticleEmitterComponent& played = gameRubble.GetComponent<ParticleEmitterComponent>();
	REQUIRE(played.RuntimeParticles.size() == 12);
	// The built-in cube is one meter across.
	REQUIRE(played.RuntimeChunkHalfSizes.size() == 1);
	CHECK(played.RuntimeChunkHalfSizes[0] == glm::vec3(0.5f));
	for (const Particle& chunk : played.RuntimeParticles)
	{
		CHECK(chunk.Resting);
		CHECK(chunk.Landed);
		// Resting at least half its 25 cm size up, and at most its corner's height.
		CHECK(chunk.Position.y >= 0.124f);
		CHECK(chunk.Position.y <= 0.22f);
	}
	game->OnRuntimeStop();

	// With full collisions each chunk is a rigid body: they fall, land, pile up and push a crate.
	emitter.Collision = ParticleCollision::Full;
	emitter.Burst = 40;
	emitter.Speed = 0.5f;
	emitter.SpreadAngle = 10.0f;
	emitter.Clamp();
	Entity crate = scene.CreateEntity("Crate");
	crate.GetTransform().Translation = glm::vec3(0.0f, 0.4f, 0.0f);
	crate.AddComponent<RigidBodyComponent>().Mass = 0.5f;
	crate.AddComponent<BoxColliderComponent>().HalfExtents = glm::vec3(0.4f);
	Ref<Scene> heavy = Scene::Copy(edited);
	heavy->OnRuntimeStart();
	Entity heavyRubble = heavy->FindEntityByName("Rubble");
	Entity heavyCrate = heavy->FindEntityByName("Crate");
	REQUIRE(heavyRubble);
	REQUIRE(heavyCrate);
	heavy->OnUpdateRuntime(Timestep(1.0f / 60.0f));
	CHECK(heavy->GetPhysicsWorld()->GetDebrisBodyCount() == 40);
	const glm::vec3 crateStart = heavy->GetWorldTransform(heavyCrate)[3];
	for (int i = 0; i < 360; i++)
		heavy->OnUpdateRuntime(Timestep(1.0f / 60.0f));
	const ParticleEmitterComponent& piled = heavyRubble.GetComponent<ParticleEmitterComponent>();
	REQUIRE(piled.RuntimeParticles.size() == 40);
	float top = 0.0f;
	int landedCount = 0;
	for (const Particle& chunk : piled.RuntimeParticles)
	{
		CHECK(chunk.Body != 0);
		CHECK(chunk.Position.y > 0.1f);	// On the floor or on others, never through it
		top = std::max(top, chunk.Position.y);
		landedCount += chunk.Landed ? 1 : 0;
	}
	// Forty chunks dropped on one spot can't all lie on the floor: they pile up. A 25 cm chunk alone on the
	// floor is at most its corner's height up (0.2165 m), so one higher is lying on others. How the pile
	// settles changes with the build's floating-point (a Release build's stood 0.29 m high, a Debug build's
	// higher), so this checks only that it is a pile.
	CHECK(top > 0.24f);
	CHECK(landedCount >= 30);
	const glm::vec3 crateEnd = heavy->GetWorldTransform(heavyCrate)[3];
	CHECK(glm::length(crateEnd - crateStart) > 0.05f);
	// Stopping the emitter clears its chunks, and their bodies go too; so do the bodies of a removed emitter.
	ParticleSystem::Stop(heavyRubble.GetComponent<ParticleEmitterComponent>(), true);
	heavy->OnUpdateRuntime(Timestep(1.0f / 60.0f));
	CHECK(heavy->GetPhysicsWorld()->GetDebrisBodyCount() == 0);
	ParticleSystem::Play(heavyRubble.GetComponent<ParticleEmitterComponent>());
	heavy->OnUpdateRuntime(Timestep(1.0f / 60.0f));
	CHECK(heavy->GetPhysicsWorld()->GetDebrisBodyCount() == 40);
	heavyRubble.RemoveComponent<ParticleEmitterComponent>();
	heavy->OnUpdateRuntime(Timestep(1.0f / 60.0f));
	CHECK(heavy->GetPhysicsWorld()->GetDebrisBodyCount() == 0);
	heavy->OnRuntimeStop();
	scene.DestroyEntity(crate);
	emitter.Collision = ParticleCollision::Light;
	emitter.Burst = 12;
	emitter.Speed = 2.0f;
	emitter.SpreadAngle = 60.0f;

	// Saved and loaded, the debris settings come back; a sprite emitter saves none of them.
	const Json json = SceneSerializer::SerializeToJson(scene);
	Scene loaded("Loaded");
	REQUIRE(SceneSerializer::DeserializeFromJson(loaded, json));
	Entity loadedRubble = loaded.FindEntityByName("Rubble");
	REQUIRE(loadedRubble);
	const ParticleEmitterComponent& read = loadedRubble.GetComponent<ParticleEmitterComponent>();
	CHECK(read.Look == ParticleLook::Mesh);
	CHECK(read.Meshes == std::vector<std::string> { "Builtin/Cube" });
	CHECK(read.Collision == ParticleCollision::Light);
	CHECK(read.Dust);
	CHECK(read.DustColor == glm::vec4(0.5f, 0.4f, 0.3f, 0.7f));
	CHECK(read.LandingSound == "Sounds/Thud.wav");
	CHECK(read.LandingPitchVariation == doctest::Approx(0.3f));
	CHECK(SceneSerializer::SerializeToJson(loaded)["Entities"].dump() == json["Entities"].dump());

	Entity sparks = scene.CreateEntity("Sparks");
	sparks.AddComponent<ParticleEmitterComponent>();
	const Json withSprites = SceneSerializer::SerializeToJson(scene);
	for (const Json& entity : withSprites["Entities"])
		if (entity.contains("ParticleEmitter") && entity["Name"] == "Sparks")
			CHECK_FALSE(entity["ParticleEmitter"].contains("Look"));

	// Broken values load as defaults and limits.
	Json broken = json;
	for (Json& entity : broken["Entities"])
	{
		if (entity.contains("ParticleEmitter"))
		{
			entity["ParticleEmitter"]["Collision"] = "sticky";
			entity["ParticleEmitter"]["Bounce"] = 7.0f;
			entity["ParticleEmitter"]["Meshes"] = Json::array();
			for (int i = 0; i < 20; i++)
				entity["ParticleEmitter"]["Meshes"].push_back("Builtin/Cube");
		}
	}
	Scene fixed("Fixed");
	REQUIRE(SceneSerializer::DeserializeFromJson(fixed, broken));
	Entity fixedRubble = fixed.FindEntityByName("Rubble");
	REQUIRE(fixedRubble);
	const ParticleEmitterComponent& clamped = fixedRubble.GetComponent<ParticleEmitterComponent>();
	CHECK(clamped.Collision == ParticleCollision::None);
	CHECK(clamped.Bounce == doctest::Approx(1.0f));
	CHECK(clamped.Meshes.size() == ParticleEmitterComponent::MaxMeshes);
}

TEST_CASE("A model's parts fly apart from where each part is, and every chunk is drawn")
{
	const std::filesystem::path assets = BellowsTests::GetTestOutputDirectory() / "DebrisParts";
	std::filesystem::create_directories(assets / "Models");
	std::filesystem::copy_file(BellowsTests::GetSourceDirectory() / "BellowsTests" / "Data" / "FoundryCharacter.glb",
		assets / "Models" / "FoundryCharacter.glb", std::filesystem::copy_options::overwrite_existing);
	AssetManager::SetAssetDirectory(assets);
	const Ref<Mesh> model = AssetManager::GetMesh("Models/FoundryCharacter.glb");
	REQUIRE(model);
	REQUIRE(model->GetPartNames() == std::vector<std::string> { "Body", "Sword", "Crate" });

	Scene scene("Parts");
	Entity statue = scene.CreateEntity("Statue");
	statue.GetTransform().Translation = glm::vec3(4.0f, 0.0f, 0.0f);
	ParticleEmitterComponent& emitter = statue.AddComponent<ParticleEmitterComponent>();
	emitter.Look = ParticleLook::Mesh;
	emitter.MeshParts = true;
	emitter.Meshes = { "Models/FoundryCharacter.glb" };
	emitter.PlayOnStart = false;
	emitter.Rate = 0.0f;
	emitter.Burst = 3;
	emitter.Speed = 0.0f;
	emitter.GravityScale = 0.0f;
	emitter.StartSize = emitter.EndSize = 1.0f;
	emitter.Lifetime = 10.0f;
	ParticleSystem::Play(emitter);
	scene.OnUpdateEditor(Timestep(0.0f));

	const ParticleEmitterComponent& broken = statue.GetComponent<ParticleEmitterComponent>();
	REQUIRE(broken.RuntimeChunkCenters.size() == 3);
	REQUIRE(broken.RuntimePartHidden.size() == 3);
	REQUIRE(broken.RuntimeParticles.size() == 3);
	for (uint16_t part = 0; part < 3; part++)
	{
		const Particle& chunk = broken.RuntimeParticles[part];
		CHECK(chunk.Mesh == part);
		// Each starts where its part is in the model, turned as the model is, so the model looks whole.
		const glm::vec3 expected = broken.RuntimeChunkCenters[part] + glm::vec3(4.0f, 0.0f, 0.0f);
		CHECK(glm::all(glm::epsilonEqual(chunk.Position, expected, 1e-4f)));
		CHECK(glm::all(glm::epsilonEqual(glm::vec3(DebrisSystem::GetChunkTransform(broken, chunk, glm::mat4(1.0f))[3]),
			glm::vec3(4.0f, 0.0f, 0.0f), 1e-3f)));
		// Drawing a part leaves out every other part's submeshes.
		const std::vector<uint8_t>& hidden = broken.RuntimePartHidden[part];
		REQUIRE(hidden.size() == model->GetSubmeshes().size());
		for (size_t submesh = 0; submesh < hidden.size(); submesh++)
			CHECK((hidden[submesh] == 0) == (model->GetPartName(submesh) == model->GetPartNames()[part]));
	}
	// A burst past the part count starts again from the first part.
	ParticleSystem::Emit(statue.GetComponent<ParticleEmitterComponent>(), 1);
	scene.OnUpdateEditor(Timestep(0.0f));
	CHECK(statue.GetComponent<ParticleEmitterComponent>().RuntimeParticles.back().Mesh == 0);
}

TEST_CASE("[gpu] Mesh particles draw their models, and dust draws where chunks land")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();
	constexpr uint32_t size = 96;
	SceneRenderer renderer;
	renderer.SetViewportSize(size, size);
	RenderCamera camera;
	camera.Position = glm::vec3(0.0f, 0.0f, 5.0f);
	camera.View = glm::lookAt(camera.Position, glm::vec3(0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
	camera.Projection = Math::PerspectiveProjection(glm::radians(50.0f), 1.0f, 0.1f, 100.0f);
	const auto draw = [&](Scene& scene)
	{
		for (int frame = 0; frame < 2; frame++)
			scene.OnRender(renderer, camera);
		return Renderer::ReadbackTexture(renderer.GetFinalImage());
	};
	const auto differing = [&](const Image& a, const Image& b)
	{
		uint32_t count = 0;
		for (uint32_t y = 0; y < size; y++)
			for (uint32_t x = 0; x < size; x++)
				count += glm::any(glm::greaterThan(glm::abs(glm::ivec4(a.GetPixel(x, y)) - glm::ivec4(b.GetPixel(x, y))), glm::ivec4(8))) ? 1 : 0;
		return count;
	};
	const auto plain = [](Scene& scene)
	{
		SceneRendererSettings& settings = scene.GetSettings().Rendering;
		settings.BloomEnabled = false;
		settings.SSAOEnabled = false;
		settings.FXAAEnabled = false;
		settings.ShadowsEnabled = false;
		settings.Vignette = 0.0f;
	};

	Scene empty("Empty");
	plain(empty);
	const Image background = draw(empty);

	Scene scene("Chunks");
	plain(scene);
	Entity rubble = scene.CreateEntity("Rubble");
	ParticleEmitterComponent& emitter = rubble.AddComponent<ParticleEmitterComponent>();
	emitter.Look = ParticleLook::Mesh;
	emitter.Meshes = { "Builtin/Cube", "Builtin/Sphere" };
	emitter.PlayOnStart = false;
	emitter.Rate = 0.0f;
	emitter.Speed = 0.0f;
	emitter.GravityScale = 0.0f;
	emitter.StartSize = emitter.EndSize = 0.6f;
	emitter.Lifetime = 10.0f;
	ParticleSystem::Emit(emitter, 6);
	scene.OnUpdateEditor(Timestep(0.0f));
	ParticleEmitterComponent& live = rubble.GetComponent<ParticleEmitterComponent>();
	REQUIRE(live.RuntimeParticles.size() == 6);
	for (size_t i = 0; i < live.RuntimeParticles.size(); i++)
		live.RuntimeParticles[i].Position = glm::vec3(-1.5f + 0.6f * static_cast<float>(i), 0.0f, 0.0f);
	const Image chunks = draw(scene);
	CHECK(renderer.GetStatistics().Meshes >= 6);
	CHECK(differing(chunks, background) > 400);
	chunks.SavePNG(BellowsTests::GetTestOutputDirectory() / "Debris_Chunks.png");

	// Shrunk to nothing, they aren't drawn.
	live.StartSize = live.EndSize = 0.0f;
	CHECK(differing(draw(scene), background) == 0);

	// Dust: soft puffs, drawn whether or not chunks are.
	live.Dust = true;
	live.DustSize = 1.5f;
	live.DustColor = glm::vec4(1.0f, 1.0f, 1.0f, 1.0f);
	DebrisSystem::AddDust(live, { glm::vec3(0.0f), glm::vec3(0.0f, 0.0f, 1.0f), 5.0f });
	DebrisSystem::UpdateDust(live, 0.2f);
	REQUIRE_FALSE(live.RuntimeDust.empty());
	const Image dust = draw(scene);
	CHECK(differing(dust, background) > 100);
	dust.SavePNG(BellowsTests::GetTestOutputDirectory() / "Debris_Dust.png");

	CHECK(RenderDevice::GetValidationErrorCount() == 0);
}
