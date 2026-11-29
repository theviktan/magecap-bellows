#include <doctest/doctest.h>

#include "Bellows/Physics/PhysicsWorld.h"
#include "Bellows/Scene/Components.h"
#include "Bellows/Scene/Entity.h"
#include "Bellows/Scene/Scene.h"
#include "Bellows/Scripting/ScriptApi.h"

#include <cmath>
#include <vector>

using namespace Bellows;

namespace {

	// A ball over a floor, its physics at 60 Hz.
	struct FallingBall
	{
		Ref<Scene> World = CreateRef<Scene>("Interpolation");
		Entity Ball;

		explicit FallingBall(bool interpolate)
		{
			World->GetSettings().FixedTimestep = 1.0f / 60.0f;
			World->GetSettings().PhysicsInterpolation = interpolate;
			Entity floor = World->CreateEntity("Floor");
			floor.AddComponent<RigidBodyComponent>().Type = RigidBodyType::Static;
			floor.AddComponent<BoxColliderComponent>().HalfExtents = { 10.0f, 0.5f, 10.0f };
			floor.GetTransform().Translation = { 0.0f, -0.5f, 0.0f };
			Ball = World->CreateEntity("Ball");
			Ball.GetTransform().Translation = { 0.0f, 20.0f, 0.0f };
			Ball.AddComponent<RigidBodyComponent>().Type = RigidBodyType::Dynamic;
			Ball.AddComponent<SphereColliderComponent>().Radius = 0.5f;
			World->OnRuntimeStart();
		}

		~FallingBall()
		{
			World->OnRuntimeStop();
		}

		// The ball's height after each of 'frames' frames of 'seconds'.
		std::vector<float> Heights(int frames, float seconds)
		{
			std::vector<float> heights;
			for (int i = 0; i < frames; i++)
			{
				World->OnUpdateRuntime(seconds);
				heights.push_back(Ball.GetTransform().Translation.y);
			}
			return heights;
		}
	};

	// Frames in which the ball didn't move at all, though it was falling (from the fourth frame: the first
	// physics step comes in the third of 144 Hz frames).
	int StillFrames(const std::vector<float>& heights)
	{
		int still = 0;
		for (size_t i = 3; i < heights.size(); i++)
			still += heights[i] == heights[i - 1] ? 1 : 0;
		return still;
	}

}

TEST_CASE("With interpolation, a falling body moves every frame at a frame rate above the physics rate")
{
	// 144 frames a second over 60 physics steps: without interpolation most frames have no step, so the
	// ball stands still in them and jumps in the others.
	// One playing scene at a time, as in the editor and the runtime.
	constexpr float c_Frame = 1.0f / 144.0f;
	const std::vector<float> smoothHeights = FallingBall(true).Heights(60, c_Frame);
	const std::vector<float> steppedHeights = FallingBall(false).Heights(60, c_Frame);

	CHECK(StillFrames(smoothHeights) == 0);
	CHECK(StillFrames(steppedHeights) > 20);
	// Both are falling the same fall: they end within a physics step of each other.
	CHECK(smoothHeights.back() < 19.5f);	// About 0.8 m in 0.42 s
	CHECK(std::abs(smoothHeights.back() - steppedHeights.back()) < 0.2f);
	// Smooth: each frame's drop is never more than double the one before (no jumps).
	for (size_t i = 3; i < smoothHeights.size(); i++)
	{
		const float drop = smoothHeights[i - 1] - smoothHeights[i];
		const float before = smoothHeights[i - 2] - smoothHeights[i - 1];
		CHECK(drop <= before * 2.0f + 1e-4f);
	}
}

TEST_CASE("A body moved by a script is shown where it was put, not slid there")
{
	FallingBall ball(true);
	ball.Heights(30, 1.0f / 144.0f);
	Scripting::SetWorldPosition(Scripting::ScriptEntity(ball.Ball), glm::vec3(3.0f, 10.0f, 0.0f));
	// Too short a frame for a physics step: the ball stays exactly where it was put.
	ball.World->OnUpdateRuntime(0.001f);
	CHECK(ball.Ball.GetTransform().Translation.x == doctest::Approx(3.0f));
	CHECK(ball.Ball.GetTransform().Translation.y == doctest::Approx(10.0f));
	// Then it falls from there.
	const std::vector<float> heights = ball.Heights(20, 1.0f / 144.0f);
	CHECK(heights.back() < 10.0f);
	CHECK(heights.back() > 9.0f);
	CHECK(ball.Ball.GetTransform().Translation.x == doctest::Approx(3.0f).epsilon(0.001));
}

TEST_CASE("A body at rest stays put with interpolation")
{
	FallingBall ball(true);
	// Long enough to land and settle (and go to sleep).
	ball.Heights(600, 1.0f / 60.0f);
	const std::vector<float> resting = ball.Heights(30, 1.0f / 144.0f);
	CHECK(resting.back() == doctest::Approx(0.5f).epsilon(0.02));
	CHECK(resting.front() == doctest::Approx(resting.back()).epsilon(0.0001));
}
