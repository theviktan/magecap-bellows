#pragma once

#include "ForgeScript/Core/Object.h"

#include <atomic>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace ForgeScript {

	class VM;
	struct ScriptError;

	// The mistake 'wait', 'wait for', 'over ... frames' and timers are in a worker's script (Ron, Dec 9 2026:
	// a worker handles each message straight through), at run time and for checkers.
	inline constexpr const char* c_WorkerCantWait = "A worker handles each message straight through, so it can't wait. "
		"Do the work in one go, and reply when it's done.";

	// Gives worker scripts ('start worker "Planner.forge"') threads to run on. ForgeScript hands the host one
	// piece of work at a time per worker, so a worker never runs on two threads at once, and the work
	// touches only that worker's own VM and its message queues, never the VM that started it. Without a
	// host, workers run on the calling thread during VM::Update.
	class WorkerHost
	{
	public:
		virtual ~WorkerHost() = default;
		// Runs the work on another thread, now or soon. It must run it exactly once, even after the VM
		// that started the worker is gone (the work then ends at once).
		virtual void Run(std::function<void()> work) = 0;
	};

	// A value taken out of one VM as plain data, to be made again in another: what a message between a
	// script and its worker carries. Copying out and in is done by the VM on each side, so no heap object
	// ever crosses between threads.
	struct PortableValue
	{
		enum class Type : uint8_t
		{
			Nothing = 0,
			Bool,
			Number,
			Text,
			Vector,
			List,
			Map,           // Items holds key, value, key, value ...
			Object,        // Text is the kind's name, Names its fields in order, Items their values
			Grid,          // Numbers holds width and height, Items the cells row by row
			Queue,
			PriorityQueue, // Items in the order next() gives them, Numbers their priorities
			Set
		};

		Type Kind = Type::Nothing;
		bool Bool = false;
		double X = 0.0; // a number, or a vector's x
		double Y = 0.0;
		double Z = 0.0;
		std::string Text;
		std::vector<std::string> Names;
		std::vector<double> Numbers;
		std::vector<PortableValue> Items;
	};

	// One message: an event name and its values, in either direction.
	struct WorkerMessage
	{
		std::string Event;
		std::vector<PortableValue> Values;
	};

	// What a worker sends back to the VM that started it, read there at the start of its next Update.
	struct WorkerReport
	{
		enum class Type : uint8_t
		{
			Reply, // 'reply plans ready with plans'
			Print, // 'say' in the worker
			Error  // a mistake in the worker: Error holds it
		};

		Type Kind = Type::Reply;
		WorkerMessage Message; // a reply's event and values, or a printed line in Message.Event
		std::string ErrorMessage;
		std::string ErrorFile;
		int ErrorLine = 0;
		std::vector<std::string> ErrorTrace;
	};

	// Everything a worker's threads share. The VM that started the worker keeps it through a WorkerObject;
	// the host's pending work keeps it too, so it outlives a VM that goes away while the work is queued.
	struct WorkerShared
	{
		std::mutex Mutex;
		std::deque<WorkerMessage> Inbox;    // guarded by Mutex
		std::deque<WorkerReport> Outbox;    // guarded by Mutex
		bool Scheduled = false;             // guarded by Mutex: work is with the host or running
		std::atomic<bool> Stopping { false };
		// The worker's own VM and its file's module. Only the thread running the worker's work touches
		// them, after the start on the starting VM's thread.
		std::unique_ptr<VM> Machine;
		Module* WorkerModule = nullptr;
		std::string File;

		WorkerShared();
		~WorkerShared();
		WorkerShared(const WorkerShared&) = delete;
		WorkerShared& operator=(const WorkerShared&) = delete;
	};

	// A worker as a script value: what 'start worker' gives, kept in a variable to 'tell' it things.
	struct WorkerObject : public Object
	{
		std::shared_ptr<WorkerShared> Shared;
		Module* Owner = nullptr; // the script that started it, which gets its replies

		WorkerObject(std::shared_ptr<WorkerShared> shared, Module* owner)
			: Object(ObjectType::Worker), Shared(std::move(shared)), Owner(owner) {}
	};

	// Handles every message waiting in a worker's inbox, one at a time, then returns. Called by the host's
	// threads (or the starting VM's Update without a host); it returns at once once the worker is stopping.
	void RunWorkerMessages(const std::shared_ptr<WorkerShared>& shared);

}
