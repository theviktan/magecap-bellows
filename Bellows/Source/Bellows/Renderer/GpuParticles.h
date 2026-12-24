#pragma once

#include "Bellows/Core/Base.h"
#include "Bellows/Renderer/ShaderInterop.h"
#include "Bellows/Renderer/ShaderParameters.h"

#include <glm/glm.hpp>
#include <nvrhi/nvrhi.h>

#include <array>
#include <cstdint>
#include <unordered_map>

namespace Bellows {

	struct GpuParticlePipelines;

	// One emitter's particles on the GPU: room for 'capacity' of them, moved by compute passes
	// (GpuParticle*.comp) and drawn straight from that storage (GpuParticle.vert). Free slots are kept
	// on a list, and the live particles on one of two lists that swap each step, so nothing is copied
	// back to the CPU but their count, a few frames late.
	class GpuParticleEmitter
	{
	public:
		explicit GpuParticleEmitter(uint32_t capacity);
		~GpuParticleEmitter();
		GpuParticleEmitter(const GpuParticleEmitter&) = delete;
		GpuParticleEmitter& operator=(const GpuParticleEmitter&) = delete;

		bool IsValid() const { return m_Valid; }
		uint32_t GetCapacity() const { return m_Capacity; }
		// False until the first Step: before it there is nothing to draw.
		bool HasStepped() const { return m_Steps > 0; }

		// One step on the GPU: with 'clear' every particle goes first; then the live ones age and move
		// by data.Step.x seconds, and data.Counts.x new ones are sent (as many as there's room for).
		// A ready particles shader in 'motion' runs its start() on each new one and its process() on each
		// live one after the emitter's own motion. Recorded and sent to the GPU now, so every later draw
		// sees it.
		void Step(const ShaderInterop::GpuParticleData& data, bool clear, const ShaderParameters* motion = nullptr);

		// Puts the live particles in order, farthest from 'camera' (in the particles' space) first, for
		// an alpha-blended draw recorded after it in the same command list.
		void Sort(nvrhi::ICommandList* commandList, const glm::vec3& camera);

		// What a draw binds: 'texture' with 'sampler', the particles, and the live list (sorted by Sort
		// when 'sorted'). The draw's vertex count is in GetArguments() (six vertices a particle).
		nvrhi::IBindingSet* GetDrawSet(nvrhi::ITexture* texture, nvrhi::ISampler* sampler, bool sorted);
		nvrhi::IBuffer* GetArguments() const { return m_Arguments; }

		// Live particles as the GPU last reported (a few steps late); 0 before the first report.
		uint32_t GetAliveCount() const { return m_AliveCount; }
		// The settings of the last step: where the particles are and how they look.
		const ShaderInterop::GpuParticleData& GetData() const { return m_Data; }
	private:
		nvrhi::IBindingSet* GetComputeSet(uint32_t current);
		void ReadAliveCount();
		// A particles shader's emit and update pipelines, made when first needed; null if it can't be.
		bool GetMotionPipelines(const Ref<CustomShader>& shader, nvrhi::IComputePipeline*& emit, nvrhi::IComputePipeline*& update);
	private:
		Ref<GpuParticlePipelines> m_Pipelines;
		bool m_Valid = false;
		uint32_t m_Capacity = 0;
		uint32_t m_SortSize = 0;		// The sort lists' length: a power of two, at least the capacity
		uint32_t m_Current = 0;			// Which of the two live lists holds this frame's particles
		ShaderInterop::GpuParticleData m_Data {};

		nvrhi::BufferHandle m_Constants;
		nvrhi::BufferHandle m_Particles;
		nvrhi::BufferHandle m_Alive[2];
		nvrhi::BufferHandle m_Dead;
		nvrhi::BufferHandle m_Counters;
		nvrhi::BufferHandle m_Arguments;
		nvrhi::BufferHandle m_SortKeys;
		nvrhi::BufferHandle m_SortIndices;
		nvrhi::BindingSetHandle m_ComputeSets[2];

		// Copies of the counters the CPU reads, one per step in flight.
		std::array<nvrhi::BufferHandle, 3> m_Readback;
		uint64_t m_Steps = 0;
		uint32_t m_AliveCount = 0;

		struct DrawSetKey
		{
			nvrhi::ITexture* Texture;
			nvrhi::ISampler* Sampler;
			uint32_t List;			// 0 and 1: a live list; 2: the sorted list
			bool operator==(const DrawSetKey& other) const = default;
		};
		struct DrawSetKeyHash
		{
			size_t operator()(const DrawSetKey& key) const
			{
				return std::hash<const void*>()(key.Texture) ^ (std::hash<const void*>()(key.Sampler) << 1) ^ key.List;
			}
		};
		std::unordered_map<DrawSetKey, nvrhi::BindingSetHandle, DrawSetKeyHash> m_DrawSets;

		// A particles shader: its pipelines (kept while the shader lives under that ID; a reload gives it a
		// new one), and its settings as set 1.
		struct MotionPipelines
		{
			std::weak_ptr<CustomShader> Shader;
			nvrhi::ComputePipelineHandle Emit, Update;
		};
		std::unordered_map<uint64_t, MotionPipelines> m_MotionPipelines;
		ShaderSettingsBuffer m_MotionSettings;
		nvrhi::BindingSetHandle m_MotionSet;
		nvrhi::IBuffer* m_MotionBoundBuffer = nullptr;
		uint64_t m_MotionBindingsVersion = 0;
		uint64_t m_MotionShaderID = 0;
	};

}
