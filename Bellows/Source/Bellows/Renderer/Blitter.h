#pragma once

#include <nvrhi/nvrhi.h>

#include <cstdint>
#include <unordered_map>
#include <vector>

namespace Bellows {

	// Copies a texture into any framebuffer with a fullscreen pass (scaling with bilinear filtering).
	class Blitter
	{
	public:
		Blitter();

		void Blit(nvrhi::ICommandList* commandList, nvrhi::ITexture* source, nvrhi::IFramebuffer* destination);
		// The HDR screen's last pass: a frame whose 1.0 is UI white (RenderDevice's composite image) into
		// the HDR10 signal (HDROutput.h), pixel for pixel.
		void EncodeHDR10(nvrhi::ICommandList* commandList, nvrhi::ITexture* source, nvrhi::IFramebuffer* destination,
			float uiNits, float peakNits);
	private:
		enum class Pass : uint8_t { Copy, HDR10 };

		void Draw(nvrhi::ICommandList* commandList, Pass pass, nvrhi::ITexture* source, nvrhi::IFramebuffer* destination,
			const float (&constants)[4]);
		nvrhi::GraphicsPipelineHandle GetPipeline(Pass pass, nvrhi::IFramebuffer* framebuffer);
	private:
		struct PipelineEntry
		{
			Pass Kind;
			nvrhi::FramebufferInfo Info;
			nvrhi::GraphicsPipelineHandle Pipeline;
		};

		nvrhi::BufferHandle m_Constants;
		std::vector<PipelineEntry> m_Pipelines;
		std::unordered_map<nvrhi::ITexture*, std::pair<nvrhi::TextureHandle, nvrhi::BindingSetHandle>> m_BindingSets;
	};

}
