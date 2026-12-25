#include "bwpch.h"
#include "Bellows/Renderer/GpuParticles.h"

#include "Bellows/Renderer/CustomShader.h"
#include "Bellows/Renderer/Renderer.h"

#include <algorithm>
#include <memory>
#include <unordered_map>

namespace Bellows {

	// The compute pipelines every GPU emitter uses, made once and shared while any emitter lives.
	struct GpuParticlePipelines
	{
		nvrhi::ComputePipelineHandle Reset, Update, Prepare, Emit, Finish, SortKeys, Sort;

		// Each particles shader's own start and process pipelines, made once for every emitter that uses
		// it. Kept while the shader lives under that ID (a reload gives it a new one).
		struct MotionPipelines
		{
			std::weak_ptr<CustomShader> Shader;
			nvrhi::ComputePipelineHandle Emit, Update;
		};
		std::unordered_map<uint64_t, MotionPipelines> Motion;

		bool IsValid() const { return Reset && Update && Prepare && Emit && Finish && SortKeys && Sort; }

		static std::weak_ptr<GpuParticlePipelines>& Shared()
		{
			static std::weak_ptr<GpuParticlePipelines> s_Shared;
			return s_Shared;
		}

		static Ref<GpuParticlePipelines> Get()
		{
			std::weak_ptr<GpuParticlePipelines>& s_Shared = Shared();
			if (Ref<GpuParticlePipelines> shared = s_Shared.lock())
				return shared;
			Ref<GpuParticlePipelines> pipelines = CreateRef<GpuParticlePipelines>();
			nvrhi::IDevice* device = Renderer::GetDevice();
			const auto make = [device](const char* shaderName)
			{
				nvrhi::ComputePipelineDesc desc;
				desc.CS = Renderer::GetShader(shaderName);
				desc.bindingLayouts = { Renderer::GetGpuParticleComputeLayout() };
				return desc.CS ? device->createComputePipeline(desc) : nullptr;
			};
			pipelines->Reset = make("GpuParticleReset.comp");
			pipelines->Update = make("GpuParticleUpdate.comp");
			pipelines->Prepare = make("GpuParticlePrepare.comp");
			pipelines->Emit = make("GpuParticleEmit.comp");
			pipelines->Finish = make("GpuParticleFinish.comp");
			pipelines->SortKeys = make("GpuParticleSortKeys.comp");
			pipelines->Sort = make("GpuParticleSort.comp");
			s_Shared = pipelines;
			return pipelines;
		}
	};

	namespace {

		// The compute passes' push constants (GpuParticleBuffers.glsl's GpuParticlePass).
		struct PassConstants
		{
			glm::uvec4 Params { 0 };
			glm::vec4 Camera { 0.0f };
		};
		static_assert(sizeof(PassConstants) == 32, "GpuParticlePass layout mismatch");

		constexpr uint32_t c_GroupSize = 64;
		constexpr uint32_t c_ParticleBytes = 80;	// GpuParticles.glsl's GpuParticle: five vec4s
		constexpr uint32_t c_PushConstantSlot = 31;	// As the Renderer's binding layouts have it

		uint32_t Groups(uint32_t count)
		{
			return std::max((count + c_GroupSize - 1) / c_GroupSize, 1u);
		}

		nvrhi::BufferHandle CreateStorage(uint64_t bytes, const char* name)
		{
			return Renderer::GetDevice()->createBuffer(nvrhi::BufferDesc()
				.setByteSize(bytes)
				.setStructStride(4)
				.setCanHaveUAVs(true)
				.setInitialState(nvrhi::ResourceStates::UnorderedAccess)
				.setKeepInitialState(true)
				.setDebugName(name));
		}

	}

