#include <doctest/doctest.h>

#include "TestUtilities.h"

#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Core/FileSystem.h"
#include "Bellows/Math/Easing.h"
#include "Bellows/Navigation/NavAgents.h"
#include "Bellows/Navigation/NavMesh.h"
#include "Bellows/Scene/Components.h"
#include "Bellows/Scene/Entity.h"
#include "Bellows/Scene/Scene.h"
#include "Bellows/Scene/Tweens.h"
#include "Bellows/Scripting/ScriptApi.h"
#include "Bellows/Scripting/ScriptEngine.h"
#include "Bellows/Scripting/TweenProperties.h"

#include <glm/gtc/matrix_transform.hpp>

#include <string>

using namespace Bellows;

namespace {

	constexpr float c_Frame = 1.0f / 60.0f;

	// A box thrown sideways over static ground: it flies, lands, slides and stops, so physics, contacts
	// and friction all take part. Interpolation is off, so the entity is where physics has it.
	struct ThrowScene
	{
		Ref<Scene> Play = CreateRef<Scene>("Game speed");
		Entity Box;

		ThrowScene()
		{
			Play->GetSettings().FixedTimestep = c_Frame;
			Play->GetSettings().PhysicsInterpolation = false;
			Entity ground = Play->CreateEntity("Ground");
			ground.GetTransform().Translation = { 0.0f, -0.5f, 0.0f };
			ground.AddComponent<RigidBodyComponent>().Type = RigidBodyType::Static;
			ground.AddComponent<BoxColliderComponent>().HalfExtents = { 40.0f, 0.5f, 40.0f };
			Box = Play->CreateEntity("Box");
			Box.GetTransform().Translation = { 0.0f, 3.0f, 0.0f };
			Box.AddComponent<RigidBodyComponent>();
			Box.AddComponent<BoxColliderComponent>();
			Play->OnRuntimeStart();
			Play->GetPhysicsWorld()->SetLinearVelocity(Box, { 4.0f, 2.0f, 1.0f });
		}

		~ThrowScene()
		{
			Play->OnRuntimeStop();
		}

		void Run(int frames)
		{
			for (int i = 0; i < frames; i++)
				Play->OnUpdateRuntime(Timestep(c_Frame));
		}

		glm::vec3 Position() { return Box.GetTransform().Translation; }
	};

	// A Python script that counts its updates in the name of the entity it's on.
	constexpr const char* c_CounterScript = R"PY(
import bellows

class Counter(bellows.Script):
    updates = 0

    def on_update(self, dt):
        self.updates += 1
        self.entity.name = f"Updates {self.updates}"
)PY";

}

TEST_CASE("A sped-up game reaches the same physics state in a quarter of the frames")
{
	ThrowScene normal, fast;
	fast.Play->SetTimeScale(4.0f);
	normal.Run(240);
	fast.Run(60);

	// Four seconds of game time each, so the same 240 physics steps.
	CHECK(normal.Play->GetTime() == doctest::Approx(4.0f).epsilon(1e-4));
	CHECK(fast.Play->GetTime() == doctest::Approx(4.0f).epsilon(1e-4));
	INFO("normal ", normal.Position().x, ", ", normal.Position().y, ", ", normal.Position().z, "; fast ", fast.Position().x, ", ", fast.Position().y, ", ", fast.Position().z);
	CHECK(normal.Position().x > 2.0f);										// It flew and slid
	CHECK(normal.Position().y == doctest::Approx(0.5f).epsilon(0.02));		// and came to rest on the ground
	CHECK(glm::distance(normal.Position(), fast.Position()) < 1e-4f);

	// Slow motion: half the game time in the same frames.
	ThrowScene slow;
	slow.Play->SetTimeScale(0.5f);
	slow.Run(60);
	CHECK(slow.Play->GetTime() == doctest::Approx(0.5f).epsilon(1e-4));
}

TEST_CASE("A slow frame of a sped-up game takes at most five frames' physics steps for each time of the speed")
{
	// 10x speed and a tenth-of-a-second frame would need 60 steps; it takes at most 50 (5 per 1x of
	// speed), so a PC that can't keep up falls behind instead of spiraling.
	ThrowScene fast, reference;
	fast.Play->SetTimeScale(10.0f);
	fast.Play->OnUpdateRuntime(Timestep(0.1f));
	reference.Run(50);
	INFO("fast x ", fast.Position().x, ", 50 steps at 1x ", reference.Position().x);
	CHECK(fast.Position().x > 3.0f);
	CHECK(glm::distance(fast.Position(), reference.Position()) < 1e-4f);
	CHECK(fast.Play->GetTime() == doctest::Approx(1.0f).epsilon(1e-4));		// time() still counts the full second
}

