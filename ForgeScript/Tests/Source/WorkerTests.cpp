#include "TestFramework.h"

#include <atomic>
#include <chrono>
#include <map>
#include <mutex>
#include <thread>

using namespace ForgeScript;

namespace {

	// A worker host with a thread of its own for every piece of work, the simplest host there is. The
	// test joins every thread before it ends, so a worker that never stopped would hang the test.
	class ThreadHost : public WorkerHost
	{
	public:
		~ThreadHost() override { JoinAll(); }

		void Run(std::function<void()> work) override
		{
			std::lock_guard lock(m_Mutex);
			m_Threads.emplace_back(std::move(work));
			m_Runs++;
		}

		void JoinAll()
		{
			std::vector<std::thread> threads;
			{
				std::lock_guard lock(m_Mutex);
				threads.swap(m_Threads);
			}
			for (std::thread& thread : threads)
				thread.join();
		}

		int GetRuns()
		{
			std::lock_guard lock(m_Mutex);
			return m_Runs;
		}

	private:
		std::mutex m_Mutex;
		std::vector<std::thread> m_Threads;
		int m_Runs = 0;
	};

	void LoadWorkers(VM& vm, std::map<std::string, std::string> files)
	{
		vm.SetModuleLoader([files](const std::string& name, std::string& outName, std::string& outSource)
		{
			auto found = files.find(name);
			if (found == files.end())
				return false;
			outName = name + ".forge";
			outSource = found->second;
			return true;
		});
	}

	// Calls Update until the condition holds, for up to ten seconds of real time.
	bool UpdateUntil(VM& vm, const std::function<bool()>& done)
	{
		const auto give_up = std::chrono::steady_clock::now() + std::chrono::seconds(10);
		while (!done())
		{
			if (std::chrono::steady_clock::now() > give_up)
				return false;
			vm.Update(1.0 / 60.0);
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
		return true;
	}

	const char* const c_Summer = R"(
when add up with numbers
	set total to 0
	for each n in numbers do
		add n to total
	end
	reply sum with total
end

when spin
	while true do
	end
end
)";

}

TEST_CASE("Workers run on their host's threads, side by side, and their replies come back in order")
{
	ThreadHost host;
	std::vector<std::string> output;
	std::vector<std::string> errors;
	{
		VM vm;
		vm.SetWorkerHost(&host);
		LoadWorkers(vm, { { "summer", c_Summer } });
		vm.SetPrintHandler([&output](const std::string& text) { output.push_back(text); });
		vm.SetErrorHandler([&errors](const ScriptError& error) { errors.push_back(error.ToString()); });
		const LoadResult loaded = vm.Load(R"(
set a to start worker "summer"
set b to start worker "summer"
set big to []
for i from 1 to 20000 do
	add i to big
end
tell a add up with big
tell b add up with [1, 2, 3]
tell a add up with [10, 20]
set from_a to []
set from_b to []
when a says sum with total
	add total to from_a
end
when b says sum with total
	add total to from_b
end
)", "main.forge");
		REQUIRE(loaded.Success);
		Module* main = loaded.LoadedModule;
		CHECK(UpdateUntil(vm, [&] { return vm.ToText(vm.GetGlobal(main, "from_a")) == "[200010000, 30]" &&
			vm.ToText(vm.GetGlobal(main, "from_b")) == "[6]"; }));
		CHECK(host.GetRuns() >= 2);
		CHECK_FALSE(vm.HasWorkerWork());
	}
	host.JoinAll();
	CHECK(errors.empty());
	CHECK(output.empty());
}

TEST_CASE("Stopping a worker in the middle of a message ends its thread")
{
	ThreadHost host;
	std::vector<std::string> errors;
	{
		VM vm;
		vm.SetWorkerHost(&host);
		LoadWorkers(vm, { { "summer", c_Summer } });
		vm.SetErrorHandler([&errors](const ScriptError& error) { errors.push_back(error.ToString()); });
		const LoadResult loaded = vm.Load("set w to start worker \"summer\"\ntell w spin\n", "main.forge");
		REQUIRE(loaded.Success);
		// Give the worker time to be inside its endless loop.
		std::this_thread::sleep_for(std::chrono::milliseconds(50));
		CHECK(vm.HasWorkerWork());
		REQUIRE(vm.RunInModule(loaded.LoadedModule, "w.stop()\n", "main.forge").Success);
		CHECK_EQ(vm.GetWorkerCount(), static_cast<size_t>(0));
		host.JoinAll();
		vm.Update(1.0 / 60.0);
	}
	// The stop isn't the game's mistake, so nothing is reported for it.
	CHECK(errors.empty());
}

TEST_CASE("A VM that goes away while its worker runs leaves the worker to end by itself")
{
	ThreadHost host;
	{
		VM vm;
		vm.SetWorkerHost(&host);
		LoadWorkers(vm, { { "summer", c_Summer } });
		REQUIRE(vm.Load("set w to start worker \"summer\"\ntell w spin\n", "main.forge").Success);
		std::this_thread::sleep_for(std::chrono::milliseconds(50));
	}
	// The VM's end stopped the worker, so its thread finishes and this join returns.
	host.JoinAll();
	CHECK(host.GetRuns() == 1);
}

