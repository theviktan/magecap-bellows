#include "bwpch.h"
#include "Bellows/Renderer/Blitter.h"

#include "Bellows/Renderer/Renderer.h"

namespace Bellows {

	Blitter::Blitter(uint32_t maxBlitsInFlight)
	{
		m_Constants = Renderer::GetDevice()->createBuffer(nvrhi::BufferDesc()
			.setByteSize(16).setIsConstantBuffer(true).setIsVolatile(true).setMaxVersions(maxBlitsInFlight).setDebugName("BlitConstants"));
	}

	nvrhi::GraphicsPipelineHandle Blitter::GetPipeline(Pass pass, nvrhi::IFramebuffer* framebuffer)
	{
		const nvrhi::FramebufferInfo& info = framebuffer->getFramebufferInfo();
		for (const PipelineEntry& entry : m_Pipelines)
		{
			if (entry.Kind == pass && entry.Info == info)
				return entry.Pipeline;
		}

		nvrhi::GraphicsPipelineDesc desc;
		desc.VS = Renderer::GetShader("Fullscreen.vert");
		desc.PS = Renderer::GetShader(pass == Pass::HDR10 ? "HDR10Encode.frag" : "Blit.frag");
		desc.bindingLayouts = { Renderer::GetPostProcessBindingLayout() };
		desc.renderState.rasterState.setCullNone().setDepthClipEnable(true);
		desc.renderState.depthStencilState.setDepthTestEnable(false).setDepthWriteEnable(false);
		nvrhi::GraphicsPipelineHandle pipeline = Renderer::GetDevice()->createGraphicsPipeline(desc, info);
		m_Pipelines.push_back({ pass, info, pipeline });
		return pipeline;
	}

	void Blitter::Blit(nvrhi::ICommandList* commandList, nvrhi::ITexture* source, nvrhi::IFramebuffer* destination)
	{
		const float unused[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
		Draw(commandList, Pass::Copy, source, destination, unused);
	}

	void Blitter::BlitMip(nvrhi::ICommandList* commandList, nvrhi::ITexture* source, uint32_t sourceMip, nvrhi::IFramebuffer* destination)
	{
		const float unused[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
		Draw(commandList, Pass::Copy, source, destination, unused, sourceMip);
	}

	void Blitter::EncodeHDR10(nvrhi::ICommandList* commandList, nvrhi::ITexture* source, nvrhi::IFramebuffer* destination,
		float uiNits, float peakNits)
	{
		const float constants[4] = { uiNits, peakNits, 0.0f, 0.0f };
		Draw(commandList, Pass::HDR10, source, destination, constants);
	}

	void Blitter::Draw(nvrhi::ICommandList* commandList, Pass pass, nvrhi::ITexture* source, nvrhi::IFramebuffer* destination,
		const float (&constants)[4], uint32_t sourceMip)
	{
		auto makeBindingSet = [&](const nvrhi::TextureSubresourceSet& subresources)
		{
			nvrhi::ITexture* white = Renderer::GetWhiteTexture()->GetHandle();
			nvrhi::BindingSetDesc desc;
			desc.addItem(nvrhi::BindingSetItem::ConstantBuffer(0, m_Constants));
			desc.addItem(nvrhi::BindingSetItem::Texture_SRV(1, source, nvrhi::Format::UNKNOWN, subresources));
			for (uint32_t slot = 2; slot <= 4; slot++)
				desc.addItem(nvrhi::BindingSetItem::Texture_SRV(slot, white));
			desc.addItem(nvrhi::BindingSetItem::Sampler(5, Renderer::GetLinearClampSampler()));
			desc.addItem(nvrhi::BindingSetItem::Sampler(6, Renderer::GetPointClampSampler()));
			return Renderer::GetDevice()->createBindingSet(desc, Renderer::GetPostProcessBindingLayout());
		};

		nvrhi::IBindingSet* bindingSet = nullptr;
		if (sourceMip == UINT32_MAX)
		{
			auto it = m_BindingSets.find(source);
			if (it == m_BindingSets.end())
			{
				// Bound textures change rarely (render-target resizes); drop stale entries when that happens.
				if (m_BindingSets.size() > 8)
					m_BindingSets.clear();
				it = m_BindingSets.emplace(source, std::make_pair(nvrhi::TextureHandle(source), makeBindingSet(nvrhi::AllSubresources))).first;
			}
			bindingSet = it->second.second;
		}
		else
		{
			const std::pair<nvrhi::ITexture*, uint32_t> key(source, sourceMip);
			auto it = m_MipBindingSets.find(key);
			if (it == m_MipBindingSets.end())
			{
				// A texture's whole chain is a handful of sets; many textures' chains are let go now and then.
				if (m_MipBindingSets.size() > 256)
					m_MipBindingSets.clear();
				it = m_MipBindingSets.emplace(key, std::make_pair(nvrhi::TextureHandle(source),
					makeBindingSet(nvrhi::TextureSubresourceSet(sourceMip, 1, 0, 1)))).first;
			}
			bindingSet = it->second.second;
		}

		commandList->writeBuffer(m_Constants, constants, sizeof(constants));

		const nvrhi::FramebufferInfoEx& info = destination->getFramebufferInfo();
		nvrhi::GraphicsState state;
		state.pipeline = GetPipeline(pass, destination);
		state.framebuffer = destination;
		state.viewport.addViewportAndScissorRect(nvrhi::Viewport(static_cast<float>(info.width), static_cast<float>(info.height)));
		state.bindings = { bindingSet };
		commandList->setGraphicsState(state);
		commandList->draw(nvrhi::DrawArguments().setVertexCount(3));
	}

}
