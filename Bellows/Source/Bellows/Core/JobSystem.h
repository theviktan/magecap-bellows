#pragma once

#include "Bellows/Core/Base.h"

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <exception>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace Bellows {

	// A task started with JobPool::Run, to wait for.
	class JobHandle
	{
	public:
		JobHandle() = default;
		bool IsValid() const { return m_State != nullptr; }
		bool IsDone() const { return !m_State || m_State->Done.load(std::memory_order_acquire); }
	private:
		struct State
		{
			std::atomic<bool> Done { false };
			std::exception_ptr Error;
		};
		std::shared_ptr<State> m_State;
		friend class JobPool;
	};

	// Worker threads that share out the engine's own work: a loop split across them (ParallelFor), or a
	// task run in the background (Run). The thread that waits helps with the work rather than idling, so
	// waiting inside a job never stalls. Work must not touch what another job is changing; scripts,
	// the scene's registry structure and the GPU stay on the main thread.
	class JobPool
	{
	public:
		// 'workers' threads besides the caller's (0: everything runs on the calling thread).
		explicit JobPool(uint32_t workers);
		~JobPool();
		JobPool(const JobPool&) = delete;
		JobPool& operator=(const JobPool&) = delete;

		uint32_t GetWorkerCount() const { return static_cast<uint32_t>(m_Workers.size()); }

		// Calls body(begin, end) over [0, count) in pieces of at most 'grain' items, on the workers and
		// this thread, and returns when every piece is done. An exception from a piece is thrown here
		// once all pieces have finished.
		void ParallelFor(size_t count, size_t grain, const std::function<void(size_t, size_t)>& body);
		// Starts a task on a worker (on this thread right away when there are none).
		JobHandle Run(std::function<void()> task);
		// Returns when the task is done, running queued work meanwhile; rethrows the task's exception.
		void Wait(const JobHandle& handle);
	private:
		void WorkerLoop();
		// Runs one queued task if there is one.
		bool RunOne();
	private:
		std::vector<std::thread> m_Workers;
		std::deque<std::function<void()>> m_Queue;
		std::mutex m_Mutex;
		std::condition_variable m_Wake;		// Workers: work arrived, or stop
		std::condition_variable m_Progress;	// Waiters: something finished
		bool m_Stopping = false;
	};

	// The engine's pool, made by the Application (one worker per core but the main thread's). Until then,
	// and in tools and tests without one, work runs on the calling thread.
	class JobSystem
	{
	public:
		// 0 workers: as many as the computer has cores, less one.
		static void Initialize(uint32_t workers = 0);
		static void Shutdown();
		static bool IsInitialized() { return s_Pool != nullptr; }
		static uint32_t GetWorkerCount() { return s_Pool ? s_Pool->GetWorkerCount() : 0; }

		static void ParallelFor(size_t count, size_t grain, const std::function<void(size_t, size_t)>& body);
		static JobHandle Run(std::function<void()> task);
		static void Wait(const JobHandle& handle);
	private:
		static inline Scope<JobPool> s_Pool;
	};

}