TEST_CASE("Tweens, and agents walking on a navmesh, follow the game's speed")
{
	SUBCASE("a one-second tween at 2x finishes in half a second")
	{
		Ref<Scene> play = CreateRef<Scene>("Tween speed");
		Entity box = play->CreateEntity("Box");
		play->OnRuntimeStart();
		play->SetTimeScale(2.0f);
		TweenSettings settings;
		settings.Property = &Scripting::FindTweenProperty("position");
		settings.Value = glm::vec4(10.0f, 0.0f, 0.0f, 0.0f);
		settings.Duration = 1.0;
		settings.Ease = Math::FindEaseCurve("linear");
		const uint64_t id = play->GetTweens()->Start(box.GetUUID(), settings);
		for (int i = 0; i < 15; i++)
			play->OnUpdateRuntime(Timestep(c_Frame));
		CHECK(box.GetTransform().Translation.x == doctest::Approx(5.0f).epsilon(0.01));
		for (int i = 0; i < 16; i++)
			play->OnUpdateRuntime(Timestep(c_Frame));
		CHECK_FALSE(play->GetTweens()->IsRunning(id));
		CHECK(box.GetTransform().Translation.x == doctest::Approx(10.0f));
		play->OnRuntimeStop();
	}

	SUBCASE("an agent at 8x arrives in an eighth of the frames and stops where it does at 1x")
	{
		auto walk = [](float scale, glm::vec3& end)
		{
			NavMeshGeometry geometry;
			geometry.AddTriangle({ -10.0f, 0.0f, -10.0f }, { -10.0f, 0.0f, 10.0f }, { 10.0f, 0.0f, 10.0f });
			geometry.AddTriangle({ -10.0f, 0.0f, -10.0f }, { 10.0f, 0.0f, 10.0f }, { 10.0f, 0.0f, -10.0f });
			std::string error;
			Scope<NavMesh> navMesh = NavMesh::Build(geometry, {}, error);
			REQUIRE(navMesh);
			Scope<Scene> play = CreateScope<Scene>("Agent speed");
			play->SetNavMesh(Ref<NavMesh>(navMesh.release()));
			Entity walker = play->CreateEntity("Walker");
			walker.GetTransform().Translation = { -6.0f, 0.0f, 0.0f };
			NavAgentComponent& agent = walker.AddComponent<NavAgentComponent>();
			play->OnRuntimeStart();
			play->SetTimeScale(scale);
			agent.RuntimeDestination = glm::vec3(6.0f, 0.0f, 0.0f);
			agent.RuntimeDestinationChanged = true;
			int frames = 0;
			while (agent.RuntimeDestination && frames < 2000)
			{
				play->OnUpdateRuntime(Timestep(c_Frame));
				frames++;
			}
			end = walker.GetTransform().Translation;
			play->OnRuntimeStop();
			return frames;
		};
		glm::vec3 normalEnd(0.0f), fastEnd(0.0f);
		const int normalFrames = walk(1.0f, normalEnd);
		const int fastFrames = walk(8.0f, fastEnd);
		INFO("1x ", normalFrames, " frames to x ", normalEnd.x, "; 8x ", fastFrames, " frames to x ", fastEnd.x);
		REQUIRE(normalFrames < 2000);
		REQUIRE(fastFrames < 2000);
		CHECK(fastFrames * 8 == doctest::Approx(normalFrames).epsilon(0.1));
		CHECK(std::abs(fastEnd.x - 6.0f) < 0.3f);								// Within its stopping distance, not past it
		CHECK(glm::distance(glm::vec2(normalEnd.x, normalEnd.z), glm::vec2(fastEnd.x, fastEnd.z)) < 0.2f);
	}
}

TEST_CASE("A paused game steps one physics step at a time, scripts included, and stays paused")
{
	ScriptEngine::ResetErrorCount();
	const std::filesystem::path assets = BellowsTests::GetTestOutputDirectory() / "GameSpeedStep";
	REQUIRE(FileSystem::WriteTextFile(assets / "Scripts/Counter.py", c_CounterScript));
	AssetManager::SetAssetDirectory(assets);

	ThrowScene step;
	Entity counter = step.Play->CreateEntity("Counter");
	counter.AddComponent<ScriptComponent>().ScriptPath = "Scripts/Counter.py";
	step.Play->SetTimeScale(8.0f);	// A step is one physics step whatever the speed
	step.Run(1);
	REQUIRE(counter.GetName() == "Updates 1");

	step.Play->SetGamePaused(true);
	step.Run(3);
	const glm::vec3 held = step.Position();
	const float heldTime = step.Play->GetTime();
	CHECK(counter.GetName() == "Updates 1");

	step.Play->StepGame(3);
	CHECK(step.Play->IsGamePaused());
	step.Run(5);		// Three steps, then paused again
	CHECK(step.Play->IsGamePaused());
	CHECK(counter.GetName() == "Updates 4");
	CHECK(step.Play->GetTime() - heldTime == doctest::Approx(3.0f * c_Frame).epsilon(1e-4));
	// Three steps of 1/60 s at about 4 m/s sideways.
	CHECK(step.Position().x - held.x == doctest::Approx(3.0f * 4.0f / 60.0f).epsilon(0.05));

	// Resuming plays on at the speed it had.
	step.Play->SetGamePaused(false);
	const float resumed = step.Play->GetTime();
	step.Run(2);
	CHECK(step.Play->GetTime() - resumed == doctest::Approx(2.0f * 8.0f * c_Frame).epsilon(1e-4));
	CHECK(ScriptEngine::GetErrorCount() == 0);
	AssetManager::SetAssetDirectory({});
}

TEST_CASE("The game's speed starts at 1, unpaused with no steps left, each time play starts")
{
	Ref<Scene> play = CreateRef<Scene>("Speed reset");
	play->CreateEntity("Box");
	play->OnRuntimeStart();
	CHECK(play->GetTimeScale() == 1.0f);
	play->SetTimeScale(3.0f);
	play->SetGamePaused(true);
	play->StepGame(5);
	play->OnRuntimeStop();
	play->OnRuntimeStart();
	CHECK(play->GetTimeScale() == 1.0f);
	CHECK_FALSE(play->IsGamePaused());
	const float before = play->GetTime();
	play->OnUpdateRuntime(Timestep(c_Frame));
	CHECK(play->GetTime() - before == doctest::Approx(c_Frame));	// No steps left over from before
	play->OnRuntimeStop();
}