	GpuParticleEmitter::GpuParticleEmitter(uint32_t capacity)
		: m_Capacity(std::max(capacity, 1u))
	{
		if (!Renderer::IsInitialized())
			return;
		m_Pipelines = GpuParticlePipelines::Get();
		if (!m_Pipelines->IsValid())
			return;

		m_SortSize = 1;
		while (m_SortSize < m_Capacity)
			m_SortSize <<= 1;

		nvrhi::IDevice* device = Renderer::GetDevice();
		m_Constants = device->createBuffer(nvrhi::BufferDesc()
			.setByteSize(sizeof(ShaderInterop::GpuParticleData))
			.setIsConstantBuffer(true)
			.setInitialState(nvrhi::ResourceStates::ConstantBuffer)
			.setKeepInitialState(true)
			.setDebugName("GpuParticleConstants"));
		m_Particles = device->createBuffer(nvrhi::BufferDesc()
			.setByteSize(static_cast<uint64_t>(m_Capacity) * c_ParticleBytes)
			.setStructStride(c_ParticleBytes)
			.setCanHaveUAVs(true)
			.setInitialState(nvrhi::ResourceStates::UnorderedAccess)
			.setKeepInitialState(true)
			.setDebugName("GpuParticles"));
		m_Alive[0] = CreateStorage(static_cast<uint64_t>(m_Capacity) * 4, "GpuParticleAliveA");
		m_Alive[1] = CreateStorage(static_cast<uint64_t>(m_Capacity) * 4, "GpuParticleAliveB");
		m_Dead = CreateStorage(static_cast<uint64_t>(m_Capacity) * 4, "GpuParticleDead");
		m_Counters = CreateStorage(16, "GpuParticleCounters");
		m_Arguments = device->createBuffer(nvrhi::BufferDesc()
			.setByteSize(32)
			.setStructStride(4)
			.setCanHaveUAVs(true)
			.setIsDrawIndirectArgs(true)
			.setInitialState(nvrhi::ResourceStates::UnorderedAccess)
			.setKeepInitialState(true)
			.setDebugName("GpuParticleArguments"));
		m_SortKeys = CreateStorage(static_cast<uint64_t>(m_SortSize) * 4, "GpuParticleSortKeys");
		m_SortIndices = CreateStorage(static_cast<uint64_t>(m_SortSize) * 4, "GpuParticleSortIndices");
		for (nvrhi::BufferHandle& readback : m_Readback)
		{
			readback = device->createBuffer(nvrhi::BufferDesc()
				.setByteSize(16)
				.setCpuAccess(nvrhi::CpuAccessMode::Read)
				.setInitialState(nvrhi::ResourceStates::CopyDest)
				.setKeepInitialState(true)
				.setDebugName("GpuParticleReadback"));
		}

		m_Valid = m_Constants && m_Particles && m_Alive[0] && m_Alive[1] && m_Dead && m_Counters && m_Arguments
			&& m_SortKeys && m_SortIndices && m_Readback[0] && m_Readback[1] && m_Readback[2]
			&& GetComputeSet(0) && GetComputeSet(1);
		if (!m_Valid)
			BW_CORE_ERROR("Couldn't make room on the GPU for {} particles", m_Capacity);
	}

	GpuParticleEmitter::~GpuParticleEmitter() = default;

	nvrhi::IBindingSet* GpuParticleEmitter::GetComputeSet(uint32_t current)
	{
		if (m_ComputeSets[current])
			return m_ComputeSets[current];
		nvrhi::BindingSetDesc desc;
		desc.addItem(nvrhi::BindingSetItem::ConstantBuffer(0, m_Constants));
		desc.addItem(nvrhi::BindingSetItem::StructuredBuffer_UAV(1, m_Particles));
		desc.addItem(nvrhi::BindingSetItem::StructuredBuffer_UAV(2, m_Alive[current]));
		desc.addItem(nvrhi::BindingSetItem::StructuredBuffer_UAV(3, m_Alive[1 - current]));
		desc.addItem(nvrhi::BindingSetItem::StructuredBuffer_UAV(4, m_Dead));
		desc.addItem(nvrhi::BindingSetItem::StructuredBuffer_UAV(5, m_Counters));
		desc.addItem(nvrhi::BindingSetItem::StructuredBuffer_UAV(6, m_Arguments));
		desc.addItem(nvrhi::BindingSetItem::StructuredBuffer_UAV(7, m_SortKeys));
		desc.addItem(nvrhi::BindingSetItem::StructuredBuffer_UAV(8, m_SortIndices));
		desc.addItem(nvrhi::BindingSetItem::PushConstants(c_PushConstantSlot, sizeof(PassConstants)));
		m_ComputeSets[current] = Renderer::GetDevice()->createBindingSet(desc, Renderer::GetGpuParticleComputeLayout());
		return m_ComputeSets[current];
	}

