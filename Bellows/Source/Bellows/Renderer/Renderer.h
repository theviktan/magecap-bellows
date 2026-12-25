#pragma once

#include "Bellows/Core/Base.h"
#include "Bellows/Renderer/Image.h"
#include "Bellows/Renderer/Material.h"
#include "Bellows/Renderer/Mesh.h"
#include "Bellows/Renderer/Texture.h"

#include <glm/glm.hpp>
#include <nvrhi/nvrhi.h>

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace Bellows {

	class RenderDevice;

	// Process-wide rendering services: shaders, shared binding layouts, samplers,
	// default textures, built-in meshes and GPU readback.
	class Renderer
	{
	public:
		static bool Init(RenderDevice& device);
		static void Shutdown();
		static bool IsInitialized();

		static nvrhi::IDevice* GetDevice();
		static RenderDevice& GetRenderDevice();

		// Loads "<ShaderDirectory>/<name>.spv" (e.g. "PBR.frag"). The stage is taken from the extension.
		static nvrhi::ShaderHandle GetShader(const std::string& name);
		static void SetShaderDirectory(const std::filesystem::path& directory);
		static const std::filesystem::path& GetShaderDirectory();

		// Shared binding layouts (see the GLSL include files for the matching declarations).
		static nvrhi::IBindingLayout* GetSceneBindingLayout();		// set 0 of mesh passes
		static nvrhi::IBindingLayout* GetMaterialBindingLayout();	// set 1 of mesh passes
		// Zeros the size of a custom shader's settings, for materials without one (CustomShader.h).
		static nvrhi::IBuffer* GetEmptyCustomSettingsBuffer();
		static nvrhi::IBindingLayout* GetTerrainBindingLayout();	// set 1 of a terrain's lighting pass
		static nvrhi::IBindingLayout* GetShadowBindingLayout();		// set 0 of the shadow pass
		static nvrhi::IBindingLayout* GetSkinBindingLayout();		// set 2 of skinned mesh passes: joint matrices
		static nvrhi::IBindingLayout* GetMeshUVMapsBindingLayout();	// set 3 of mesh passes: a mesh's UV maps after its first
		// Set 3 for a mesh with only its first UV map.
		static nvrhi::IBindingSet* GetNoUVMapsBindingSet();
		static nvrhi::IBindingLayout* GetPostProcessBindingLayout();	// fullscreen passes
		static nvrhi::IBindingLayout* GetComputeBindingLayout();		// image-based lighting compute passes
		static nvrhi::IBindingLayout* GetLineBindingLayout();		// debug lines
		static nvrhi::IBindingLayout* GetTextBindingLayout();		// text: font atlas, sampler, push constants
		static nvrhi::IBindingLayout* GetFrameBindingLayout();		// set 1: the frame's data (particles' fog)
		// Set 1 of a screen effect's or particle_draw shader: the frame's data (binding 0) and the
		// shader's settings, textures and sampler (CustomShaders::c_SettingsBinding to c_SamplerBinding).
		static nvrhi::IBindingLayout* GetEffectShaderBindingLayout();
		static nvrhi::IBindingLayout* GetGpuParticleComputeLayout();	// GPU particles' compute passes (GpuParticleBuffers.glsl)
		// Set 1 of a particles shader's compute passes: its settings, textures and sampler (CustomShader.h).
		static nvrhi::IBindingLayout* GetParticleShaderComputeLayout();
		static nvrhi::IBindingLayout* GetGpuParticleDrawLayout();	// GPU particles' draw (GpuParticle.vert, Particle.frag)

		static nvrhi::ISampler* GetLinearClampSampler();
		static nvrhi::ISampler* GetLinearWrapSampler();
		static nvrhi::ISampler* GetPointClampSampler();
		static nvrhi::ISampler* GetShadowCompareSampler();
		// A material's sampler: smooth (trilinear, anisotropic) or pixelated, with its wrap modes. One of
		// each kind is made up front, so materials share them.
		static nvrhi::ISampler* GetMaterialSampler(TextureFilter filter = TextureFilter::Linear, TextureWrap wrapU = TextureWrap::Repeat,
			TextureWrap wrapV = TextureWrap::Repeat);

		static const Ref<Texture2D>& GetWhiteTexture();
		static const Ref<Texture2D>& GetBlackTexture();
		static const Ref<Texture2D>& GetFlatNormalTexture();
		static nvrhi::ITexture* GetBlackCubeTexture();
		static nvrhi::ITexture* GetBlackCubeArray();			// One cube, 1 by 1, RGBA16F zeros
		static nvrhi::ITexture* GetBlackTextureArray();
		static nvrhi::ITexture* GetBlackTexture3D();		// 1 by 1 by 1, RGBA16F zeros
		static nvrhi::ITexture* GetBRDFLut();
		// The area lights' tables (AreaLights.h), 64 by 64: RGBA32F and RGBA16F.
		static nvrhi::ITexture* GetLTCMatrixTable();
		static nvrhi::ITexture* GetLTCAmplitudeTable();

		// Built-in primitive meshes are created once and shared.
		static Ref<Mesh> GetPrimitiveMesh(PrimitiveMesh primitive);

		// Records commands into a fresh command list and submits it.
		// When waitForCompletion is true the call blocks until the GPU has finished.
		static void ExecuteImmediate(const std::function<void(nvrhi::ICommandList*)>& record, bool waitForCompletion = false);

		// Copies a color texture to the CPU as RGBA8 (supports RGBA8, BGRA8, sRGB variants and RGBA16F).
		static Image ReadbackTexture(nvrhi::ITexture* texture);
		// Copies an RGBA16F, RGBA32F or RG16F (as x and y, with z 0 and w 1) texture to the CPU as it is,
		// values above 1 and all, row by row.
		static std::vector<glm::vec4> ReadbackTextureFloat(nvrhi::ITexture* texture);
		// Reads one pixel of an R32_UINT texture (entity picking).
		static uint32_t ReadbackPixelUInt(nvrhi::ITexture* texture, uint32_t x, uint32_t y);
	};

}
