#include "bwpch.h"
#include "Bellows/Renderer/DeferredGpuWork.h"

namespace Bellows {

	thread_local DeferredGpuWork* DeferredGpuWork::s_Current = nullptr;

	DeferredGpuWork::Scope::Scope(DeferredGpuWork& work)
		: m_Previous(s_Current)
	{
		s_Current = &work;
	}

	DeferredGpuWork::Scope::~Scope()
	{
		s_Current = m_Previous;
	}

	bool DeferredGpuWork::Defer(std::function<void()> work)
	{
		if (!s_Current)
			return false;
		s_Current->m_Work.push_back(std::move(work));
		return true;
	}

	bool DeferredGpuWork::IsDeferring()
	{
		return s_Current != nullptr;
	}

	void DeferredGpuWork::Run()
	{
		std::vector<std::function<void()>> work = std::move(m_Work);
		m_Work.clear();
		for (const std::function<void()>& item : work)
			item();
	}

}