	size_t GpuParticleEmitter::GetMotionShaderCount()
	{
		const Ref<GpuParticlePipelines> shared = GpuParticlePipelines::Shared().lock();
		return shared ? shared->Motion.size() : 0;
	}

	bool GpuParticleEmitter::GetMotionPipelines(const Ref<CustomShader>& shader, nvrhi::IComputePipeline*& emit, nvrhi::IComputePipeline*& update)
	{
		std::erase_if(m_Pipelines->Motion, [](const auto& entry)
		{
			const Ref<CustomShader> held = entry.second.Shader.lock();
			return !held || held->GetID() != entry.first;
		});
		auto [found, added] = m_Pipelines->Motion.try_emplace(shader->GetID());
		GpuParticlePipelines::MotionPipelines& pipelines = found->second;
		if (added)
		{
			pipelines.Shader = shader;
			const auto make = [&](CustomShaderStage stage)
			{
				nvrhi::ComputePipelineDesc desc;
				desc.CS = shader->GetShader(stage);
				desc.bindingLayouts = { Renderer::GetGpuParticleComputeLayout(), Renderer::GetParticleShaderComputeLayout() };
				return desc.CS ? Renderer::GetDevice()->createComputePipeline(desc) : nullptr;
			};
			pipelines.Emit = make(CustomShaderStage::ParticleStart);
			pipelines.Update = make(CustomShaderStage::ParticleProcess);
			if (!pipelines.Emit || !pipelines.Update)
				BW_CORE_ERROR("The GPU couldn't make the pipelines for the particles shader '{}': the particles move the built-in way", shader->GetPath());
		}
		emit = pipelines.Emit;
		update = pipelines.Update;
		return emit && update;
	}

	void GpuParticleEmitter::Step(const ShaderInterop::GpuParticleData& data, bool clear, const ShaderParameters* motion)
	{
		if (!m_Valid)
			return;
		nvrhi::IComputePipeline* emitPipeline = m_Pipelines->Emit;
		nvrhi::IComputePipeline* updatePipeline = m_Pipelines->Update;
		const bool custom = motion && motion->GetKind() == CustomShaderKind::Particles && motion->HasReadyShader()
			&& GetMotionPipelines(motion->GetShader(), emitPipeline, updatePipeline);
		if (!custom)
		{
			emitPipeline = m_Pipelines->Emit;
			updatePipeline = m_Pipelines->Update;
		}
		m_Data = data;
		m_Data.Counts.x = std::min(data.Counts.x, m_Capacity);
		m_Data.Counts.y = m_Capacity;
		// A new emitter starts empty.
		clear = clear || m_Steps == 0;

		ReadAliveCount();
		const uint32_t current = m_Current;
		const nvrhi::BufferHandle readback = m_Readback[m_Steps % m_Readback.size()];
		Renderer::ExecuteImmediate([&](nvrhi::ICommandList* commandList)
		{
			commandList->writeBuffer(m_Constants, &m_Data, sizeof(m_Data));
			if (custom)
			{
				nvrhi::IBuffer* settings = m_MotionSettings.Update(commandList, *motion, "ParticleMotionSettings");
				const uint64_t shaderID = motion->GetShader()->GetID();
				if (!m_MotionSet || m_MotionBoundBuffer != settings || m_MotionBindingsVersion != motion->GetBindingsVersion() || m_MotionShaderID != shaderID)
				{
					nvrhi::BindingSetDesc desc;
					m_MotionSettings.AddBindings(desc, *motion, Renderer::GetLinearWrapSampler());
					m_MotionSet = Renderer::GetDevice()->createBindingSet(desc, Renderer::GetParticleShaderComputeLayout());
					m_MotionBoundBuffer = settings;
					m_MotionBindingsVersion = motion->GetBindingsVersion();
					m_MotionShaderID = shaderID;
				}
			}
			// The emit and update passes take the particles shader's settings as set 1.
			const auto bindingsFor = [&](nvrhi::IComputePipeline* pipeline)
			{
				nvrhi::BindingSetVector bindings = { GetComputeSet(current) };
				if (custom && (pipeline == emitPipeline || pipeline == updatePipeline))
					bindings.push_back(m_MotionSet);
				return bindings;
			};
			const auto run = [&](nvrhi::IComputePipeline* pipeline, uint32_t groups)
			{
				nvrhi::ComputeState state;
				state.pipeline = pipeline;
				state.bindings = bindingsFor(pipeline);
				commandList->setComputeState(state);
				const PassConstants constants;
				commandList->setPushConstants(&constants, sizeof(constants));
				commandList->dispatch(groups);
			};
			if (clear)
				run(m_Pipelines->Reset, Groups(m_Capacity));

			// The live particles, as many as last step left: the dispatch's size is on the GPU.
			nvrhi::ComputeState update;
			update.pipeline = updatePipeline;
			update.bindings = bindingsFor(updatePipeline);
			update.indirectParams = m_Arguments;
			commandList->setComputeState(update);
			const PassConstants constants;
			commandList->setPushConstants(&constants, sizeof(constants));
			commandList->dispatchIndirect(16);

			run(m_Pipelines->Prepare, 1);
			run(emitPipeline, Groups(m_Data.Counts.x));
			run(m_Pipelines->Finish, 1);
			commandList->copyBuffer(readback, 0, m_Counters, 0, 16);
		});
		// The list the step filled holds the live particles now.
		m_Current = 1 - current;
		m_Steps++;
	}

