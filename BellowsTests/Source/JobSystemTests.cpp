#include <doctest/doctest.h>

#include "TestUtilities.h"

#include "Bellows/Asset/MeshImporter.h"
#include "Bellows/Core/JobSystem.h"
#include "Bellows/Scene/Components.h"
#include "Bellows/Scene/Entity.h"
#include "Bellows/Scene/Scene.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <mutex>
#include <numeric>
#include <stdexcept>
#include <thread>
#include <vector>

using namespace Bellows;

TEST_CASE("A job pool runs every piece of a loop once, on several threads, and passes errors on")
{
	JobPool pool(3);
	CHECK(pool.GetWorkerCount() == 3);

	std::vector<std::atomic<int>> visits(100000);
	std::mutex threadsMutex;
	std::vector<std::thread::id> threads;
	std::atomic<bool> tooBig { false };
	pool.ParallelFor(visits.size(), 37, [&](size_t begin, size_t end)
	{
		if (end - begin > 37)
			tooBig = true;
		for (size_t i = begin; i < end; i++)
			visits[i]++;
		{
			std::lock_guard lock(threadsMutex);
			if (std::find(threads.begin(), threads.end(), std::this_thread::get_id()) == threads.end())
				threads.push_back(std::this_thread::get_id());
		}
		// On a busy computer the thread that took the first piece could take every piece before a worker
		// wakes; holding that piece until another thread has done one shows the work is shared out.
		if (begin == 0)
		{
			const auto giveUp = std::chrono::steady_clock::now() + std::chrono::seconds(10);
			while (std::chrono::steady_clock::now() < giveUp)
			{
				{
					std::lock_guard lock(threadsMutex);
					if (threads.size() >= 2)
						break;
				}
				std::this_thread::yield();
			}
		}
	});
	CHECK_FALSE(tooBig.load());
	CHECK(std::all_of(visits.begin(), visits.end(), [](const std::atomic<int>& count) { return count.load() == 1; }));
	INFO("threads used: ", threads.size());
	CHECK(threads.size() >= 2);

	// A loop inside a piece of a loop finishes (the waiting thread does the inner work itself).
	std::atomic<int> inner { 0 };
	pool.ParallelFor(16, 1, [&](size_t, size_t)
	{
		pool.ParallelFor(100, 10, [&](size_t begin, size_t end) { inner += static_cast<int>(end - begin); });
	});
	CHECK(inner.load() == 1600);

	// An error in one piece comes out of ParallelFor, after every piece has finished.
	std::atomic<int> finished { 0 };
	CHECK_THROWS_WITH_AS(pool.ParallelFor(50, 1, [&](size_t begin, size_t)
	{
		if (begin == 17)
			throw std::runtime_error("piece 17 failed");
		finished++;
	}), "piece 17 failed", std::runtime_error);
	CHECK(finished.load() == 49);

	// Nothing to do, and a single piece, run here.
	pool.ParallelFor(0, 8, [](size_t, size_t) { FAIL("an empty loop runs nothing"); });
	std::thread::id ranOn;
	pool.ParallelFor(5, 8, [&](size_t, size_t) { ranOn = std::this_thread::get_id(); });
	CHECK(ranOn == std::this_thread::get_id());
}

TEST_CASE("Background tasks run on the pool, are waited for, and pass errors on")
{
	JobPool pool(2);
	std::vector<JobHandle> handles;
	std::atomic<int> total { 0 };
	for (int i = 1; i <= 100; i++)
		handles.push_back(pool.Run([&total, i] { total += i; }));
	for (const JobHandle& handle : handles)
		pool.Wait(handle);
	CHECK(total.load() == 5050);
	CHECK(std::all_of(handles.begin(), handles.end(), [](const JobHandle& handle) { return handle.IsDone(); }));

	const JobHandle failing = pool.Run([] { throw std::runtime_error("decode failed"); });
	CHECK_THROWS_WITH_AS(pool.Wait(failing), "decode failed", std::runtime_error);

	// Without workers, a task runs right away on the caller.
	JobPool inlinePool(0);
	bool ran = false;
	const JobHandle now = inlinePool.Run([&] { ran = true; });
	CHECK(ran);
	CHECK(now.IsDone());
	inlinePool.Wait(JobHandle());
}

TEST_CASE("Animators posed side by side on the job system pose as each would alone")
{
	const bool started = !JobSystem::IsInitialized();
	if (started)
		JobSystem::Initialize(3);

	Ref<Mesh> mesh = MeshImporter::ImportGLTF(BellowsTests::GetSourceDirectory() / "BellowsTests" / "Data" / "SkinnedColumn.glb");
	REQUIRE(mesh);
	auto makeColumn = [&](Scene& scene, int index)
	{
		Entity entity = scene.CreateEntity("Column " + std::to_string(index));
		MeshRendererComponent& meshRenderer = entity.AddComponent<MeshRendererComponent>();
		meshRenderer.MeshPath = "Models/SkinnedColumn.glb";
		meshRenderer.LoadedMeshPath = meshRenderer.MeshPath;
		meshRenderer.RuntimeMesh = mesh;
		AnimatorComponent& animator = entity.AddComponent<AnimatorComponent>();
		animator.Clip = index % 2 == 0 ? "Bend" : "Wave";
		animator.Speed = 0.5f + 0.1f * static_cast<float>(index);
		return entity;
	};

	// Twenty columns at different speeds, posed together...
	constexpr int c_Columns = 20;
	Ref<Scene> crowd = CreateRef<Scene>("Crowd");
	std::vector<Entity> columns;
	for (int i = 0; i < c_Columns; i++)
		columns.push_back(makeColumn(*crowd, i));
	crowd->OnRuntimeStart();
	for (int frame = 0; frame < 30; frame++)
		crowd->OnUpdateRuntime(Timestep(1.0f / 60.0f));

	// ...match each column posed in a scene of its own.
	for (int i = 0; i < c_Columns; i++)
	{
		Ref<Scene> alone = CreateRef<Scene>("Alone");
		Entity column = makeColumn(*alone, i);
		alone->OnRuntimeStart();
		for (int frame = 0; frame < 30; frame++)
			alone->OnUpdateRuntime(Timestep(1.0f / 60.0f));
		const std::vector<glm::mat4>& expected = column.GetComponent<AnimatorComponent>().RuntimeSkinMatrices;
		const std::vector<glm::mat4>& posed = columns[static_cast<size_t>(i)].GetComponent<AnimatorComponent>().RuntimeSkinMatrices;
		INFO("column ", i);
		REQUIRE(posed.size() == expected.size());
		REQUIRE_FALSE(posed.empty());
		for (size_t joint = 0; joint < posed.size(); joint++)
			CHECK(posed[joint] == expected[joint]);
		alone->OnRuntimeStop();
	}
	crowd->OnRuntimeStop();
	if (started)
		JobSystem::Shutdown();
}
