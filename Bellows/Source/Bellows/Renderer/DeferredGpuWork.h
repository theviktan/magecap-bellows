#pragma once

#include <functional>
#include <vector>

namespace Bellows {

	// GPU work an asset asks for while it loads on a job system thread: buffers and textures are made and
	// filled on the main thread, so the work is recorded and run there afterwards, in order. Loading code
	// doesn't change: meshes and textures check Defer before touching the GPU.
	class DeferredGpuWork
	{
	public:
		// While a Scope lives, GPU work asked for on its thread is recorded in 'work' instead of run.
		class Scope
		{
		public:
			explicit Scope(DeferredGpuWork& work);
			~Scope();
			Scope(const Scope&) = delete;
			Scope& operator=(const Scope&) = delete;
		private:
			DeferredGpuWork* m_Previous;
		};

		// True when this thread records GPU work; then 'work' was recorded, else the caller runs it now.
		static bool Defer(std::function<void()> work);
		static bool IsDeferring();

		// Runs what was recorded, in order (on the main thread), and forgets it. Work may point at the
		// objects that asked for it, so whoever loaded them keeps them alive until then.
		void Run();
		// Forgets what was recorded without running it: for loading that failed, whose objects are gone.
		void Clear() { m_Work.clear(); }
		bool IsEmpty() const { return m_Work.empty(); }
	private:
		std::vector<std::function<void()>> m_Work;
		static thread_local DeferredGpuWork* s_Current;
	};

}