TEST_CASE("A worker's script can't use the names its host marks as unavailable")
{
	std::vector<std::string> errors;
	VM vm;
	vm.SetWorkerUnavailableNames({ "spawn" }, "it belongs to the game, which only the main script can change.");
	LoadWorkers(vm, { { "maker", "when make\n\tspawn(\"Crate\")\nend\n" } });
	vm.SetErrorHandler([&errors](const ScriptError& error) { errors.push_back(error.Message); });
	REQUIRE(vm.Load("set w to start worker \"maker\"\ntell w make\n", "main.forge").Success);
	vm.Update(1.0 / 60.0);
	REQUIRE_EQ(errors.size(), static_cast<size_t>(1));
	CHECK_EQ(errors[0], "'spawn' can't be used in a worker: it belongs to the game, which only the main script can change. "
		"Work out what you need here and send it back with reply, then use 'spawn' in the script that started the worker.");
	// The main script's own use of the name is untouched: it just has no value here.
	CHECK_FALSE(vm.Load("spawn(\"Crate\")\n", "other.forge").Success);
}

TEST_CASE("A mistake in a worker's script is an error on its start worker line")
{
	std::vector<std::string> errors;
	VM vm;
	LoadWorkers(vm, { { "broken", "set x to\n" } });
	vm.SetErrorHandler([&errors](const ScriptError& error) { errors.push_back(error.ToString()); });
	CHECK_FALSE(vm.Load("set ok to 1\nset w to start worker \"broken\"\n", "main.forge").Success);
	REQUIRE_EQ(errors.size(), static_cast<size_t>(1));
	CHECK_CONTAINS(errors[0], "The worker 'broken.forge' couldn't start:");
	CHECK_CONTAINS(errors[0], "main.forge line 2");
}

TEST_CASE("Checkers report a worker script's mistakes on its start worker line")
{
	VM vm;
	vm.SetWorkerUnavailableNames({ "spawn" }, "it belongs to the game.");
	LoadWorkers(vm, {
		{ "waits", "when go\n\twait 1 second\nend\n" },
		{ "timer", "every 2 seconds\n\tsay 1\nend\n" },
		{ "spread", "when go\n\tfor each n in [1] over 2 frames do\n\tend\nend\n" },
		{ "engine", "when go\n\tspawn(\"Crate\")\nend\n" },
		{ "own", "function spawn(x)\n\treturn x\nend\nwhen go\n\tspawn(1)\nend\n" },
		{ "broken", "when go\n\tset x to\nend\n" } });
	auto mistakes = [&vm](const std::string& source)
	{
		std::vector<std::string> found;
		for (const CompileError& mistake : vm.FindMistakes(source, "main.forge"))
			found.push_back(std::to_string(mistake.Line) + ":" + std::to_string(mistake.Column) + " " + mistake.Message);
		return found;
	};
	const std::string cantWait = "A worker handles each message straight through, so it can't wait. Do the work in one go, and reply when it's done.";
	CHECK_EQ(mistakes("set w to start worker \"waits\"\n"), std::vector<std::string> { "1:23 The worker 'waits.forge' has a mistake on line 2: " + cantWait });
	CHECK_EQ(mistakes("set w to start worker \"timer\"\n"), std::vector<std::string> { "1:23 The worker 'timer.forge' has a mistake on line 1: " + cantWait });
	CHECK_EQ(mistakes("set w to start worker \"spread\"\n"), std::vector<std::string> { "1:23 The worker 'spread.forge' has a mistake on line 2: " + cantWait });
	const std::vector<std::string> engine = mistakes("set w to start worker \"engine\"\n");
	REQUIRE_EQ(engine.size(), static_cast<size_t>(1));
	CHECK_CONTAINS(engine[0], "1:23 The worker 'engine.forge' has a mistake on line 2: 'spawn' can't be used in a worker");
	// A worker's own function by that name is its own business.
	CHECK(mistakes("set w to start worker \"own\"\n").empty());
	const std::vector<std::string> broken = mistakes("set w to start worker \"broken\"\n");
	REQUIRE_EQ(broken.size(), static_cast<size_t>(1));
	CHECK_CONTAINS(broken[0], "The worker 'broken.forge' has a mistake on line 2:");
	CHECK_EQ(mistakes("set w to start worker \"missing\"\n"), std::vector<std::string> {
		"1:23 start worker can't find the script 'missing'. Write its path the way 'use' does, like: start worker \"Planner.forge\"" });
	// Running isn't checking: the script compiles, and the worker's file is only read when it starts.
	CompileError error;
	CHECK_FALSE(vm.Check("set w to start worker \"waits\"\n", "main.forge", error));
}
