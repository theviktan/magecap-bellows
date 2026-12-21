#pragma once

#include <nvrhi/nvrhi.h>

#include <cstdint>
#include <map>
#include <unordered_map>
#include <vector>

namespace Bellows {

	// Copies a texture into any framebuffer with a fullscreen pass (scaling with bilinear filtering).
	class Blitter
	{
	public:
		// Each blit writes its constants once; 'maxBlitsInFlight' is how many may wait for the GPU at a time
		// (blits a frame times frames in flight).
		explicit Blitter(uint32_t maxBlitsInFlight = 16);

		void Blit(nvrhi::ICommandList* commandList, nvrhi::ITexture* source, nvrhi::IFramebuffer* destination);
		// One mip of 'source' into 'destination' (the next mip of the same texture, when making a mip chain:
		// each pixel of a half-size mip averages the four under it).
		void BlitMip(nvrhi::ICommandList* commandList, nvrhi::ITexture* source, uint32_t sourceMip, nvrhi::IFramebuffer* destination);
		// The HDR screen's last pass: a frame whose 1.0 is UI white (RenderDevice's composite image) into
		// the HDR10 signal (HDROutput.h), pixel for pixel.
		void EncodeHDR10(nvrhi::ICommandList* commandList, nvrhi::ITexture* source, nvrhi::IFramebuffer* destination,
			float uiNits, float peakNits);
	private:
		enum class Pass : uint8_t { Copy, HDR10 };

		void Draw(nvrhi::ICommandList* commandList, Pass pass, nvrhi::ITexture* source, nvrhi::IFramebuffer* destination,
			const float (&constants)[4], uint32_t sourceMip = UINT32_MAX);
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
		// Binding sets of single mips (BlitMip), by texture and mip.
		std::map<std::pair<nvrhi::ITexture*, uint32_t>, std::pair<nvrhi::TextureHandle, nvrhi::BindingSetHandle>> m_MipBindingSets;
	};

}
