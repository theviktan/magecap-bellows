#pragma once

#include "Bellows/Core/Base.h"

#include <nvrhi/nvrhi.h>

#include <unordered_map>

struct ImDrawData;
struct ImDrawList;
struct ImTextureData;

namespace Bellows {

	class GpuTimer;

	// Renders Dear ImGui draw data with NVRHI. Supports ImGuiBackendFlags_RendererHasTextures,
	// so fonts can be rebuilt at any size at runtime. ImTextureID values are nvrhi::ITexture pointers.
	class ImGuiRenderer
	{
	public:
		ImGuiRenderer();
		~ImGuiRenderer();

		// Images drawn after this in 'drawList' are sampled sharp (nearest: pixel art shown big stays
		// blocky) or smooth (linear, the default), until it's called again. Each draw list starts smooth.
		static void SetNearestSampling(ImDrawList* drawList, bool nearest);

		void Render(ImDrawData* drawData, nvrhi::IFramebuffer* framebuffer, bool clear);
		void Shutdown();
	private:
		void UpdateTexture(ImTextureData* texture, nvrhi::ICommandList* commandList);
		nvrhi::IBindingSet* GetBindingSet(nvrhi::ITexture* texture, bool nearest);
		void CreatePipeline(const nvrhi::FramebufferInfo& framebufferInfo);
	private:
		struct CachedBindingSet
		{
			nvrhi::TextureHandle Texture;
			nvrhi::BindingSetHandle BindingSet;
			uint64_t LastUsedFrame = 0;
		};

		nvrhi::CommandListHandle m_CommandList;
		Scope<GpuTimer> m_GpuTimer; // "Editor UI" in the profiler's GPU times
		nvrhi::ShaderHandle m_VertexShader;
		nvrhi::ShaderHandle m_PixelShader;
		nvrhi::InputLayoutHandle m_InputLayout;
		nvrhi::BindingLayoutHandle m_BindingLayout;
		nvrhi::SamplerHandle m_Sampler;
		nvrhi::SamplerHandle m_NearestSampler;
		nvrhi::GraphicsPipelineHandle m_Pipeline;
		nvrhi::FramebufferInfo m_PipelineFramebufferInfo;

		nvrhi::BufferHandle m_VertexBuffer;
		nvrhi::BufferHandle m_IndexBuffer;
		size_t m_VertexCapacity = 0;
		size_t m_IndexCapacity = 0;

		std::unordered_map<nvrhi::ITexture*, CachedBindingSet> m_BindingSets;
		std::unordered_map<nvrhi::ITexture*, CachedBindingSet> m_NearestBindingSets;
		uint64_t m_FrameCounter = 0;
	};

}
