#include "bwpch.h"
#include "Bellows/Core/JobSystem.h"

#include <algorithm>
#include <chrono>

namespace Bellows {

	JobPool::JobPool(uint32_t workers)
	{
		m_Workers.reserve(workers);
		for (uint32_t i = 0; i < workers; i++)
			m_Workers.emplace_back([this] { WorkerLoop(); });
	}

	JobPool::~JobPool()
	{
		{
			std::lock_guard lock(m_Mutex);
			m_Stopping = true;
		}
		m_Wake.notify_all();
		for (std::thread& worker : m_Workers)
			worker.join();
	}

	void JobPool::WorkerLoop()
	{
		for (;;)
		{
			std::function<void()> task;
			{
				std::unique_lock lock(m_Mutex);
				m_Wake.wait(lock, [this] { return m_Stopping || !m_Queue.empty(); });
				// Work already queued is finished before the pool goes, so no one waits on it forever.
				if (m_Queue.empty())
					return;
				task = std::move(m_Queue.front());
				m_Queue.pop_front();
			}
			task();
		}
	}

	bool JobPool::RunOne()
	{
		std::function<void()> task;
		{
			std::lock_guard lock(m_Mutex);
			if (m_Queue.empty())
				return false;
			task = std::move(m_Queue.front());
			m_Queue.pop_front();
		}
		task();
		return true;
	}

	void JobPool::ParallelFor(size_t count, size_t grain, const std::function<void(size_t, size_t)>& body)
	{
		if (count == 0)
			return;
		grain = std::max<size_t>(grain, 1);
		const size_t pieces = (count + grain - 1) / grain;
		if (m_Workers.empty() || pieces == 1)
		{
			for (size_t begin = 0; begin < count; begin += grain)
				body(begin, std::min(begin + grain, count));
			return;
		}

		// Whoever is free takes the next piece; the caller takes pieces too until none are left, then
		// waits only for pieces other threads are still running.
		struct Shared
		{
			std::atomic<size_t> Next { 0 };
			std::atomic<size_t> Finished { 0 };
			std::mutex ErrorMutex;
			std::exception_ptr Error;
		};
		auto shared = std::make_shared<Shared>();
		const std::function<void(size_t, size_t)>* work = &body;
		auto takePieces = [this, shared, work, pieces, count, grain]
		{
			for (;;)
			{
				const size_t piece = shared->Next.fetch_add(1, std::memory_order_relaxed);
				if (piece >= pieces)
					return;
				const size_t begin = piece * grain;
				try
				{
					(*work)(begin, std::min(begin + grain, count));
				}
				catch (...)
				{
					std::lock_guard lock(shared->ErrorMutex);
					if (!shared->Error)
						shared->Error = std::current_exception();
				}
				if (shared->Finished.fetch_add(1, std::memory_order_acq_rel) + 1 == pieces)
				{
					{
						std::lock_guard lock(m_Mutex);
					}
					m_Progress.notify_all();
				}
			}
		};

		const size_t helpers = std::min<size_t>(m_Workers.size(), pieces - 1);
		{
			std::lock_guard lock(m_Mutex);
			for (size_t i = 0; i < helpers; i++)
				m_Queue.emplace_back(takePieces);
		}
		m_Wake.notify_all();
		takePieces();
		{
			std::unique_lock lock(m_Mutex);
			m_Progress.wait(lock, [&] { return shared->Finished.load(std::memory_order_acquire) == pieces; });
		}
		if (shared->Error)
			std::rethrow_exception(shared->Error);
	}

	JobHandle JobPool::Run(std::function<void()> task)
	{
		JobHandle handle;
		handle.m_State = std::make_shared<JobHandle::State>();
		auto state = handle.m_State;
		auto job = [this, state, task = std::move(task)]
		{
			try
			{
				task();
			}
			catch (...)
			{
				state->Error = std::current_exception();
			}
			state->Done.store(true, std::memory_order_release);
			{
				std::lock_guard lock(m_Mutex);
			}
			m_Progress.notify_all();
		};
		if (m_Workers.empty())
		{
			job();
			return handle;
		}
		{
			std::lock_guard lock(m_Mutex);
			m_Queue.emplace_back(std::move(job));
		}
		m_Wake.notify_one();
		return handle;
	}

	void JobPool::Wait(const JobHandle& handle)
	{
		if (!handle.m_State)
			return;
		while (!handle.IsDone())
		{
			if (RunOne())
				continue;
			std::unique_lock lock(m_Mutex);
			m_Progress.wait_for(lock, std::chrono::milliseconds(1), [&] { return handle.IsDone() || !m_Queue.empty(); });
		}
		if (handle.m_State->Error)
			std::rethrow_exception(handle.m_State->Error);
	}

	namespace {

		// Where work goes before the engine's pool exists: straight onto the calling thread.
		JobPool& InlinePool()
		{
			static JobPool pool(0);
			return pool;
		}

	}

	void JobSystem::Initialize(uint32_t workers)
	{
		if (s_Pool)
			return;
		if (workers == 0)
		{
			const uint32_t cores = std::thread::hardware_concurrency();
			workers = cores > 1 ? cores - 1 : 0;
		}
		s_Pool = CreateScope<JobPool>(std::min(workers, 31u));
		BW_CORE_INFO("Job system ready ({} worker threads)", s_Pool->GetWorkerCount());
	}

	void JobSystem::Shutdown()
	{
		s_Pool.reset();
	}

	void JobSystem::ParallelFor(size_t count, size_t grain, const std::function<void(size_t, size_t)>& body)
	{
		(s_Pool ? *s_Pool : InlinePool()).ParallelFor(count, grain, body);
	}

	JobHandle JobSystem::Run(std::function<void()> task)
	{
		return (s_Pool ? *s_Pool : InlinePool()).Run(std::move(task));
	}

	void JobSystem::Wait(const JobHandle& handle)
	{
		(s_Pool ? *s_Pool : InlinePool()).Wait(handle);
	}

}