	void GpuParticleEmitter::ReadAliveCount()
	{
		// The copy made the most steps ago: the GPU has long finished it.
		if (m_Steps < m_Readback.size())
			return;
		nvrhi::IDevice* device = Renderer::GetDevice();
		const nvrhi::BufferHandle& oldest = m_Readback[m_Steps % m_Readback.size()];
		if (const auto* counters = static_cast<const uint32_t*>(device->mapBuffer(oldest, nvrhi::CpuAccessMode::Read)))
		{
			m_AliveCount = std::min(counters[0], m_Capacity);
			device->unmapBuffer(oldest);
		}
	}

	void GpuParticleEmitter::Sort(nvrhi::ICommandList* commandList, const glm::vec3& camera)
	{
		if (!m_Valid)
			return;
		// After a step the live list is the one the binding set of m_Current reads as "this frame's".
		nvrhi::IBindingSet* set = GetComputeSet(m_Current);
		const auto run = [&](nvrhi::IComputePipeline* pipeline, const PassConstants& constants)
		{
			nvrhi::ComputeState state;
			state.pipeline = pipeline;
			state.bindings = { set };
			commandList->setComputeState(state);
			commandList->setPushConstants(&constants, sizeof(constants));
			commandList->dispatch(Groups(m_SortSize));
		};
		PassConstants keys;
		keys.Params.z = m_SortSize;
		keys.Camera = glm::vec4(camera, 0.0f);
		run(m_Pipelines->SortKeys, keys);
		for (uint32_t k = 2; k <= m_SortSize; k <<= 1)
		{
			for (uint32_t j = k >> 1; j > 0; j >>= 1)
			{
				PassConstants step;
				step.Params = glm::uvec4(j, k, m_SortSize, 0);
				run(m_Pipelines->Sort, step);
			}
		}
	}

	nvrhi::IBindingSet* GpuParticleEmitter::GetDrawSet(nvrhi::ITexture* texture, nvrhi::ISampler* sampler, bool sorted)
	{
		if (!m_Valid)
			return nullptr;
		const DrawSetKey key { texture, sampler, sorted ? 2u : m_Current };
		auto it = m_DrawSets.find(key);
		if (it != m_DrawSets.end())
			return it->second;
		nvrhi::BindingSetDesc desc;
		desc.addItem(nvrhi::BindingSetItem::Texture_SRV(0, texture));
		desc.addItem(nvrhi::BindingSetItem::Sampler(1, sampler));
		desc.addItem(nvrhi::BindingSetItem::StructuredBuffer_SRV(2, m_Particles));
		desc.addItem(nvrhi::BindingSetItem::StructuredBuffer_SRV(3, sorted ? m_SortIndices : m_Alive[m_Current]));
		desc.addItem(nvrhi::BindingSetItem::ConstantBuffer(4, m_Constants));
		desc.addItem(nvrhi::BindingSetItem::PushConstants(c_PushConstantSlot, sizeof(ShaderInterop::TextData)));
		nvrhi::BindingSetHandle set = Renderer::GetDevice()->createBindingSet(desc, Renderer::GetGpuParticleDrawLayout());
		m_DrawSets[key] = set;
		return set;
	}

}
