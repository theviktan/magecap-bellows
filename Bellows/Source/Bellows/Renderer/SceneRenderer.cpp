#include "bwpch.h"
#include "Bellows/Renderer/SceneRenderer.h"

#include "Bellows/Core/Profiler.h"
#include "Bellows/Math/Math.h"
#include "Bellows/Renderer/GpuParticles.h"
#include "Bellows/Renderer/GpuTimer.h"
#include "Bellows/Core/JobSystem.h"
#include "Bellows/Renderer/MeshLods.h"
#include "Bellows/Renderer/OcclusionBuffer.h"
#include "Bellows/Renderer/RenderDevice.h"
#include "Bellows/Renderer/Renderer.h"

#include <glm/gtc/constants.hpp>
#include <glm/gtc/packing.hpp>
#include <glm/gtc/matrix_transform.hpp>

namespace Bellows {

	namespace {

		constexpr nvrhi::Format c_DepthFormat = nvrhi::Format::D32;
		constexpr nvrhi::Format c_NormalFormat = nvrhi::Format::RGBA8_UNORM;
		constexpr nvrhi::Format c_EntityIDFormat = nvrhi::Format::R32_UINT;
		constexpr nvrhi::Format c_HDRFormat = nvrhi::Format::RGBA16_FLOAT;
		constexpr nvrhi::Format c_MotionFormat = nvrhi::Format::RG16_FLOAT;
		// What the prepass clears motion to: "work it out from the depth" (the sky, and what isn't in it).
		constexpr float c_NoMotion = 100.0f;
		constexpr nvrhi::Format c_SSAOFormat = nvrhi::Format::R8_UNORM;
		// 16-bit so that, with HDR on, highlights can go above 1.0 (UI white); in SDR it holds the same
		// 0 to 1 picture, and the screen's 8 bits come at the end.
		constexpr nvrhi::Format c_LDRFormat = nvrhi::Format::RGBA16_FLOAT;
		constexpr uint32_t c_MaxBloomMips = 6;
		constexpr uint32_t c_VolatileVersions = 64;
		// Each decal image is resampled into one square layer of this size (with its mips).
		constexpr uint32_t c_DecalAtlasSize = 512;
		constexpr uint32_t c_DecalAtlasMips = 10;
		constexpr nvrhi::Format c_DecalAtlasFormat = nvrhi::Format::SRGBA8_UNORM;
		constexpr uint32_t c_PushConstantSlot = 31;

		struct SSAOConstants
		{
			glm::mat4 Projection;
			glm::mat4 InverseProjection;
			glm::vec4 Params;
			glm::vec4 TargetSize;
		};

		struct ReflectionConstants
		{
			glm::mat4 Projection;
			glm::mat4 InverseProjection;
			glm::vec4 TargetSize;
			glm::vec4 Params;
			glm::vec4 Params2;
		};

		struct TemporalConstants
		{
			glm::mat4 InverseViewProjection;
			glm::mat4 PreviousViewProjection;
			glm::vec4 TargetSize;
			glm::vec4 Params;
			glm::vec4 RenderSize;
			glm::vec4 Shift;
		};

		struct UpscaleConstants
		{
			glm::vec4 SourceSize;
		};

		struct ContactShadowConstants
		{
			glm::mat4 Projection;
			glm::mat4 InverseProjection;
			glm::vec4 LightDirection;
			glm::vec4 Params;
			glm::vec4 TargetSize;
		};

		struct BlurConstants
		{
			glm::mat4 InverseProjection;
			glm::vec4 Direction;
		};

		struct SkyConstants
		{
			glm::mat4 InverseViewProjection;
			glm::vec4 CameraPosition;
			glm::vec4 Params;
			glm::vec4 FallbackZenith;
			glm::vec4 FallbackHorizon;
			glm::vec4 FogColor;
			glm::vec4 FogParams;
			glm::vec4 FogParams2;
			glm::vec4 SunDirection;
			glm::vec4 SunColor;
		};

		struct BloomConstants
		{
			glm::vec4 SourceTexelSize;
			glm::vec4 Params;
		};

		struct TonemapConstants
		{
			glm::vec4 Params;
			glm::vec4 Params2;
			glm::vec4 Highlights;	// HDR::HighlightCurve: knee, knee input, slope, peak (peak 0 = SDR)
		};

		struct FXAAConstants
		{
			glm::vec4 TexelSize;
			glm::vec4 Params;
		};

		struct GridConstants
		{
			glm::mat4 ViewProjection;
			glm::mat4 InverseViewProjection;
			glm::vec4 CameraPosition;
			glm::vec4 Params;
			glm::vec4 MinorColor;
			glm::vec4 MajorColor;
		};

		struct OutlineConstants
		{
			glm::vec4 Color;
			glm::vec4 Params;
			glm::uvec4 SelectedIDs[8];
		};

		// A mesh pass's rasterizing: back faces culled or not, and a mirrored transform winding triangles the
		// other way, so its front faces are clockwise (as glTF says for a node with a negative determinant).
		nvrhi::RasterState MeshRasterState(bool doubleSided, bool mirrored)
		{
			nvrhi::RasterState state;
			if (doubleSided)
				state.setCullNone();
			else
				state.setCullBack();
			state.setFrontCounterClockwise(!mirrored).setDepthClipEnable(true);
			return state;
		}

		struct FrustumPlanes
		{
			std::array<glm::vec4, 6> Planes;

			explicit FrustumPlanes(const glm::mat4& viewProjection)
			{
				const glm::mat4 m = glm::transpose(viewProjection);
				Planes[0] = m[3] + m[0];	// Left
				Planes[1] = m[3] - m[0];	// Right
				Planes[2] = m[3] + m[1];	// Bottom
				Planes[3] = m[3] - m[1];	// Top
				Planes[4] = m[2];			// Near (depth 0..1)
				Planes[5] = m[3] - m[2];	// Far
				for (glm::vec4& plane : Planes)
					plane /= glm::length(glm::vec3(plane));
			}

			bool Intersects(const AABB& box) const
			{
				for (const glm::vec4& plane : Planes)
				{
					const glm::vec3 positive(
						plane.x >= 0.0f ? box.Max.x : box.Min.x,
						plane.y >= 0.0f ? box.Max.y : box.Min.y,
						plane.z >= 0.0f ? box.Max.z : box.Min.z);
					if (glm::dot(glm::vec3(plane), positive) + plane.w < 0.0f)
						return false;
				}
				return true;
			}
		};

	}

	const char* TonemapperToString(Tonemapper tonemapper)
	{
		switch (tonemapper)
		{
			case Tonemapper::ACES:		return "ACES";
			case Tonemapper::AgX:		return "AgX";
			case Tonemapper::Reinhard:	return "Reinhard";
			case Tonemapper::None:		return "None";
		}
		return "ACES";
	}

	Tonemapper TonemapperFromString(std::string_view text)
	{
		if (text == "AgX") return Tonemapper::AgX;
		if (text == "Reinhard") return Tonemapper::Reinhard;
		if (text == "None") return Tonemapper::None;
		return Tonemapper::ACES;
	}

	SceneRenderer::SceneRenderer()
	{
		nvrhi::IDevice* device = Renderer::GetDevice();
		m_CommandList = device->createCommandList();

		m_FrameBuffer = CreateVolatileConstantBuffer(sizeof(ShaderInterop::FrameData), "FrameConstants");
		m_FrameSet = device->createBindingSet(nvrhi::BindingSetDesc().addItem(nvrhi::BindingSetItem::ConstantBuffer(0, m_FrameBuffer)),
			Renderer::GetFrameBindingLayout());
		m_LightBuffer = CreateVolatileConstantBuffer(sizeof(ShaderInterop::LightData), "LightConstants");
		m_DecalBuffer = CreateVolatileConstantBuffer(sizeof(ShaderInterop::DecalData), "DecalConstants");
		m_AreaShadowBuffer = CreateVolatileConstantBuffer(sizeof(ShaderInterop::AreaShadowData), "AreaShadowConstants");
		m_GIVolumeBuffer = CreateVolatileConstantBuffer(sizeof(ShaderInterop::GIVolumeData), "GIVolumeConstants");
		m_ReflectionProbeBuffer = CreateVolatileConstantBuffer(sizeof(ShaderInterop::ReflectionProbeData), "ReflectionProbeConstants");
		m_DecalCopyConstants = CreateVolatileConstantBuffer(sizeof(glm::vec4), "DecalCopyConstants");
		m_SSAOConstants = CreateVolatileConstantBuffer(sizeof(SSAOConstants), "SSAOConstants");
		m_SSAOBlurConstantsH = CreateVolatileConstantBuffer(sizeof(BlurConstants), "SSAOBlurH");
		m_SSAOBlurConstantsV = CreateVolatileConstantBuffer(sizeof(BlurConstants), "SSAOBlurV");
		m_ContactShadowConstants = CreateVolatileConstantBuffer(sizeof(ContactShadowConstants), "ContactShadowConstants");
		m_TemporalConstants = CreateVolatileConstantBuffer(sizeof(TemporalConstants), "TemporalConstants");
		m_UpscaleConstants = CreateVolatileConstantBuffer(sizeof(UpscaleConstants), "UpscaleConstants");
		m_ReflectionConstants = CreateVolatileConstantBuffer(sizeof(ReflectionConstants), "ReflectionConstants");
		m_ContactShadowBlurConstantsH = CreateVolatileConstantBuffer(sizeof(BlurConstants), "ContactShadowBlurH");
		m_ContactShadowBlurConstantsV = CreateVolatileConstantBuffer(sizeof(BlurConstants), "ContactShadowBlurV");
		m_SkyConstants = CreateVolatileConstantBuffer(sizeof(SkyConstants), "SkyConstants");
		m_TonemapConstants = CreateVolatileConstantBuffer(sizeof(TonemapConstants), "TonemapConstants");
		m_FXAAConstants = CreateVolatileConstantBuffer(sizeof(FXAAConstants), "FXAAConstants");
		m_GridConstants = CreateVolatileConstantBuffer(sizeof(GridConstants), "GridConstants");
		m_OutlineConstants = CreateVolatileConstantBuffer(sizeof(OutlineConstants), "OutlineConstants");
		m_ColorFilterConstants = CreateVolatileConstantBuffer(sizeof(glm::vec4) * 3, "ColorFilterConstants");
		m_ScreenEffectConstants = CreateVolatileConstantBuffer(sizeof(ShaderInterop::ScreenEffectData), "ScreenEffectConstants");
		for (uint32_t i = 0; i < c_MaxBloomMips * 2; i++)
			m_BloomConstants.push_back(CreateVolatileConstantBuffer(sizeof(BloomConstants), "BloomConstants"));

		CreatePipelines();
		m_AppliedSettings = m_Settings;
	}

	SceneRenderer::~SceneRenderer()
	{
		// GPU work referencing our resources may still be in flight.
		Renderer::GetDevice()->waitForIdle();
	}

	nvrhi::BufferHandle SceneRenderer::CreateVolatileConstantBuffer(size_t size, const char* name)
	{
		return Renderer::GetDevice()->createBuffer(nvrhi::BufferDesc()
			.setByteSize(size)
			.setIsConstantBuffer(true)
			.setIsVolatile(true)
			.setMaxVersions(c_VolatileVersions)
			.setDebugName(name));
	}

	nvrhi::GraphicsPipelineHandle SceneRenderer::CreateFullscreenPipeline(const char* fragmentShader, const nvrhi::FramebufferInfo& framebufferInfo,
		const nvrhi::BlendState::RenderTarget& blend)
	{
		nvrhi::GraphicsPipelineDesc desc;
		desc.VS = Renderer::GetShader("Fullscreen.vert");
		desc.PS = Renderer::GetShader(fragmentShader);
		desc.primType = nvrhi::PrimitiveType::TriangleList;
		desc.bindingLayouts = { Renderer::GetPostProcessBindingLayout() };
		desc.renderState.rasterState.setCullNone().setDepthClipEnable(true);
		desc.renderState.depthStencilState.setDepthTestEnable(false).setDepthWriteEnable(false);
		desc.renderState.blendState.targets[0] = blend;
		return Renderer::GetDevice()->createGraphicsPipeline(desc, framebufferInfo);
	}

	void SceneRenderer::CreatePipelines()
	{
		m_PrepassInfo = nvrhi::FramebufferInfo();
		m_SurfaceInfo = nvrhi::FramebufferInfo();
		m_PrepassState = m_OpaqueState = m_TransparentState = m_ShadowState = nvrhi::RenderState();
		nvrhi::IDevice* device = Renderer::GetDevice();

		nvrhi::ShaderHandle meshVS = Renderer::GetShader("Mesh.vert");
		nvrhi::ShaderHandle shadowVS = Renderer::GetShader("Shadow.vert");
		nvrhi::ShaderHandle lineVS = Renderer::GetShader("Line.vert");

		const nvrhi::VertexAttributeDesc meshAttributes[] = {
			nvrhi::VertexAttributeDesc().setName("POSITION").setFormat(nvrhi::Format::RGB32_FLOAT).setOffset(offsetof(Vertex, Position)).setElementStride(sizeof(Vertex)),
			nvrhi::VertexAttributeDesc().setName("NORMAL").setFormat(nvrhi::Format::RGB32_FLOAT).setOffset(offsetof(Vertex, Normal)).setElementStride(sizeof(Vertex)),
			nvrhi::VertexAttributeDesc().setName("TANGENT").setFormat(nvrhi::Format::RGBA32_FLOAT).setOffset(offsetof(Vertex, Tangent)).setElementStride(sizeof(Vertex)),
			nvrhi::VertexAttributeDesc().setName("TEXCOORD").setFormat(nvrhi::Format::RG32_FLOAT).setOffset(offsetof(Vertex, TexCoord)).setElementStride(sizeof(Vertex)),
		};
		// Static meshes are instanced: buffer 1 is the instance stream, one transform and entity ID per copy.
		const nvrhi::VertexAttributeDesc staticAttributes[] = {
			meshAttributes[0], meshAttributes[1], meshAttributes[2], meshAttributes[3],
			nvrhi::VertexAttributeDesc().setName("MODEL").setFormat(nvrhi::Format::RGBA32_FLOAT).setArraySize(4).setBufferIndex(1)
				.setOffset(offsetof(ShaderInterop::InstanceData, Model)).setElementStride(sizeof(ShaderInterop::InstanceData)).setIsInstanced(true),
			nvrhi::VertexAttributeDesc().setName("ENTITY_ID").setFormat(nvrhi::Format::R32_UINT).setBufferIndex(1)
				.setOffset(offsetof(ShaderInterop::InstanceData, Params)).setElementStride(sizeof(ShaderInterop::InstanceData)).setIsInstanced(true),
			nvrhi::VertexAttributeDesc().setName("PREVIOUS_MODEL").setFormat(nvrhi::Format::RGBA32_FLOAT).setArraySize(4).setBufferIndex(1)
				.setOffset(offsetof(ShaderInterop::InstanceData, PreviousModel)).setElementStride(sizeof(ShaderInterop::InstanceData)).setIsInstanced(true),
		};
		m_MeshInputLayout = device->createInputLayout(staticAttributes, 7, meshVS);

		// Skinned meshes add a second stream (buffer 1) of joints and weights.
		nvrhi::ShaderHandle skinnedVS = Renderer::GetShader("MeshSkinned.vert");
		nvrhi::ShaderHandle shadowSkinnedVS = Renderer::GetShader("ShadowSkinned.vert");
		const nvrhi::VertexAttributeDesc skinnedAttributes[] = {
			meshAttributes[0], meshAttributes[1], meshAttributes[2], meshAttributes[3],
			nvrhi::VertexAttributeDesc().setName("JOINTS").setFormat(nvrhi::Format::RGBA8_UINT).setBufferIndex(1)
				.setOffset(offsetof(SkinVertex, Joints)).setElementStride(sizeof(SkinVertex)),
			nvrhi::VertexAttributeDesc().setName("WEIGHTS").setFormat(nvrhi::Format::RGBA32_FLOAT).setBufferIndex(1)
				.setOffset(offsetof(SkinVertex, Weights)).setElementStride(sizeof(SkinVertex)),
		};
		m_SkinnedMeshInputLayout = device->createInputLayout(skinnedAttributes, 6, skinnedVS);

		const nvrhi::VertexAttributeDesc lineAttributes[] = {
			nvrhi::VertexAttributeDesc().setName("POSITION").setFormat(nvrhi::Format::RGB32_FLOAT).setOffset(offsetof(LineVertex, Position)).setElementStride(sizeof(LineVertex)),
			nvrhi::VertexAttributeDesc().setName("COLOR").setFormat(nvrhi::Format::RGBA32_FLOAT).setOffset(offsetof(LineVertex, Color)).setElementStride(sizeof(LineVertex)),
		};
		m_LineInputLayout = device->createInputLayout(lineAttributes, 2, lineVS);

		nvrhi::ShaderHandle textVS = Renderer::GetShader("Text.vert");
		const nvrhi::VertexAttributeDesc textAttributes[] = {
			nvrhi::VertexAttributeDesc().setName("POSITION").setFormat(nvrhi::Format::RGB32_FLOAT).setOffset(offsetof(TextVertex, Position)).setElementStride(sizeof(TextVertex)),
			nvrhi::VertexAttributeDesc().setName("TEXCOORD").setFormat(nvrhi::Format::RG32_FLOAT).setOffset(offsetof(TextVertex, TexCoord)).setElementStride(sizeof(TextVertex)),
			nvrhi::VertexAttributeDesc().setName("COLOR").setFormat(nvrhi::Format::RGBA32_FLOAT).setOffset(offsetof(TextVertex, Color)).setElementStride(sizeof(TextVertex)),
			nvrhi::VertexAttributeDesc().setName("OUTLINE_COLOR").setFormat(nvrhi::Format::RGBA32_FLOAT).setOffset(offsetof(TextVertex, OutlineColor)).setElementStride(sizeof(TextVertex)),
			nvrhi::VertexAttributeDesc().setName("OUTLINE_WIDTH").setFormat(nvrhi::Format::R32_FLOAT).setOffset(offsetof(TextVertex, OutlineWidth)).setElementStride(sizeof(TextVertex)),
			nvrhi::VertexAttributeDesc().setName("ENTITY_ID").setFormat(nvrhi::Format::R32_UINT).setOffset(offsetof(TextVertex, EntityID)).setElementStride(sizeof(TextVertex)),
		};
		m_TextInputLayout = device->createInputLayout(textAttributes, 6, textVS);

		nvrhi::ShaderHandle spriteVS = Renderer::GetShader("Sprite.vert");
		const nvrhi::VertexAttributeDesc spriteAttributes[] = {
			nvrhi::VertexAttributeDesc().setName("POSITION").setFormat(nvrhi::Format::RGB32_FLOAT).setOffset(offsetof(SpriteVertex, Position)).setElementStride(sizeof(SpriteVertex)),
			nvrhi::VertexAttributeDesc().setName("TEXCOORD").setFormat(nvrhi::Format::RG32_FLOAT).setOffset(offsetof(SpriteVertex, TexCoord)).setElementStride(sizeof(SpriteVertex)),
			nvrhi::VertexAttributeDesc().setName("COLOR").setFormat(nvrhi::Format::RGBA32_FLOAT).setOffset(offsetof(SpriteVertex, Color)).setElementStride(sizeof(SpriteVertex)),
			nvrhi::VertexAttributeDesc().setName("ENTITY_ID").setFormat(nvrhi::Format::R32_UINT).setOffset(offsetof(SpriteVertex, EntityID)).setElementStride(sizeof(SpriteVertex)),
		};
		m_SpriteInputLayout = device->createInputLayout(spriteAttributes, 4, spriteVS);
		// A sprite shader's vertex() also reads the point in the sprite's own units.
		const nvrhi::VertexAttributeDesc spriteShaderAttributes[] = {
			spriteAttributes[0], spriteAttributes[1], spriteAttributes[2], spriteAttributes[3],
			nvrhi::VertexAttributeDesc().setName("LOCAL").setFormat(nvrhi::Format::RG32_FLOAT).setOffset(offsetof(SpriteVertex, Local)).setElementStride(sizeof(SpriteVertex)),
		};
		m_SpriteShaderInputLayout = device->createInputLayout(spriteShaderAttributes, 5, spriteVS);
		{
			// Set 1 of a sprite drawn with a custom shader: its settings, textures and their sampler.
			nvrhi::BindingLayoutDesc desc;
			desc.visibility = nvrhi::ShaderType::All;
			desc.bindingOffsets = { 0, 0, 0, 0 };
			desc.setRegisterSpaceAndDescriptorSet(1);
			desc.addItem(nvrhi::BindingLayoutItem::ConstantBuffer(CustomShaders::c_SettingsBinding));
			for (uint32_t slot = 0; slot < CustomShaders::c_MaxTextures; slot++)
				desc.addItem(nvrhi::BindingLayoutItem::Texture_SRV(CustomShaders::c_FirstTextureBinding + slot));
			desc.addItem(nvrhi::BindingLayoutItem::Sampler(CustomShaders::c_SamplerBinding));
			m_SpriteShaderLayout = device->createBindingLayout(desc);
		}

		nvrhi::ShaderHandle particleVS = Renderer::GetShader("Particle.vert");
		const nvrhi::VertexAttributeDesc particleAttributes[] = {
			nvrhi::VertexAttributeDesc().setName("POSITION").setFormat(nvrhi::Format::RGB32_FLOAT).setOffset(offsetof(ParticleVertex, Position)).setElementStride(sizeof(ParticleVertex)),
			nvrhi::VertexAttributeDesc().setName("TEXCOORD").setFormat(nvrhi::Format::RG32_FLOAT).setOffset(offsetof(ParticleVertex, TexCoord)).setElementStride(sizeof(ParticleVertex)),
			nvrhi::VertexAttributeDesc().setName("COLOR").setFormat(nvrhi::Format::RGBA32_FLOAT).setOffset(offsetof(ParticleVertex, Color)).setElementStride(sizeof(ParticleVertex)),
		};
		m_ParticleInputLayout = device->createInputLayout(particleAttributes, 3, particleVS);
		{
			// Particles drawn with a particle_draw shader: corners not yet placed (Particle.vert's BELLOWS_CUSTOM
			// inputs, in this order).
			using Vertex = CustomParticleVertex;
			const auto attribute = [](const char* name, nvrhi::Format format, size_t offset)
			{
				return nvrhi::VertexAttributeDesc().setName(name).setFormat(format).setOffset(static_cast<uint32_t>(offset)).setElementStride(sizeof(Vertex));
			};
			const nvrhi::VertexAttributeDesc customAttributes[] = {
				attribute("CENTER", nvrhi::Format::RGB32_FLOAT, offsetof(Vertex, Center)),
				attribute("CORNER", nvrhi::Format::RG32_FLOAT, offsetof(Vertex, Corner)),
				attribute("AXIS_X", nvrhi::Format::RGB32_FLOAT, offsetof(Vertex, AxisX)),
				attribute("AXIS_Y", nvrhi::Format::RGB32_FLOAT, offsetof(Vertex, AxisY)),
				attribute("SHAPE", nvrhi::Format::RGB32_FLOAT, offsetof(Vertex, Shape)),
				attribute("TEXCOORD", nvrhi::Format::RG32_FLOAT, offsetof(Vertex, TexCoord)),
				attribute("COLOR", nvrhi::Format::RGBA32_FLOAT, offsetof(Vertex, Color)),
				attribute("LIFE", nvrhi::Format::RGB32_FLOAT, offsetof(Vertex, Life)),
				attribute("INDEX", nvrhi::Format::R32_UINT, offsetof(Vertex, Index)),
				attribute("CUSTOM", nvrhi::Format::RGBA32_FLOAT, offsetof(Vertex, Custom)),
			};
			m_CustomParticleInputLayout = device->createInputLayout(customAttributes, static_cast<uint32_t>(std::size(customAttributes)), particleVS);
		}

		nvrhi::ShaderHandle uiVS = Renderer::GetShader("UI.vert");
		const nvrhi::VertexAttributeDesc uiAttributes[] = {
			nvrhi::VertexAttributeDesc().setName("POSITION").setFormat(nvrhi::Format::RG32_FLOAT).setOffset(offsetof(UIVertex, Position)).setElementStride(sizeof(UIVertex)),
			nvrhi::VertexAttributeDesc().setName("TEXCOORD").setFormat(nvrhi::Format::RG32_FLOAT).setOffset(offsetof(UIVertex, TexCoord)).setElementStride(sizeof(UIVertex)),
			nvrhi::VertexAttributeDesc().setName("COLOR").setFormat(nvrhi::Format::RGBA32_FLOAT).setOffset(offsetof(UIVertex, Color)).setElementStride(sizeof(UIVertex)),
			nvrhi::VertexAttributeDesc().setName("COLOR2").setFormat(nvrhi::Format::RGBA32_FLOAT).setOffset(offsetof(UIVertex, Color2)).setElementStride(sizeof(UIVertex)),
			nvrhi::VertexAttributeDesc().setName("SHAPE").setFormat(nvrhi::Format::RGBA32_FLOAT).setOffset(offsetof(UIVertex, Shape)).setElementStride(sizeof(UIVertex)),
			nvrhi::VertexAttributeDesc().setName("PARAMS").setFormat(nvrhi::Format::RGBA32_FLOAT).setOffset(offsetof(UIVertex, Params)).setElementStride(sizeof(UIVertex)),
			nvrhi::VertexAttributeDesc().setName("ENTITY_ID").setFormat(nvrhi::Format::R32_UINT).setOffset(offsetof(UIVertex, EntityID)).setElementStride(sizeof(UIVertex)),
		};
		m_UIInputLayout = device->createInputLayout(uiAttributes, 7, uiVS);

		// Meshes use counter-clockwise front faces (glTF convention) in Y-up clip space.
		nvrhi::RasterState cullBack;
		cullBack.setCullBack().setFrontCounterClockwise(true).setDepthClipEnable(true);
		nvrhi::RasterState cullNone;
		cullNone.setCullNone().setFrontCounterClockwise(true).setDepthClipEnable(true);

		// Shadow pass
		{
			m_ShadowState.rasterState = cullNone;
			m_ShadowState.rasterState.setDepthBias(1).setSlopeScaleDepthBias(1.75f);
			m_ShadowState.depthStencilState.setDepthTestEnable(true).setDepthWriteEnable(true).setDepthFunc(nvrhi::ComparisonFunc::Less);
			m_ShadowPipeline = CreateMeshPipeline(shadowVS, Renderer::GetShader("Shadow.frag"), false, Renderer::GetShadowBindingLayout(),
				nvrhi::FramebufferInfo().setDepthFormat(c_DepthFormat), m_ShadowState);
			m_ShadowSkinnedPipeline = CreateMeshPipeline(shadowSkinnedVS, Renderer::GetShader("Shadow.frag"), true, Renderer::GetShadowBindingLayout(),
				nvrhi::FramebufferInfo().setDepthFormat(c_DepthFormat), m_ShadowState);
		}

		// Depth/normal/ID prepass
		{
			m_PrepassInfo.addColorFormat(c_NormalFormat).addColorFormat(c_EntityIDFormat).addColorFormat(c_MotionFormat).setDepthFormat(c_DepthFormat);
			m_PrepassState.depthStencilState.setDepthTestEnable(true).setDepthWriteEnable(true).setDepthFunc(nvrhi::ComparisonFunc::Less);
			m_PrepassPipelines = CreateMeshPass(meshVS, skinnedVS, Renderer::GetShader("DepthNormal.frag"), m_PrepassInfo, m_PrepassState);
		}

		nvrhi::FramebufferInfo hdrDepthInfo;
		hdrDepthInfo.addColorFormat(c_HDRFormat).setDepthFormat(c_DepthFormat);
		// The surface passes also write what screen-space reflections need: the environment reflection
		// each surface got and how much reflected light it lets through (the see-through pass masks them).
		m_SurfaceInfo.addColorFormat(c_HDRFormat).addColorFormat(c_HDRFormat).addColorFormat(c_HDRFormat).setDepthFormat(c_DepthFormat);
		const nvrhi::FramebufferInfo& surfaceInfo = m_SurfaceInfo;

		// Opaque lighting (depth EQUAL against the prepass)
		{
			m_OpaqueState.depthStencilState.setDepthTestEnable(true).setDepthWriteEnable(false).setDepthFunc(nvrhi::ComparisonFunc::Equal);
			m_OpaquePipelines = CreateMeshPass(meshVS, skinnedVS, Renderer::GetShader("PBR.frag"), surfaceInfo, m_OpaqueState);
			nvrhi::RenderState state = m_OpaqueState;

			// Terrain chunks: static, one-sided, with the terrain's layers in set 1.
			nvrhi::ShaderHandle terrainPS = Renderer::GetShader("Terrain.frag");
			for (int mirrored = 0; mirrored < 2; mirrored++)
			{
				state.rasterState = cullBack;
				state.rasterState.setFrontCounterClockwise(!mirrored);
				nvrhi::GraphicsPipelineDesc desc;
				desc.VS = meshVS;
				desc.PS = terrainPS;
				desc.inputLayout = m_MeshInputLayout;
				desc.primType = nvrhi::PrimitiveType::TriangleList;
				desc.bindingLayouts = { Renderer::GetSceneBindingLayout(), Renderer::GetTerrainBindingLayout(), Renderer::GetMeshUVMapsBindingLayout() };
				desc.renderState = state;
				m_TerrainPipelines[mirrored] = device->createGraphicsPipeline(desc, surfaceInfo);
			}
		}

		// Transparent
		{
			nvrhi::RenderState& state = m_TransparentState;
			state.depthStencilState.setDepthTestEnable(true).setDepthWriteEnable(false).setDepthFunc(nvrhi::ComparisonFunc::LessOrEqual);
			state.blendState.targets[0].setBlendEnable(true)
				.setSrcBlend(nvrhi::BlendFactor::SrcAlpha).setDestBlend(nvrhi::BlendFactor::InvSrcAlpha)
				.setSrcBlendAlpha(nvrhi::BlendFactor::One).setDestBlendAlpha(nvrhi::BlendFactor::InvSrcAlpha);
			state.blendState.targets[1].setColorWriteMask(nvrhi::ColorMask(0));
			state.blendState.targets[2].setColorWriteMask(nvrhi::ColorMask(0));
			m_TransparentPipelines = CreateMeshPass(meshVS, skinnedVS, Renderer::GetShader("PBR.frag"), surfaceInfo, state);
		}

		nvrhi::BlendState::RenderTarget alphaBlend;
		alphaBlend.setBlendEnable(true)
			.setSrcBlend(nvrhi::BlendFactor::SrcAlpha).setDestBlend(nvrhi::BlendFactor::InvSrcAlpha)
			.setSrcBlendAlpha(nvrhi::BlendFactor::One).setDestBlendAlpha(nvrhi::BlendFactor::InvSrcAlpha);
		nvrhi::BlendState::RenderTarget additive;
		additive.setBlendEnable(true)
			.setSrcBlend(nvrhi::BlendFactor::One).setDestBlend(nvrhi::BlendFactor::One)
			.setSrcBlendAlpha(nvrhi::BlendFactor::One).setDestBlendAlpha(nvrhi::BlendFactor::One);

		m_SkyboxPipeline = CreateFullscreenPipeline("Skybox.frag", nvrhi::FramebufferInfo().addColorFormat(c_HDRFormat));
		m_SSAOPipeline = CreateFullscreenPipeline("SSAO.frag", nvrhi::FramebufferInfo().addColorFormat(c_SSAOFormat));
		m_SSAOBlurPipeline = CreateFullscreenPipeline("SSAOBlur.frag", nvrhi::FramebufferInfo().addColorFormat(c_SSAOFormat));
		m_ContactShadowPipeline = CreateFullscreenPipeline("ContactShadows.frag", nvrhi::FramebufferInfo().addColorFormat(c_SSAOFormat));
		m_TemporalPipeline = CreateFullscreenPipeline("TAA.frag", nvrhi::FramebufferInfo().addColorFormat(c_HDRFormat));
		m_UpscalePipeline = CreateFullscreenPipeline("Upscale.frag", nvrhi::FramebufferInfo().addColorFormat(c_HDRFormat));
		{
			// The scene's depth and entity IDs copied up to the view's size: every pixel written, depth too.
			nvrhi::GraphicsPipelineDesc desc;
			desc.VS = Renderer::GetShader("Fullscreen.vert");
			desc.PS = Renderer::GetShader("DisplayCopy.frag");
			desc.primType = nvrhi::PrimitiveType::TriangleList;
			desc.bindingLayouts = { Renderer::GetPostProcessBindingLayout() };
			desc.renderState.rasterState.setCullNone().setDepthClipEnable(true);
			desc.renderState.depthStencilState.setDepthTestEnable(true).setDepthWriteEnable(true).setDepthFunc(nvrhi::ComparisonFunc::Always);
			m_DisplayCopyPipeline = device->createGraphicsPipeline(desc,
				nvrhi::FramebufferInfo().addColorFormat(c_EntityIDFormat).setDepthFormat(c_DepthFormat));
		}
		m_ReflectionPipeline = CreateFullscreenPipeline("SSR.frag", nvrhi::FramebufferInfo().addColorFormat(c_HDRFormat));
		nvrhi::BlendState::RenderTarget addReflections;
		addReflections.setBlendEnable(true).setSrcBlend(nvrhi::BlendFactor::One).setDestBlend(nvrhi::BlendFactor::One)
			.setSrcBlendAlpha(nvrhi::BlendFactor::Zero).setDestBlendAlpha(nvrhi::BlendFactor::One);
		m_ReflectionCompositePipeline = CreateFullscreenPipeline("SSRComposite.frag", nvrhi::FramebufferInfo().addColorFormat(c_HDRFormat), addReflections);
		m_BloomDownsamplePipeline = CreateFullscreenPipeline("BloomDownsample.frag", nvrhi::FramebufferInfo().addColorFormat(c_HDRFormat));
		m_BloomUpsamplePipeline = CreateFullscreenPipeline("BloomUpsample.frag", nvrhi::FramebufferInfo().addColorFormat(c_HDRFormat), additive);
		m_TonemapPipeline = CreateFullscreenPipeline("Tonemap.frag", nvrhi::FramebufferInfo().addColorFormat(c_LDRFormat));
		m_DecalCopyPipeline = CreateFullscreenPipeline("DecalCopy.frag", nvrhi::FramebufferInfo().addColorFormat(c_DecalAtlasFormat));
		m_FXAAPipeline = CreateFullscreenPipeline("FXAA.frag", nvrhi::FramebufferInfo().addColorFormat(c_LDRFormat));
		m_OutlinePipeline = CreateFullscreenPipeline("Outline.frag", nvrhi::FramebufferInfo().addColorFormat(c_LDRFormat), alphaBlend);
		m_ColorFilterPipeline = CreateFullscreenPipeline("ColorBlindFilter.frag", nvrhi::FramebufferInfo().addColorFormat(c_LDRFormat));

		// Grid: fullscreen, writes depth so scene geometry occludes it
		{
			nvrhi::GraphicsPipelineDesc desc;
			desc.VS = Renderer::GetShader("Fullscreen.vert");
			desc.PS = Renderer::GetShader("Grid.frag");
			desc.bindingLayouts = { Renderer::GetPostProcessBindingLayout() };
			desc.renderState.rasterState.setCullNone().setDepthClipEnable(true);
			desc.renderState.depthStencilState.setDepthTestEnable(true).setDepthWriteEnable(true).setDepthFunc(nvrhi::ComparisonFunc::LessOrEqual);
			desc.renderState.blendState.targets[0] = alphaBlend;
			m_GridPipeline = device->createGraphicsPipeline(desc, nvrhi::FramebufferInfo().addColorFormat(c_LDRFormat).setDepthFormat(c_DepthFormat));
		}

		// Lines
		{
			nvrhi::GraphicsPipelineDesc desc;
			desc.VS = lineVS;
			desc.PS = Renderer::GetShader("Line.frag");
			desc.inputLayout = m_LineInputLayout;
			desc.primType = nvrhi::PrimitiveType::LineList;
			desc.bindingLayouts = { Renderer::GetLineBindingLayout() };
			desc.renderState.rasterState.setCullNone().setDepthClipEnable(true);
			desc.renderState.depthStencilState.setDepthTestEnable(true).setDepthWriteEnable(false).setDepthFunc(nvrhi::ComparisonFunc::LessOrEqual);
			desc.renderState.blendState.targets[0] = alphaBlend;
			m_LinePipeline = device->createGraphicsPipeline(desc, nvrhi::FramebufferInfo().addColorFormat(c_LDRFormat).setDepthFormat(c_DepthFormat));
		}

		nvrhi::BindingSetDesc shadowSetDesc;
		shadowSetDesc.addItem(nvrhi::BindingSetItem::PushConstants(c_PushConstantSlot, sizeof(ShaderInterop::ShadowData)));
		m_ShadowSet = device->createBindingSet(shadowSetDesc, Renderer::GetShadowBindingLayout());

		// Text: blended over the final image, and opaque glyph pixels into the entity ID image. Neither
		// writes depth, so blocks of text are drawn from far to near.
		{
			nvrhi::GraphicsPipelineDesc desc;
			desc.VS = textVS;
			desc.PS = Renderer::GetShader("Text.frag");
			desc.inputLayout = m_TextInputLayout;
			desc.bindingLayouts = { Renderer::GetTextBindingLayout() };
			desc.renderState.rasterState.setCullNone().setDepthClipEnable(true);
			desc.renderState.depthStencilState.setDepthTestEnable(true).setDepthWriteEnable(false).setDepthFunc(nvrhi::ComparisonFunc::LessOrEqual);
			desc.renderState.blendState.targets[0] = alphaBlend;
			m_TextPipeline = device->createGraphicsPipeline(desc, nvrhi::FramebufferInfo().addColorFormat(c_LDRFormat).setDepthFormat(c_DepthFormat));

			desc.PS = Renderer::GetShader("TextID.frag");
			desc.renderState.blendState.targets[0] = nvrhi::BlendState::RenderTarget();
			m_TextIDPipeline = device->createGraphicsPipeline(desc, nvrhi::FramebufferInfo().addColorFormat(c_EntityIDFormat).setDepthFormat(c_DepthFormat));
		}

		// Sprites: like text, blended over the final image and into the entity ID image, tested against
		// the scene's depth without writing it, so they're drawn in their sorted order.
		{
			nvrhi::GraphicsPipelineDesc desc;
			desc.VS = spriteVS;
			desc.PS = Renderer::GetShader("Sprite.frag");
			desc.inputLayout = m_SpriteInputLayout;
			desc.bindingLayouts = { Renderer::GetTextBindingLayout() };
			desc.renderState.rasterState.setCullNone().setDepthClipEnable(true);
			desc.renderState.depthStencilState.setDepthTestEnable(true).setDepthWriteEnable(false).setDepthFunc(nvrhi::ComparisonFunc::LessOrEqual);
			desc.renderState.blendState.targets[0] = alphaBlend;
			m_SpritePipeline = device->createGraphicsPipeline(desc, nvrhi::FramebufferInfo().addColorFormat(c_LDRFormat).setDepthFormat(c_DepthFormat));
			m_SpriteState = desc.renderState;

			desc.PS = Renderer::GetShader("SpriteID.frag");
			desc.renderState.blendState.targets[0] = nvrhi::BlendState::RenderTarget();
			m_SpriteIDPipeline = device->createGraphicsPipeline(desc, nvrhi::FramebufferInfo().addColorFormat(c_EntityIDFormat).setDepthFormat(c_DepthFormat));

			// Then the sprites' depth where they're at least half covered (the ID shader's cut), so what's
			// drawn after them (world text, the editor's grid and lines) is hidden behind them.
			desc.renderState.depthStencilState.setDepthWriteEnable(true);
			desc.renderState.blendState.targets[0] = nvrhi::BlendState::RenderTarget().setColorWriteMask(nvrhi::ColorMask(0));
			m_SpriteDepthPipeline = device->createGraphicsPipeline(desc, nvrhi::FramebufferInfo().addColorFormat(c_EntityIDFormat).setDepthFormat(c_DepthFormat));
		}

		// Particles: into the HDR image over the transparent pass, tested against the scene's depth
		// without writing it. The shader writes premultiplied color, so additive adds it and alpha
		// covers by its alpha; either way the image's alpha is left alone.
		{
			nvrhi::GraphicsPipelineDesc desc;
			desc.VS = particleVS;
			desc.PS = Renderer::GetShader("Particle.frag");
			desc.inputLayout = m_ParticleInputLayout;
			desc.bindingLayouts = { Renderer::GetTextBindingLayout(), Renderer::GetFrameBindingLayout() };
			desc.renderState.rasterState.setCullNone().setDepthClipEnable(true);
			desc.renderState.depthStencilState.setDepthTestEnable(true).setDepthWriteEnable(false).setDepthFunc(nvrhi::ComparisonFunc::LessOrEqual);
			nvrhi::BlendState::RenderTarget particleAdditive;
			particleAdditive.setBlendEnable(true)
				.setSrcBlend(nvrhi::BlendFactor::One).setDestBlend(nvrhi::BlendFactor::One)
				.setSrcBlendAlpha(nvrhi::BlendFactor::Zero).setDestBlendAlpha(nvrhi::BlendFactor::One);
			desc.renderState.blendState.targets[0] = particleAdditive;
			m_ParticleAdditivePipeline = device->createGraphicsPipeline(desc, hdrDepthInfo);

			nvrhi::BlendState::RenderTarget particleAlpha;
			particleAlpha.setBlendEnable(true)
				.setSrcBlend(nvrhi::BlendFactor::One).setDestBlend(nvrhi::BlendFactor::InvSrcAlpha)
				.setSrcBlendAlpha(nvrhi::BlendFactor::Zero).setDestBlendAlpha(nvrhi::BlendFactor::One);
			desc.renderState.blendState.targets[0] = particleAlpha;
			m_ParticleAlphaPipeline = device->createGraphicsPipeline(desc, hdrDepthInfo);

			// Distortion lays the bent copy of the scene over the scene by the surface's coverage.
			desc.PS = Renderer::GetShader("ParticleDistort.frag");
			m_ParticleDistortPipeline = device->createGraphicsPipeline(desc, hdrDepthInfo);
		}
		{
			// GPU particles: the same blending, their quads built from the emitter's storage.
			nvrhi::GraphicsPipelineDesc desc;
			desc.VS = Renderer::GetShader("GpuParticle.vert");
			desc.PS = Renderer::GetShader("Particle.frag");
			desc.bindingLayouts = { Renderer::GetGpuParticleDrawLayout(), Renderer::GetFrameBindingLayout() };
			desc.renderState.rasterState.setCullNone().setDepthClipEnable(true);
			desc.renderState.depthStencilState.setDepthTestEnable(true).setDepthWriteEnable(false).setDepthFunc(nvrhi::ComparisonFunc::LessOrEqual);
			nvrhi::BlendState::RenderTarget adding;
			adding.setBlendEnable(true)
				.setSrcBlend(nvrhi::BlendFactor::One).setDestBlend(nvrhi::BlendFactor::One)
				.setSrcBlendAlpha(nvrhi::BlendFactor::Zero).setDestBlendAlpha(nvrhi::BlendFactor::One);
			desc.renderState.blendState.targets[0] = adding;
			m_GpuParticleAdditivePipeline = device->createGraphicsPipeline(desc, hdrDepthInfo);
			nvrhi::BlendState::RenderTarget covering;
			covering.setBlendEnable(true)
				.setSrcBlend(nvrhi::BlendFactor::One).setDestBlend(nvrhi::BlendFactor::InvSrcAlpha)
				.setSrcBlendAlpha(nvrhi::BlendFactor::Zero).setDestBlendAlpha(nvrhi::BlendFactor::One);
			desc.renderState.blendState.targets[0] = covering;
			m_GpuParticleAlphaPipeline = device->createGraphicsPipeline(desc, hdrDepthInfo);
		}

		// Screen UI: on top of everything, so no depth at all.
		{
			nvrhi::GraphicsPipelineDesc desc;
			desc.VS = uiVS;
			desc.PS = Renderer::GetShader("UI.frag");
			desc.inputLayout = m_UIInputLayout;
			desc.bindingLayouts = { Renderer::GetTextBindingLayout() };
			desc.renderState.rasterState.setCullNone().setScissorEnable(true);
			desc.renderState.depthStencilState.setDepthTestEnable(false).setDepthWriteEnable(false);
			desc.renderState.blendState.targets[0] = alphaBlend;
			m_UIPipeline = device->createGraphicsPipeline(desc, nvrhi::FramebufferInfo().addColorFormat(c_LDRFormat));

			desc.PS = Renderer::GetShader("UIID.frag");
			desc.renderState.blendState.targets[0] = nvrhi::BlendState::RenderTarget();
			m_UIIDPipeline = device->createGraphicsPipeline(desc, nvrhi::FramebufferInfo().addColorFormat(c_EntityIDFormat));
		}

		nvrhi::BindingSetDesc lineSetDesc;
		lineSetDesc.addItem(nvrhi::BindingSetItem::PushConstants(c_PushConstantSlot, sizeof(glm::mat4)));
		m_LineSet = device->createBindingSet(lineSetDesc, Renderer::GetLineBindingLayout());

		BW_CORE_VERIFY(m_ShadowPipeline && m_ShadowSkinnedPipeline && m_SkyboxPipeline
			&& m_PrepassPipelines.IsComplete() && m_OpaquePipelines.IsComplete() && m_TransparentPipelines.IsComplete() && m_TerrainPipelines[0] && m_TerrainPipelines[1]
			&& m_SSAOPipeline && m_SSAOBlurPipeline && m_ContactShadowPipeline && m_TemporalPipeline && m_UpscalePipeline && m_DisplayCopyPipeline && m_ReflectionPipeline && m_ReflectionCompositePipeline && m_BloomDownsamplePipeline && m_BloomUpsamplePipeline
			&& m_TonemapPipeline && m_FXAAPipeline && m_GridPipeline && m_LinePipeline && m_OutlinePipeline && m_ColorFilterPipeline
			&& m_TextPipeline && m_TextIDPipeline && m_SpritePipeline && m_SpriteIDPipeline && m_SpriteDepthPipeline && m_UIPipeline && m_UIIDPipeline && m_ParticleAdditivePipeline && m_ParticleAlphaPipeline && m_ParticleDistortPipeline && m_GpuParticleAdditivePipeline && m_GpuParticleAlphaPipeline
			&& m_DecalCopyPipeline,
			"SceneRenderer: failed to create one or more pipelines");
	}

	void SceneRenderer::CreateRenderTargets()
	{
		nvrhi::IDevice* device = Renderer::GetDevice();
		// The scene's own targets are at the render size; the history, bloom and the finished picture at
		// the view's size.
		const float scale = std::isfinite(m_Settings.RenderScale) ? std::clamp(m_Settings.RenderScale, 0.5f, 1.0f) : 1.0f;
		m_RenderWidth = std::clamp(static_cast<uint32_t>(std::lround(static_cast<float>(m_ViewportWidth) * scale)), 1u, m_ViewportWidth);
		m_RenderHeight = std::clamp(static_cast<uint32_t>(std::lround(static_cast<float>(m_ViewportHeight) * scale)), 1u, m_ViewportHeight);
		m_Upscaling = m_RenderWidth < m_ViewportWidth || m_RenderHeight < m_ViewportHeight;
		const uint32_t width = m_RenderWidth;
		const uint32_t height = m_RenderHeight;
		const uint32_t displayWidth = m_ViewportWidth;
		const uint32_t displayHeight = m_ViewportHeight;

		auto createTarget = [&](nvrhi::Format format, uint32_t w, uint32_t h, const char* name, nvrhi::Color clear)
		{
			nvrhi::TextureDesc desc;
			desc.width = std::max(w, 1u);
			desc.height = std::max(h, 1u);
			desc.format = format;
			desc.isRenderTarget = true;
			desc.isShaderResource = true;
			desc.debugName = name;
			desc.setClearValue(clear);
			desc.initialState = format == c_DepthFormat ? nvrhi::ResourceStates::DepthWrite : nvrhi::ResourceStates::ShaderResource;
			desc.keepInitialState = true;
			return device->createTexture(desc);
		};

		m_DepthTexture = createTarget(c_DepthFormat, width, height, "SceneDepth", nvrhi::Color(1.0f));
		m_NormalTexture = createTarget(c_NormalFormat, width, height, "SceneNormals", nvrhi::Color(0.0f));
		m_EntityIDTexture = createTarget(c_EntityIDFormat, width, height, "SceneEntityIDs", nvrhi::Color(0.0f));
		m_HDRTexture = createTarget(c_HDRFormat, width, height, "SceneHDR", nvrhi::Color(0.0f));
		m_MotionTexture = createTarget(c_MotionFormat, width, height, "SceneMotion", nvrhi::Color(c_NoMotion));
		m_EnvironmentReflectionTexture = createTarget(c_HDRFormat, width, height, "EnvironmentReflection", nvrhi::Color(0.0f, 0.0f, 0.0f, 1.0f));
		m_ReflectionWeightTexture = createTarget(c_HDRFormat, width, height, "ReflectionWeight", nvrhi::Color(0.0f));
		m_ReflectionTexture = createTarget(c_HDRFormat, width, height, "ScreenSpaceReflections", nvrhi::Color(0.0f));
		m_ReflectionFramebuffer = device->createFramebuffer(nvrhi::FramebufferDesc().addColorAttachment(m_ReflectionTexture));
		for (int i = 0; i < 2; i++)
		{
			m_TemporalHistory[i] = createTarget(c_HDRFormat, displayWidth, displayHeight, i == 0 ? "TemporalHistory0" : "TemporalHistory1", nvrhi::Color(0.0f));
			m_TemporalFramebuffers[i] = device->createFramebuffer(nvrhi::FramebufferDesc().addColorAttachment(m_TemporalHistory[i]));
		}
		m_TemporalHistoryValid = false;
		m_SceneCopyTexture = createTarget(c_HDRFormat, width, height, "SceneCopy", nvrhi::Color(0.0f));
		{
			nvrhi::BindingSetDesc copyDesc;
			copyDesc.addItem(nvrhi::BindingSetItem::Texture_SRV(0, m_SceneCopyTexture));
			copyDesc.addItem(nvrhi::BindingSetItem::Sampler(1, Renderer::GetLinearClampSampler()));
			copyDesc.addItem(nvrhi::BindingSetItem::PushConstants(c_PushConstantSlot, sizeof(ShaderInterop::TextData)));
			m_SceneCopySet = device->createBindingSet(copyDesc, Renderer::GetTextBindingLayout());
		}
		m_LDRTexture = createTarget(c_LDRFormat, displayWidth, displayHeight, "SceneLDR", nvrhi::Color(0.0f));
		m_FinalTexture = createTarget(c_LDRFormat, displayWidth, displayHeight, "SceneFinal", nvrhi::Color(0.0f));
		if (m_Upscaling)
		{
			m_DisplayHDRTexture = createTarget(c_HDRFormat, displayWidth, displayHeight, "DisplayHDR", nvrhi::Color(0.0f));
			m_DisplayDepthTexture = createTarget(c_DepthFormat, displayWidth, displayHeight, "DisplayDepth", nvrhi::Color(1.0f));
			m_DisplayEntityIDTexture = createTarget(c_EntityIDFormat, displayWidth, displayHeight, "DisplayEntityIDs", nvrhi::Color(0.0f));
		}
		else
		{
			m_DisplayHDRTexture = m_HDRTexture;
			m_DisplayDepthTexture = m_DepthTexture;
			m_DisplayEntityIDTexture = m_EntityIDTexture;
		}

		const uint32_t ssaoDivisor = m_Settings.SSAOHalfResolution ? 2 : 1;
		m_SSAOWidth = std::max(width / ssaoDivisor, 1u);
		m_SSAOHeight = std::max(height / ssaoDivisor, 1u);
		m_SSAOTexture = createTarget(c_SSAOFormat, m_SSAOWidth, m_SSAOHeight, "SSAO", nvrhi::Color(1.0f));
		m_SSAOBlurTexture = createTarget(c_SSAOFormat, m_SSAOWidth, m_SSAOHeight, "SSAOBlur", nvrhi::Color(1.0f));
		m_ContactShadowTexture = createTarget(c_SSAOFormat, width, height, "ContactShadows", nvrhi::Color(1.0f));
		m_ContactShadowBlurTexture = createTarget(c_SSAOFormat, width, height, "ContactShadowsBlur", nvrhi::Color(1.0f));

		m_BloomMips.clear();
		m_BloomFramebuffers.clear();
		uint32_t bloomWidth = std::max(displayWidth / 2, 1u);
		uint32_t bloomHeight = std::max(displayHeight / 2, 1u);
		for (uint32_t i = 0; i < c_MaxBloomMips && bloomWidth >= 4 && bloomHeight >= 4; i++)
		{
			nvrhi::TextureHandle mip = createTarget(c_HDRFormat, bloomWidth, bloomHeight, "BloomMip", nvrhi::Color(0.0f));
			m_BloomMips.push_back(mip);
			m_BloomFramebuffers.push_back(device->createFramebuffer(nvrhi::FramebufferDesc().addColorAttachment(mip)));
			bloomWidth /= 2;
			bloomHeight /= 2;
		}
		if (m_BloomMips.empty())
		{
			nvrhi::TextureHandle mip = createTarget(c_HDRFormat, 1, 1, "BloomMip", nvrhi::Color(0.0f));
			m_BloomMips.push_back(mip);
			m_BloomFramebuffers.push_back(device->createFramebuffer(nvrhi::FramebufferDesc().addColorAttachment(mip)));
		}

		m_PrepassFramebuffer = device->createFramebuffer(nvrhi::FramebufferDesc()
			.addColorAttachment(m_NormalTexture).addColorAttachment(m_EntityIDTexture).addColorAttachment(m_MotionTexture).setDepthAttachment(m_DepthTexture));
		m_HDRDepthFramebuffer = device->createFramebuffer(nvrhi::FramebufferDesc()
			.addColorAttachment(m_HDRTexture)
			.setDepthAttachment(nvrhi::FramebufferAttachment().setTexture(m_DepthTexture).setReadOnly(true)));
		m_HDRFramebuffer = device->createFramebuffer(nvrhi::FramebufferDesc().addColorAttachment(m_HDRTexture));
		m_SurfaceFramebuffer = device->createFramebuffer(nvrhi::FramebufferDesc()
			.addColorAttachment(m_HDRTexture).addColorAttachment(m_EnvironmentReflectionTexture).addColorAttachment(m_ReflectionWeightTexture)
			.setDepthAttachment(nvrhi::FramebufferAttachment().setTexture(m_DepthTexture).setReadOnly(true)));
		m_SSAOFramebuffer = device->createFramebuffer(nvrhi::FramebufferDesc().addColorAttachment(m_SSAOTexture));
		m_SSAOBlurFramebuffer = device->createFramebuffer(nvrhi::FramebufferDesc().addColorAttachment(m_SSAOBlurTexture));
		m_ContactShadowFramebuffer = device->createFramebuffer(nvrhi::FramebufferDesc().addColorAttachment(m_ContactShadowTexture));
		m_ContactShadowBlurFramebuffer = device->createFramebuffer(nvrhi::FramebufferDesc().addColorAttachment(m_ContactShadowBlurTexture));
		m_LDRFramebuffer = device->createFramebuffer(nvrhi::FramebufferDesc().addColorAttachment(m_LDRTexture));
		m_FinalFramebuffer = device->createFramebuffer(nvrhi::FramebufferDesc().addColorAttachment(m_FinalTexture));
		m_FinalDepthFramebuffer = device->createFramebuffer(nvrhi::FramebufferDesc().addColorAttachment(m_FinalTexture).setDepthAttachment(m_DisplayDepthTexture));
		// Made again at the new size the next time a frame keeps one.
		m_SDRTexture = nullptr;
		m_SDRFramebuffer = nullptr;
		m_SDRDepthFramebuffer = nullptr;
		m_DrawSDRCopy = false;
		m_EntityIDDepthFramebuffer = device->createFramebuffer(nvrhi::FramebufferDesc().addColorAttachment(m_DisplayEntityIDTexture).setDepthAttachment(m_DisplayDepthTexture));
		m_EntityIDFramebuffer = device->createFramebuffer(nvrhi::FramebufferDesc().addColorAttachment(m_DisplayEntityIDTexture));
		m_DisplayHDRFramebuffer = device->createFramebuffer(nvrhi::FramebufferDesc().addColorAttachment(m_DisplayHDRTexture));
		m_DisplayCopyFramebuffer = m_Upscaling
			? device->createFramebuffer(nvrhi::FramebufferDesc().addColorAttachment(m_DisplayEntityIDTexture).setDepthAttachment(m_DisplayDepthTexture))
			: nullptr;
	}

	void SceneRenderer::CreateShadowMap()
	{
		nvrhi::IDevice* device = Renderer::GetDevice();
		const uint32_t size = std::clamp(m_Settings.ShadowMapSize, 256u, 8192u);
		const uint32_t cascades = std::clamp(m_Settings.CascadeCount, 1u, ShaderInterop::MaxCascades);

		nvrhi::TextureDesc desc;
		desc.width = size;
		desc.height = size;
		desc.arraySize = ShaderInterop::MaxCascades;
		desc.dimension = nvrhi::TextureDimension::Texture2DArray;
		desc.format = c_DepthFormat;
		desc.isRenderTarget = true;
		desc.isShaderResource = true;
		desc.debugName = "ShadowCascades";
		desc.setClearValue(nvrhi::Color(1.0f));
		desc.initialState = nvrhi::ResourceStates::ShaderResource;
		desc.keepInitialState = true;
		m_ShadowMap = device->createTexture(desc);

		m_ShadowFramebuffers.clear();
		for (uint32_t i = 0; i < cascades; i++)
		{
			m_ShadowFramebuffers.push_back(device->createFramebuffer(nvrhi::FramebufferDesc()
				.setDepthAttachment(nvrhi::FramebufferAttachment().setTexture(m_ShadowMap).setArraySlice(i))));
		}
	}

	void SceneRenderer::CreateAreaShadowMap()
	{
		nvrhi::IDevice* device = Renderer::GetDevice();
		const uint32_t size = std::clamp(m_Settings.AreaShadowMapSize, 128u, 2048u);
		constexpr uint32_t layers = ShaderInterop::MaxShadowedAreaLights * 6;

		nvrhi::TextureDesc desc;
		desc.width = size;
		desc.height = size;
		desc.arraySize = layers;
		desc.dimension = nvrhi::TextureDimension::Texture2DArray;
		desc.format = c_DepthFormat;
		desc.isRenderTarget = true;
		desc.isShaderResource = true;
		desc.debugName = "AreaLightShadows";
		desc.setClearValue(nvrhi::Color(1.0f));
		desc.initialState = nvrhi::ResourceStates::ShaderResource;
		desc.keepInitialState = true;
		m_AreaShadowMap = device->createTexture(desc);

		m_AreaShadowFramebuffers.clear();
		for (uint32_t i = 0; i < layers; i++)
		{
			m_AreaShadowFramebuffers.push_back(device->createFramebuffer(nvrhi::FramebufferDesc()
				.setDepthAttachment(nvrhi::FramebufferAttachment().setTexture(m_AreaShadowMap).setArraySlice(i))));
		}
	}

	nvrhi::BindingSetHandle SceneRenderer::CreatePostProcessSet(nvrhi::IBuffer* constants, std::initializer_list<nvrhi::ITexture*> textures,
		nvrhi::TextureDimension firstDimension)
	{
		nvrhi::ITexture* white = Renderer::GetWhiteTexture()->GetHandle();

		nvrhi::BindingSetDesc desc;
		desc.addItem(nvrhi::BindingSetItem::ConstantBuffer(0, constants));
		uint32_t slot = 1;
		for (nvrhi::ITexture* texture : textures)
		{
			const nvrhi::TextureDimension dimension = slot == 1 ? firstDimension : nvrhi::TextureDimension::Texture2D;
			desc.addItem(nvrhi::BindingSetItem::Texture_SRV(slot, texture ? texture : white, nvrhi::Format::UNKNOWN,
				nvrhi::AllSubresources, texture ? dimension : nvrhi::TextureDimension::Texture2D));
			slot++;
		}
		for (; slot <= 4; slot++)
			desc.addItem(nvrhi::BindingSetItem::Texture_SRV(slot, white));
		desc.addItem(nvrhi::BindingSetItem::Sampler(5, Renderer::GetLinearClampSampler()));
		desc.addItem(nvrhi::BindingSetItem::Sampler(6, Renderer::GetPointClampSampler()));
		return Renderer::GetDevice()->createBindingSet(desc, Renderer::GetPostProcessBindingLayout());
	}

	void SceneRenderer::CreateBindingSets()
	{
		nvrhi::IDevice* device = Renderer::GetDevice();

		nvrhi::ITexture* irradiance = Renderer::GetBlackCubeTexture();
		nvrhi::ITexture* prefiltered = Renderer::GetBlackCubeTexture();
		nvrhi::ITexture* radiance = Renderer::GetBlackCubeTexture();
		if (m_BoundEnvironment)
		{
			irradiance = m_BoundEnvironment->GetIrradianceMap()->GetHandle();
			prefiltered = m_BoundEnvironment->GetPrefilteredMap()->GetHandle();
			radiance = m_BoundEnvironment->GetRadianceMap()->GetHandle();
		}

		nvrhi::BindingSetDesc sceneDesc;
		sceneDesc.addItem(nvrhi::BindingSetItem::ConstantBuffer(0, m_FrameBuffer));
		sceneDesc.addItem(nvrhi::BindingSetItem::ConstantBuffer(1, m_LightBuffer));
		sceneDesc.addItem(nvrhi::BindingSetItem::Texture_SRV(2, m_ShadowMap, nvrhi::Format::UNKNOWN, nvrhi::AllSubresources, nvrhi::TextureDimension::Texture2DArray));
		sceneDesc.addItem(nvrhi::BindingSetItem::Texture_SRV(3, m_SSAOTexture));
		sceneDesc.addItem(nvrhi::BindingSetItem::Texture_SRV(4, irradiance, nvrhi::Format::UNKNOWN, nvrhi::AllSubresources, nvrhi::TextureDimension::TextureCube));
		sceneDesc.addItem(nvrhi::BindingSetItem::Texture_SRV(5, prefiltered, nvrhi::Format::UNKNOWN, nvrhi::AllSubresources, nvrhi::TextureDimension::TextureCube));
		sceneDesc.addItem(nvrhi::BindingSetItem::Texture_SRV(6, Renderer::GetBRDFLut()));
		sceneDesc.addItem(nvrhi::BindingSetItem::Sampler(7, Renderer::GetLinearClampSampler()));
		sceneDesc.addItem(nvrhi::BindingSetItem::Sampler(8, Renderer::GetShadowCompareSampler()));
		sceneDesc.addItem(nvrhi::BindingSetItem::Sampler(9, Renderer::GetPointClampSampler()));
		sceneDesc.addItem(nvrhi::BindingSetItem::ConstantBuffer(10, m_DecalBuffer));
		sceneDesc.addItem(nvrhi::BindingSetItem::Texture_SRV(11, m_DecalAtlas ? m_DecalAtlas.Get() : Renderer::GetBlackTextureArray(),
			nvrhi::Format::UNKNOWN, nvrhi::AllSubresources, nvrhi::TextureDimension::Texture2DArray));
		sceneDesc.addItem(nvrhi::BindingSetItem::Texture_SRV(12, m_ContactShadowTexture));
		sceneDesc.addItem(nvrhi::BindingSetItem::Texture_SRV(13, Renderer::GetLTCMatrixTable()));
		sceneDesc.addItem(nvrhi::BindingSetItem::Texture_SRV(14, Renderer::GetLTCAmplitudeTable()));
		sceneDesc.addItem(nvrhi::BindingSetItem::Texture_SRV(15, m_AreaShadowMap ? m_AreaShadowMap.Get() : Renderer::GetBlackTextureArray(),
			nvrhi::Format::UNKNOWN, nvrhi::AllSubresources, nvrhi::TextureDimension::Texture2DArray));
		sceneDesc.addItem(nvrhi::BindingSetItem::ConstantBuffer(16, m_AreaShadowBuffer));
		for (uint32_t i = 0; i < 4; i++)
			sceneDesc.addItem(nvrhi::BindingSetItem::Texture_SRV(17 + i, m_GIProbeTextures[i] ? m_GIProbeTextures[i].Get() : Renderer::GetBlackTexture3D(),
				nvrhi::Format::UNKNOWN, nvrhi::AllSubresources, nvrhi::TextureDimension::Texture3D));
		sceneDesc.addItem(nvrhi::BindingSetItem::ConstantBuffer(21, m_GIVolumeBuffer));
		sceneDesc.addItem(nvrhi::BindingSetItem::Texture_SRV(22, m_ReflectionCubes ? m_ReflectionCubes.Get() : Renderer::GetBlackCubeArray(),
			nvrhi::Format::UNKNOWN, nvrhi::AllSubresources, nvrhi::TextureDimension::TextureCubeArray));
		sceneDesc.addItem(nvrhi::BindingSetItem::ConstantBuffer(23, m_ReflectionProbeBuffer));
		sceneDesc.addItem(nvrhi::BindingSetItem::PushConstants(c_PushConstantSlot, sizeof(ShaderInterop::ObjectData)));
		m_SceneSet = device->createBindingSet(sceneDesc, Renderer::GetSceneBindingLayout());

		m_SSAOSet = CreatePostProcessSet(m_SSAOConstants, { m_DepthTexture, m_NormalTexture });
		m_SSAOBlurSetH = CreatePostProcessSet(m_SSAOBlurConstantsH, { m_SSAOTexture, m_DepthTexture });
		m_SSAOBlurSetV = CreatePostProcessSet(m_SSAOBlurConstantsV, { m_SSAOBlurTexture, m_DepthTexture });
		m_ContactShadowSet = CreatePostProcessSet(m_ContactShadowConstants, { m_DepthTexture, m_NormalTexture });
		m_ReflectionSet = CreatePostProcessSet(m_ReflectionConstants, { m_HDRTexture, m_DepthTexture, m_NormalTexture, m_EnvironmentReflectionTexture });
		m_ReflectionCompositeSet = CreatePostProcessSet(m_ReflectionConstants, { m_ReflectionTexture, m_EnvironmentReflectionTexture, m_ReflectionWeightTexture });
		for (int i = 0; i < 2; i++)
			m_TemporalSets[i] = CreatePostProcessSet(m_TemporalConstants, { m_HDRTexture, m_TemporalHistory[1 - i], m_MotionTexture, m_DepthTexture });
		m_ContactShadowBlurSetH = CreatePostProcessSet(m_ContactShadowBlurConstantsH, { m_ContactShadowTexture, m_DepthTexture });
		m_ContactShadowBlurSetV = CreatePostProcessSet(m_ContactShadowBlurConstantsV, { m_ContactShadowBlurTexture, m_DepthTexture });
		m_SkySet = CreatePostProcessSet(m_SkyConstants, { radiance, m_DepthTexture }, nvrhi::TextureDimension::TextureCube);

		m_BloomDownsampleSets.clear();
		m_BloomUpsampleSets.clear();
		for (size_t i = 0; i < m_BloomMips.size(); i++)
		{
			nvrhi::ITexture* source = i == 0 ? m_DisplayHDRTexture.Get() : m_BloomMips[i - 1].Get();
			m_BloomDownsampleSets.push_back(CreatePostProcessSet(m_BloomConstants[i], { source }));
			m_BloomUpsampleSets.push_back(CreatePostProcessSet(m_BloomConstants[c_MaxBloomMips + i], { m_BloomMips[i] }));
		}

		m_TonemapSet = CreatePostProcessSet(m_TonemapConstants, { m_DisplayHDRTexture, m_BloomMips[0] });
		m_UpscaleSet = CreatePostProcessSet(m_UpscaleConstants, { m_HDRTexture });
		m_DisplayCopySet = CreatePostProcessSet(m_UpscaleConstants, { m_DepthTexture, m_EntityIDTexture });
		m_FXAASet = CreatePostProcessSet(m_FXAAConstants, { m_LDRTexture });
		m_GridSet = CreatePostProcessSet(m_GridConstants, {});

		// The outline pass reads the integer ID buffer.
		nvrhi::BindingSetDesc outlineDesc;
		outlineDesc.addItem(nvrhi::BindingSetItem::ConstantBuffer(0, m_OutlineConstants));
		outlineDesc.addItem(nvrhi::BindingSetItem::Texture_SRV(1, m_DisplayEntityIDTexture));
		for (uint32_t slot = 2; slot <= 4; slot++)
			outlineDesc.addItem(nvrhi::BindingSetItem::Texture_SRV(slot, Renderer::GetWhiteTexture()->GetHandle()));
		outlineDesc.addItem(nvrhi::BindingSetItem::Sampler(5, Renderer::GetLinearClampSampler()));
		outlineDesc.addItem(nvrhi::BindingSetItem::Sampler(6, Renderer::GetPointClampSampler()));
		m_OutlineSet = device->createBindingSet(outlineDesc, Renderer::GetPostProcessBindingLayout());
	}

	void SceneRenderer::SetViewportSize(uint32_t width, uint32_t height)
	{
		width = std::max(width, 1u);
		height = std::max(height, 1u);
		if (width == m_ViewportWidth && height == m_ViewportHeight)
			return;
		m_ViewportWidth = width;
		m_ViewportHeight = height;
		m_TargetsDirty = true;
	}

	void SceneRenderer::BeginScene(const RenderCamera& camera)
	{
		BW_CORE_ASSERT(!m_InScene, "BeginScene called twice without EndScene");
		m_InScene = true;
		m_Camera = camera;
		// The view as seen from the camera's own position, worked out in double precision: subtracting
		// two big numbers in float would bring back the jitter this removes.
		m_RenderOrigin = camera.Position;
		m_RelativeView = glm::mat4(glm::dmat4(camera.View) * glm::translate(glm::dmat4(1.0), glm::dvec3(camera.Position)));
		m_UnjitteredProjection = camera.Projection;
		// TAA shifts each frame by a different fraction of a pixel (the Halton 2, 3 sequence), so over
		// eight frames every pixel sees eight spots inside it; when upscaling, a view pixel is a fraction of
		// a render pixel, so the sequence is longer (eight spots in each view pixel). Only the passes
		// before the resolve are shifted: what's drawn over the finished frame uses the display
		// view-projection.
		m_TemporalActive = m_Settings.TAAEnabled;
		m_TemporalShift = glm::vec2(0.0f);
		if (m_TemporalActive)
		{
			m_TemporalFrame++;
			const float area = static_cast<float>(m_ViewportWidth) * static_cast<float>(m_ViewportHeight)
				/ std::max(static_cast<float>(m_RenderWidth) * static_cast<float>(m_RenderHeight), 1.0f);
			const uint32_t phases = std::clamp(static_cast<uint32_t>(std::ceil(8.0f * area)), 8u, 64u);
			const glm::vec2 shift = TemporalJitter(m_TemporalFrame, phases);
			m_TemporalShift = shift;
			const glm::vec2 clipShift(2.0f * shift.x / static_cast<float>(m_RenderWidth), 2.0f * shift.y / static_cast<float>(m_RenderHeight));
			for (int column = 0; column < 4; column++)
			{
				m_Camera.Projection[column][0] += clipShift.x * m_Camera.Projection[column][3];
				m_Camera.Projection[column][1] += clipShift.y * m_Camera.Projection[column][3];
			}
			m_MotionCurrent ^= 1u;
			m_MotionTransforms[m_MotionCurrent].clear();
			m_MotionPoses[m_MotionCurrent].clear();
			m_MotionKeyCounts.clear();
		}
		else if (m_HasPreviousViewProjection)
		{
			for (int i = 0; i < 2; i++)
			{
				m_MotionTransforms[i].clear();
				m_MotionPoses[i].clear();
			}
			m_HasPreviousViewProjection = false;
		}
		m_RelativeViewProjection = m_Camera.Projection * m_RelativeView;
		m_DisplayViewProjection = m_UnjitteredProjection * m_RelativeView;
		m_HasDirectionalLight = false;
		m_PointLights.clear();
		m_SpotLights.clear();
		m_AreaLights.clear();
		m_GIVolumes.clear();
		m_ReflectionProbes.clear();
		m_OpaqueDraws.clear();
		m_TransparentDraws.clear();
		m_JointMatrices.clear();
		m_LineVertices.clear();
		m_TextVertices.clear();
		m_TextDraws.clear();
		m_SpriteVertices.clear();
		m_SpriteDraws.clear();
		m_SpriteShaderDraws.clear();
		m_ParticleVertices.clear();
		m_CustomParticleVertices.clear();
		m_ParticleDraws.clear();
		m_Decals.clear();
		m_UIVertices.clear();
		m_UIDraws.clear();
		m_FrameMeshes.clear();
		m_FrameTerrains.clear();
		m_FrameMaterials.clear();
		m_SceneBounds = AABB();
		m_Statistics = {};

		// Forget textures nothing but this renderer holds any more (a font or image no longer used).
		std::erase_if(m_TextureSets, [](const auto& entry) { return entry.second.Owner.use_count() <= 1; });
		std::erase_if(m_RepeatTextureSets, [](const auto& entry) { return entry.second.Owner.use_count() <= 1; });
		std::erase_if(m_PointTextureSets, [](const auto& entry) { return entry.second.Owner.use_count() <= 1; });
	}

	void SceneRenderer::SetEnvironment(const EnvironmentSettings& environment)
	{
		m_Environment = environment;
	}

	void SceneRenderer::SubmitDirectionalLight(const DirectionalLightData& light)
	{
		// The first submitted directional light is the one that is shaded (the sun).
		if (m_HasDirectionalLight)
			return;
		m_DirectionalLight = light;
		const float length = glm::length(m_DirectionalLight.Direction);
		m_DirectionalLight.Direction = length > 1e-6f ? m_DirectionalLight.Direction / length : glm::vec3(0.0f, -1.0f, 0.0f);
		m_HasDirectionalLight = true;
	}

	void SceneRenderer::SubmitPointLight(const PointLightData& light)
	{
		if (m_PointLights.size() < ShaderInterop::MaxPointLights)
			m_PointLights.push_back(light);
	}

	void SceneRenderer::SubmitSpotLight(const SpotLightData& light)
	{
		if (m_SpotLights.size() < ShaderInterop::MaxSpotLights)
			m_SpotLights.push_back(light);
	}

	void SceneRenderer::SubmitAreaLight(const AreaLightData& light)
	{
		if (m_AreaLights.size() < ShaderInterop::MaxAreaLights)
			m_AreaLights.push_back(light);
	}

	void SceneRenderer::SubmitGIVolume(const Ref<LightProbeData>& probes, const LightProbeGrid& grid, float intensity, float fade)
	{
		if (!probes || grid.GetProbeCount() == 0 || grid.Probes.size() != grid.GetProbeCount() || grid.Valid.size() != grid.GetProbeCount())
			return;
		m_GIVolumes.push_back({ probes, &grid, std::isfinite(intensity) ? std::max(intensity, 0.0f) : 1.0f,
			std::isfinite(fade) ? std::max(fade, 0.0f) : 0.5f });
	}

	bool SceneRenderer::UpdateGIProbeTextures()
	{
		// Bigger boxes first, so smaller ones inside them are laid over them; past the most the shader
		// takes, the smallest are left out.
		auto boxVolume = [](const LightProbeGrid& grid) { return std::abs(glm::determinant(glm::mat3(grid.BoxToWorld))); };
		std::stable_sort(m_GIVolumes.begin(), m_GIVolumes.end(),
			[&boxVolume](const GIVolumeSubmission& a, const GIVolumeSubmission& b) { return boxVolume(*a.Grid) > boxVolume(*b.Grid); });
		if (m_GIVolumes.size() > ShaderInterop::MaxGIVolumes)
		{
			// Said when the number changes, not every frame.
			if (m_GIVolumesOverLimit != m_GIVolumes.size())
				BW_CORE_WARN("GI: {} GI Volumes are in view; the {} biggest are used", m_GIVolumes.size(), ShaderInterop::MaxGIVolumes);
			m_GIVolumesOverLimit = m_GIVolumes.size();
			m_GIVolumes.resize(ShaderInterop::MaxGIVolumes);
		}
		else
			m_GIVolumesOverLimit = 0;

		std::vector<const LightProbeGrid*> grids;
		for (const GIVolumeSubmission& volume : m_GIVolumes)
			grids.push_back(volume.Grid);
		if (grids == m_GIAtlasGrids)
			return false;

		m_GIAtlasGrids = grids;
		m_GIAtlasOwners.clear();
		m_GIAtlasSlices.clear();
		glm::uvec3 size(1, 1, 0);
		for (const GIVolumeSubmission& volume : m_GIVolumes)
		{
			m_GIAtlasOwners.push_back(volume.Probes);
			m_GIAtlasSlices.push_back(size.z);
			size.x = std::max(size.x, volume.Grid->Counts.x);
			size.y = std::max(size.y, volume.Grid->Counts.y);
			size.z += volume.Grid->Counts.z;
		}
		if (grids.empty())
		{
			const bool had = m_GIProbeTextures[0] != nullptr;
			for (nvrhi::TextureHandle& texture : m_GIProbeTextures)
				texture = nullptr;
			return had;
		}

		bool remade = false;
		const nvrhi::TextureDesc* current = m_GIProbeTextures[0] ? &m_GIProbeTextures[0]->getDesc() : nullptr;
		if (!current || current->width != size.x || current->height != size.y || current->depth != size.z)
		{
			static const char* const c_Names[4] = { "GIProbes0", "GIProbesR", "GIProbesG", "GIProbesB" };
			for (int i = 0; i < 4; i++)
			{
				nvrhi::TextureDesc desc;
				desc.width = size.x;
				desc.height = size.y;
				desc.depth = size.z;
				desc.dimension = nvrhi::TextureDimension::Texture3D;
				desc.format = nvrhi::Format::RGBA16_FLOAT;
				desc.debugName = c_Names[i];
				desc.initialState = nvrhi::ResourceStates::ShaderResource;
				desc.keepInitialState = true;
				m_GIProbeTextures[i] = Renderer::GetDevice()->createTexture(desc);
			}
			remade = true;
		}

		// Four texels a probe: the average light and whether the probe is valid, then each color's lean.
		const size_t texels = static_cast<size_t>(size.x) * size.y * size.z;
		std::vector<uint16_t> data[4];
		for (std::vector<uint16_t>& texture : data)
			texture.assign(texels * 4, 0);
		auto put = [](std::vector<uint16_t>& texture, size_t texel, const glm::vec4& value)
		{
			for (int c = 0; c < 4; c++)
				texture[texel * 4 + c] = static_cast<uint16_t>(glm::packHalf1x16(std::clamp(value[c], -65000.0f, 65000.0f)));
		};
		for (size_t v = 0; v < m_GIVolumes.size(); v++)
		{
			const LightProbeGrid& grid = *m_GIVolumes[v].Grid;
			for (uint32_t z = 0; z < grid.Counts.z; z++)
			{
				for (uint32_t y = 0; y < grid.Counts.y; y++)
				{
					for (uint32_t x = 0; x < grid.Counts.x; x++)
					{
						const size_t index = grid.Index(x, y, z);
						const ProbeSH& probe = grid.Probes[index];
						const size_t texel = (static_cast<size_t>(m_GIAtlasSlices[v] + z) * size.y + y) * size.x + x;
						put(data[0], texel, glm::vec4(probe.C0, grid.Valid[index] ? 1.0f : 0.0f));
						put(data[1], texel, glm::vec4(probe.Cx.r, probe.Cy.r, probe.Cz.r, 0.0f));
						put(data[2], texel, glm::vec4(probe.Cx.g, probe.Cy.g, probe.Cz.g, 0.0f));
						put(data[3], texel, glm::vec4(probe.Cx.b, probe.Cy.b, probe.Cz.b, 0.0f));
					}
				}
			}
		}
		Renderer::ExecuteImmediate([&](nvrhi::ICommandList* commandList)
		{
			const size_t rowPitch = static_cast<size_t>(size.x) * 4 * sizeof(uint16_t);
			for (int i = 0; i < 4; i++)
				commandList->writeTexture(m_GIProbeTextures[i], 0, 0, data[i].data(), rowPitch, rowPitch * size.y);
		});
		return remade;
	}

	void SceneRenderer::UploadGIVolumes(nvrhi::ICommandList* commandList)
	{
		ShaderInterop::GIVolumeData data {};
		data.Count.x = static_cast<uint32_t>(m_GIVolumes.size());
		for (size_t v = 0; v < m_GIVolumes.size(); v++)
		{
			const LightProbeGrid& grid = *m_GIVolumes[v].Grid;
			const glm::dvec3 last = glm::dvec3(grid.Counts) - 1.0;
			// World into probe coordinates: the box's -0.5 to 0.5 onto 0 to Counts - 1; from camera-relative
			// positions, worked out in doubles so a box far from the origin stays exact.
			const glm::dmat4 gridFromBox = glm::scale(glm::dmat4(1.0), last) * glm::translate(glm::dmat4(1.0), glm::dvec3(0.5));
			const glm::dmat4 gridFromWorld = gridFromBox * glm::inverse(glm::dmat4(grid.BoxToWorld)) * glm::translate(glm::dmat4(1.0), glm::dvec3(m_RenderOrigin));
			const glm::vec3 spacing = grid.GetSpacing();
			ShaderInterop::GIVolume& out = data.Volumes[v];
			out.GridFromWorld = glm::mat4(gridFromWorld);
			out.Counts = glm::vec4(glm::vec3(grid.Counts), static_cast<float>(m_GIAtlasSlices[v]));
			// A surface takes its light from about a third of a probe step out along its normal.
			out.Spacing = glm::vec4(spacing, 0.3f * std::min(std::min(spacing.x, spacing.y), spacing.z));
			out.Params = glm::vec4(m_GIVolumes[v].Intensity, m_GIVolumes[v].Fade, 0.0f, 0.0f);
		}
		commandList->writeBuffer(m_GIVolumeBuffer, &data, sizeof(data));
	}

	void SceneRenderer::SubmitReflectionProbe(const Ref<LightProbeData>& probes, const ReflectionProbeCapture& capture, float intensity, float fade, bool boxProjection)
	{
		if (m_CaptureMode || !probes || capture.Size < ReflectionProbeCapture::c_MinSize || capture.Faces.size() != capture.GetValueCount())
			return;
		m_ReflectionProbes.push_back({ probes, &capture, std::isfinite(intensity) ? std::max(intensity, 0.0f) : 1.0f,
			std::isfinite(fade) ? std::max(fade, 0.0f) : 0.5f, boxProjection });
	}

	bool SceneRenderer::UpdateReflectionProbeCubes()
	{
		// Bigger boxes first, so smaller ones inside them are laid over them; past the most the shader
		// takes, the smallest are left out.
		auto boxVolume = [](const ReflectionProbeCapture& capture) { return std::abs(glm::determinant(glm::mat3(capture.BoxToWorld))); };
		std::stable_sort(m_ReflectionProbes.begin(), m_ReflectionProbes.end(),
			[&boxVolume](const ReflectionProbeSubmission& a, const ReflectionProbeSubmission& b) { return boxVolume(*a.Capture) > boxVolume(*b.Capture); });
		if (m_ReflectionProbes.size() > ShaderInterop::MaxReflectionProbes)
		{
			// Said when the number changes, not every frame.
			if (m_ReflectionProbesOverLimit != m_ReflectionProbes.size())
				BW_CORE_WARN("Reflection probes: {} are in view; the {} biggest are used", m_ReflectionProbes.size(), ShaderInterop::MaxReflectionProbes);
			m_ReflectionProbesOverLimit = m_ReflectionProbes.size();
			m_ReflectionProbes.resize(ShaderInterop::MaxReflectionProbes);
		}
		else
			m_ReflectionProbesOverLimit = 0;

		std::vector<const ReflectionProbeCapture*> captures;
		uint32_t size = 0;
		for (const ReflectionProbeSubmission& probe : m_ReflectionProbes)
		{
			captures.push_back(probe.Capture);
			size = std::max(size, probe.Capture->Size);
		}
		if (captures == m_ReflectionCubeCaptures)
			return false;

		m_ReflectionCubeCaptures = captures;
		m_ReflectionCubeOwners.clear();
		for (const ReflectionProbeSubmission& probe : m_ReflectionProbes)
			m_ReflectionCubeOwners.push_back(probe.Probes);
		if (captures.empty())
		{
			const bool had = m_ReflectionCubes != nullptr;
			m_ReflectionCubes = nullptr;
			return had;
		}

		// Room for every probe the shader takes, as wide as the widest capture, made again only when that grows.
		bool remade = false;
		if (!m_ReflectionCubes || m_ReflectionCubes->getDesc().width != size)
		{
			nvrhi::TextureDesc desc;
			desc.width = size;
			desc.height = size;
			desc.arraySize = 6 * ShaderInterop::MaxReflectionProbes;
			desc.mipLevels = Environment::GetPrefilteredMipCount(size);
			desc.dimension = nvrhi::TextureDimension::TextureCubeArray;
			desc.format = nvrhi::Format::RGBA16_FLOAT;
			desc.isUAV = true;
			desc.debugName = "ReflectionProbeCubes";
			desc.initialState = nvrhi::ResourceStates::ShaderResource;
			desc.keepInitialState = true;
			m_ReflectionCubes = Renderer::GetDevice()->createTexture(desc);
			remade = true;
		}
		for (uint32_t cube = 0; cube < captures.size(); cube++)
			Environment::PrefilterCubeFaces(captures[cube]->Faces, captures[cube]->Size, m_ReflectionCubes, cube, 256);
		return remade;
	}

	void SceneRenderer::UploadReflectionProbes(nvrhi::ICommandList* commandList)
	{
		ShaderInterop::ReflectionProbeData data {};
		data.Count.x = static_cast<uint32_t>(m_ReflectionProbes.size());
		const float lastMip = m_ReflectionCubes ? static_cast<float>(m_ReflectionCubes->getDesc().mipLevels - 1) : 0.0f;
		for (size_t p = 0; p < m_ReflectionProbes.size(); p++)
		{
			const ReflectionProbeCapture& capture = *m_ReflectionProbes[p].Capture;
			// From camera-relative positions, worked out in doubles so a box far from the origin stays exact.
			const glm::dmat4 boxFromWorld = glm::inverse(glm::dmat4(capture.BoxToWorld)) * glm::translate(glm::dmat4(1.0), glm::dvec3(m_RenderOrigin));
			ShaderInterop::ReflectionProbe& out = data.Probes[p];
			out.BoxFromWorld = glm::mat4(boxFromWorld);
			out.Position = glm::vec4(glm::vec3(glm::dvec3(capture.Position) - glm::dvec3(m_RenderOrigin)), static_cast<float>(p));
			out.Extent = glm::vec4(glm::length(glm::vec3(capture.BoxToWorld[0])), glm::length(glm::vec3(capture.BoxToWorld[1])),
				glm::length(glm::vec3(capture.BoxToWorld[2])), lastMip);
			out.Params = glm::vec4(m_ReflectionProbes[p].Intensity, m_ReflectionProbes[p].Fade, m_ReflectionProbes[p].BoxProjection ? 1.0f : 0.0f, 0.0f);
		}
		commandList->writeBuffer(m_ReflectionProbeBuffer, &data, sizeof(data));
	}

	void SceneRenderer::SubmitMesh(const Ref<Mesh>& mesh, const glm::mat4& transform, uint32_t entityID,
		const Ref<Material>& materialOverride, bool castShadows, const std::vector<glm::mat4>* skinMatrices,
		const std::vector<Ref<Material>>* meshMaterials, const std::vector<uint8_t>* hiddenSubmeshes)
	{
		if (!mesh || !mesh->GetVertexBuffer())
			return;

		m_FrameMeshes.push_back(mesh);
		if (materialOverride)
			m_FrameMaterials.push_back(materialOverride);
		else if (meshMaterials)
		{
			for (const Ref<Material>& material : *meshMaterials)
			{
				if (material)
					m_FrameMaterials.push_back(material);
			}
		}

		// A skinned mesh's pose goes into the frame's joint matrices once, in world space, shared by its
		// skinned submeshes (which all share one transform, the model's turn).
		const MeshSkin* skin = mesh->GetSkin();
		const std::vector<glm::mat4>* pose = nullptr;
		if (skin && mesh->GetSkinVertexBuffer())
		{
			pose = skinMatrices && skinMatrices->size() == skin->RestSkinMatrices.size() ? skinMatrices : &skin->RestSkinMatrices;
			if (m_JointMatrices.size() + pose->size() * (m_TemporalActive ? 2 : 1) > MaxFrameJoints)
			{
				if (!m_WarnedJointLimit)
					BW_CORE_WARN("More than {} joints are drawn this frame; the skinned meshes past them are drawn as made", MaxFrameJoints);
				m_WarnedJointLimit = true;
				pose = nullptr;
			}
		}
		const size_t jointOffset = m_JointMatrices.size();
		size_t previousJointOffset = jointOffset;
		std::optional<glm::mat4> poseTransform;
		AABB poseBounds;

		const auto& submeshes = mesh->GetSubmeshes();
		const auto& materials = mesh->GetMaterials();
		for (uint32_t i = 0; i < submeshes.size(); i++)
		{
			if (hiddenSubmeshes && i < hiddenSubmeshes->size() && (*hiddenSubmeshes)[i])
				continue;
			const Submesh& submesh = submeshes[i];
			DrawCommand draw;
			draw.MeshPtr = mesh.get();
			draw.SubmeshIndex = i;
			draw.MaterialPtr = materialOverride ? materialOverride.get() : materials[submesh.MaterialIndex].get();
			if (!materialOverride && meshMaterials && submesh.MaterialIndex < meshMaterials->size() && (*meshMaterials)[submesh.MaterialIndex])
				draw.MaterialPtr = (*meshMaterials)[submesh.MaterialIndex].get();
			draw.Transform = transform * submesh.Transform;
			draw.Mirrored = glm::determinant(glm::mat3(draw.Transform)) < 0.0f;
			draw.EntityID = entityID;
			draw.CastShadows = castShadows;
			draw.Bounds = submesh.BoundingBox.Transformed(draw.Transform);

			if (pose && submesh.Skinned && (!poseTransform || *poseTransform == draw.Transform))
			{
				if (!poseTransform)
				{
					poseTransform = draw.Transform;
					for (size_t joint = 0; joint < pose->size(); joint++)
					{
						const glm::mat4 world = draw.Transform * (*pose)[joint];
						m_JointMatrices.push_back(world);
						poseBounds.Expand(skin->JointBounds[joint].Transformed(world));
					}
					// TAA: last frame's pose follows this one's, for the motion vectors.
					if (m_TemporalActive)
					{
						const uint64_t key = NextMotionKey(entityID, mesh.get(), c_MotionPoseSlot);
						std::vector<glm::mat4> current(m_JointMatrices.begin() + static_cast<std::ptrdiff_t>(jointOffset), m_JointMatrices.end());
						const auto& previousPoses = m_MotionPoses[m_MotionCurrent ^ 1u];
						const auto previous = previousPoses.find(key);
						if (previous != previousPoses.end() && previous->second.size() == current.size())
						{
							previousJointOffset = m_JointMatrices.size();
							m_JointMatrices.insert(m_JointMatrices.end(), previous->second.begin(), previous->second.end());
						}
						m_MotionPoses[m_MotionCurrent][key] = std::move(current);
					}
				}
				draw.Skinned = true;
				draw.JointOffset = static_cast<uint32_t>(jointOffset);
				draw.PreviousJointOffset = static_cast<uint32_t>(previousJointOffset);
				if (poseBounds.IsValid())
					draw.Bounds = poseBounds;
			}

			AddDraw(draw);
		}
		m_Statistics.Meshes++;
		if (poseTransform)
			m_Statistics.SkinnedMeshes++;
	}

	void SceneRenderer::SubmitMeshInstances(const Ref<Mesh>& mesh, std::span<const glm::mat4> transforms, uint32_t entityID,
		const Ref<Material>& materialOverride, bool castShadows)
	{
		if (!mesh || !mesh->GetVertexBuffer() || transforms.empty())
			return;

		m_FrameMeshes.push_back(mesh);
		if (materialOverride)
			m_FrameMaterials.push_back(materialOverride);

		// Thousands of copies: each one's draws are worked out on the job system, straight into their places
		// in the draw lists (a part goes to the same list for every copy), and the bounds of each piece of
		// the work are joined after.
		const auto& submeshes = mesh->GetSubmeshes();
		const auto& materials = mesh->GetMaterials();
		const size_t perCopy = submeshes.size();
		std::vector<Material*> partMaterials(perCopy);
		std::vector<size_t> slotInCopy(perCopy);
		size_t opaquePerCopy = 0, transparentPerCopy = 0;
		std::vector<bool> transparent(perCopy);
		for (size_t i = 0; i < perCopy; i++)
		{
			partMaterials[i] = materialOverride ? materialOverride.get() : materials[submeshes[i].MaterialIndex].get();
			transparent[i] = partMaterials[i]->GetProperties().Mode == AlphaMode::Blend;
			slotInCopy[i] = transparent[i] ? transparentPerCopy++ : opaquePerCopy++;
		}
		const size_t opaqueBase = m_OpaqueDraws.size(), transparentBase = m_TransparentDraws.size();
		m_OpaqueDraws.resize(opaqueBase + transforms.size() * opaquePerCopy);
		m_TransparentDraws.resize(transparentBase + transforms.size() * transparentPerCopy);
		// TAA: the copies' transforms last frame, if there were as many.
		const std::vector<glm::mat4>* previousCopies = nullptr;
		if (m_TemporalActive)
		{
			const uint64_t key = NextMotionKey(entityID, mesh.get(), c_MotionInstancesSlot);
			const auto& previousPoses = m_MotionPoses[m_MotionCurrent ^ 1u];
			const auto previous = previousPoses.find(key);
			if (previous != previousPoses.end() && previous->second.size() == transforms.size())
				previousCopies = &previous->second;
			m_MotionPoses[m_MotionCurrent][key].assign(transforms.begin(), transforms.end());
		}
		constexpr size_t c_Grain = 1024;
		std::vector<AABB> pieceBounds((transforms.size() + c_Grain - 1) / c_Grain);
		JobSystem::ParallelFor(transforms.size(), c_Grain, [&](size_t begin, size_t end)
		{
			AABB bounds;
			for (size_t copy = begin; copy < end; copy++)
			{
				for (uint32_t i = 0; i < perCopy; i++)
				{
					const Submesh& submesh = submeshes[i];
					DrawCommand& draw = transparent[i] ? m_TransparentDraws[transparentBase + copy * transparentPerCopy + slotInCopy[i]]
						: m_OpaqueDraws[opaqueBase + copy * opaquePerCopy + slotInCopy[i]];
					draw.MeshPtr = mesh.get();
					draw.SubmeshIndex = i;
					draw.MaterialPtr = partMaterials[i];
					draw.Transform = transforms[copy] * submesh.Transform;
					draw.PreviousTransform = previousCopies ? (*previousCopies)[copy] * submesh.Transform : draw.Transform;
					draw.Mirrored = glm::determinant(glm::mat3(draw.Transform)) < 0.0f;
					draw.EntityID = entityID;
					draw.CastShadows = castShadows;
					draw.Bounds = submesh.BoundingBox.Transformed(draw.Transform);
					PrepareDraw(draw);
					bounds.Expand(draw.Bounds);
				}
			}
			pieceBounds[begin / c_Grain] = bounds;
		});
		for (const AABB& bounds : pieceBounds)
			m_SceneBounds.Expand(bounds);
		m_Statistics.Meshes += static_cast<uint32_t>(transforms.size());
	}

	void SceneRenderer::SubmitTerrain(const Ref<TerrainRenderData>& terrain, const glm::mat4& transform, uint32_t entityID, bool castShadows)
	{
		if (!terrain || !terrain->GetBindingSet())
			return;
		m_FrameTerrains.push_back(terrain);
		const bool mirrored = glm::determinant(glm::mat3(transform)) < 0.0f;
		for (const TerrainRenderData::Chunk& chunk : terrain->GetChunks())
		{
			if (!chunk.ChunkMesh || !chunk.ChunkMesh->GetVertexBuffer())
				continue;
			m_FrameMeshes.push_back(chunk.ChunkMesh);
			DrawCommand draw;
			draw.MeshPtr = chunk.ChunkMesh.get();
			draw.MaterialPtr = terrain->GetBaseMaterial();
			draw.Transform = transform;
			draw.Mirrored = mirrored;
			draw.EntityID = entityID;
			draw.CastShadows = castShadows;
			draw.Bounds = chunk.Bounds.Transformed(transform);
			draw.TerrainSet = terrain->GetBindingSet();
			draw.TerrainChunk = &chunk;
			draw.Terrain = terrain.get();
			AddDraw(draw);
		}
		m_Statistics.Meshes++;
	}

	glm::mat4 SceneRenderer::ToRelative(const glm::mat4& world) const
	{
		glm::mat4 relative = world;
		relative[3] -= glm::vec4(m_RenderOrigin, 0.0f);
		return relative;
	}

	bool SceneRenderer::BuildOcclusionBuffer()
	{
		// Below this many draws in view, drawing occluders would cost more than it saves.
		static constexpr size_t c_MinDraws = 64;
		// A part's bounds must span this much of the view's height (from its center) to hide others.
		static constexpr float c_MinOccluderSize = 0.04f;
		static constexpr uint32_t c_MaxTriangles = 32000;

		if (m_OpaqueDraws.size() + m_TransparentDraws.size() < c_MinDraws || m_RenderWidth == 0 || m_RenderHeight == 0)
			return false;
		BW_PROFILE_SCOPE("Occlusion Buffer");

		// Opaque, unposed parts, biggest in view first. What a part draws this frame (its level of detail)
		// is what it hides with, so the buffer never holds more than the GPU draws.
		struct Candidate
		{
			const DrawCommand* Draw;
			float Size;
			std::span<const Vertex> Vertices;
			std::span<const uint32_t> Indices;
			uint32_t BaseVertex;
			const TerrainRenderData::Chunk* LowSurface;	// A terrain chunk's cheaper stand-in, when it's exact here
		};
		// A terrain chunk can hide with its low surface (512 triangles instead of 8192) where that is exact:
		// seen from a perspective camera's eye above the ground. It hides less than the ground itself, so
		// the ground goes in while there's room.
		const bool perspective = m_Camera.Projection[3][3] == 0.0f;
		std::vector<std::pair<const TerrainRenderData*, bool>> lowSurfaces;
		const auto useLowSurface = [&](const DrawCommand& draw)
		{
			for (const auto& [terrain, usable] : lowSurfaces)
			{
				if (terrain == draw.Terrain)
					return usable;
			}
			const glm::mat4 toLocal = glm::inverse(draw.Transform);
			const glm::vec3 localEye = glm::vec3(toLocal * glm::vec4(m_Camera.Position, 1.0f));
			const glm::mat3 linear(draw.Transform);
			const float scale = std::min({ glm::length(linear[0]), glm::length(linear[1]), glm::length(linear[2]) });
			const bool usable = perspective && scale > 0.0f
				&& draw.Terrain->CanHideWithLowSurfaces(localEye, TerrainRenderData::NearPlaneReach(m_Camera.NearClip, m_Camera.Projection) / scale);
			lowSurfaces.emplace_back(draw.Terrain, usable);
			return usable;
		};
		const float viewScale = std::abs(m_Camera.Projection[1][1]);
		std::vector<Candidate> candidates;
		for (const DrawCommand& draw : m_OpaqueDraws)
		{
			if (draw.Skinned || draw.MovedByShader || draw.MaterialPtr->GetProperties().Mode != AlphaMode::Opaque)
				continue;
			const float radius = glm::length(draw.Bounds.GetExtents());
			const float distance = glm::length(draw.Bounds.GetCenter() - m_Camera.Position);
			const float size = !perspective ? radius * viewScale
				: distance <= radius ? std::numeric_limits<float>::max() : radius / distance * viewScale;
			if (size < c_MinOccluderSize)
				continue;
			uint32_t baseIndex = 0, indexCount = 0;
			draw.GetIndexRange(baseIndex, indexCount);
			const std::vector<uint32_t>& indices = draw.MeshPtr->GetIndices();
			if (static_cast<size_t>(baseIndex) + indexCount > indices.size())
				continue;
			candidates.push_back({ &draw, size, draw.MeshPtr->GetVertices(), std::span(indices).subspan(baseIndex, indexCount),
				draw.MeshPtr->GetSubmeshes()[draw.SubmeshIndex].BaseVertex, draw.TerrainChunk && useLowSurface(draw) ? draw.TerrainChunk : nullptr });
		}
		if (candidates.empty())
			return false;
		std::sort(candidates.begin(), candidates.end(), [](const Candidate& a, const Candidate& b) { return a.Size > b.Size; });

		if (!m_Occlusion)
			m_Occlusion = CreateScope<OcclusionBuffer>();
		m_Occlusion->Begin(m_RenderWidth, m_RenderHeight, m_RelativeViewProjection);
		uint32_t triangles = 0;
		for (const Candidate& candidate : candidates)
		{
			const DrawCommand& draw = *candidate.Draw;
			const bool doubleSided = draw.MaterialPtr->GetProperties().DoubleSided;
			const uint32_t count = static_cast<uint32_t>(candidate.Indices.size() / 3);
			if (triangles + count <= c_MaxTriangles)
			{
				triangles += count;
				m_Occlusion->AddOccluder(candidate.Vertices, candidate.Indices, candidate.BaseVertex, ToRelative(draw.Transform), draw.Mirrored, doubleSided);
			}
			else if (candidate.LowSurface && triangles + candidate.LowSurface->LowIndices.size() / 3 <= c_MaxTriangles)
			{
				triangles += static_cast<uint32_t>(candidate.LowSurface->LowIndices.size() / 3);
				m_Occlusion->AddOccluder(candidate.LowSurface->LowVertices, candidate.LowSurface->LowIndices, 0, ToRelative(draw.Transform),
					draw.Mirrored, doubleSided);
			}
		}
		m_Occlusion->Finish();
		m_Statistics.OccluderTriangles = m_Occlusion->GetTriangleCount();
		return m_Occlusion->GetTriangleCount() > 0;
	}

	void SceneRenderer::DrawCommand::GetIndexRange(uint32_t& baseIndex, uint32_t& indexCount) const
	{
		const Submesh& submesh = MeshPtr->GetSubmeshes()[SubmeshIndex];
		if (Lod > 0 && Lod <= submesh.Lods.size())
		{
			baseIndex = submesh.Lods[Lod - 1].BaseIndex;
			indexCount = submesh.Lods[Lod - 1].IndexCount;
			return;
		}
		baseIndex = submesh.BaseIndex;
		indexCount = submesh.IndexCount;
	}

	void SceneRenderer::AddDraw(DrawCommand& draw)
	{
		draw.PreviousTransform = draw.Transform;
		if (m_TemporalActive)
		{
			const uint64_t key = NextMotionKey(draw.EntityID, draw.TerrainChunk ? static_cast<const void*>(draw.TerrainChunk) : draw.MeshPtr, draw.SubmeshIndex);
			const auto& previous = m_MotionTransforms[m_MotionCurrent ^ 1u];
			if (const auto it = previous.find(key); it != previous.end())
				draw.PreviousTransform = it->second;
			m_MotionTransforms[m_MotionCurrent][key] = draw.Transform;
		}
		PrepareDraw(draw);
		FileDraw(draw);
	}

	uint64_t SceneRenderer::NextMotionKey(uint32_t entityID, const void* part, uint32_t slot)
	{
		// Mixed so that nearby IDs and addresses spread over the table (splitmix64's finalizer).
		const auto mix = [](uint64_t value)
		{
			value ^= value >> 30;
			value *= 0xBF58476D1CE4E5B9ull;
			value ^= value >> 27;
			value *= 0x94D049BB133111EBull;
			return value ^ (value >> 31);
		};
		const uint64_t base = mix(mix(static_cast<uint64_t>(entityID) << 32 | slot) ^ reinterpret_cast<uintptr_t>(part));
		// The same entity, part and slot drawn again this frame (a model submitted twice) is told apart
		// by how many times it came before.
		const uint32_t repeat = m_MotionKeyCounts[base]++;
		return repeat == 0 ? base : mix(base + repeat);
	}

	glm::vec2 SceneRenderer::TemporalJitter(uint64_t frame, uint32_t phases)
	{
		const auto halton = [](uint64_t index, uint64_t base)
		{
			float result = 0.0f;
			float fraction = 1.0f / static_cast<float>(base);
			for (; index > 0; index /= base, fraction /= static_cast<float>(base))
				result += fraction * static_cast<float>(index % base);
			return result;
		};
		const uint64_t index = frame % std::max(phases, 1u) + 1;
		return glm::vec2(halton(index, 2) - 0.5f, halton(index, 3) - 0.5f);
	}

	void SceneRenderer::FileDraw(const DrawCommand& draw)
	{
		m_SceneBounds.Expand(draw.Bounds);
		if (draw.MaterialPtr->GetProperties().Mode == AlphaMode::Blend)
			m_TransparentDraws.push_back(draw);
		else
			m_OpaqueDraws.push_back(draw);
	}

	void SceneRenderer::PrepareDraw(DrawCommand& draw) const
	{
		// A custom shader's vertex() may move points outside the mesh's own bounds, as far as the material's
		// Cull Margin says, so the draw is culled by the bounds grown that much.
		draw.MovedByShader = draw.MaterialPtr->HasReadyShader() && draw.MaterialPtr->GetShader()->GetDescription().HasVertex;
		if (draw.MovedByShader)
		{
			const float margin = draw.MaterialPtr->GetProperties().CullMargin;
			if (std::isfinite(margin) && margin > 0.0f)
			{
				draw.Bounds.Min -= glm::vec3(margin);
				draw.Bounds.Max += glm::vec3(margin);
			}
		}

		const glm::vec3 center = draw.Bounds.GetCenter();
		draw.SortKey = glm::dot(center - m_Camera.Position, center - m_Camera.Position);

		// The simplest level of detail that strays less than a pixel from the full one, seen from the
		// camera at the nearest the part's bounds can be.
		const Submesh& submesh = draw.MeshPtr->GetSubmeshes()[draw.SubmeshIndex];
		if (!draw.Skinned && !submesh.Lods.empty() && m_RenderHeight > 0)
		{
			const bool perspective = m_Camera.Projection[3][3] == 0.0f;
			const float pixelsPerMeter = std::abs(m_Camera.Projection[1][1]) * 0.5f * static_cast<float>(m_RenderHeight);
			const float radius = glm::length(draw.Bounds.GetExtents());
			const float distance = perspective ? std::sqrt(draw.SortKey) - radius : 1.0f;
			const glm::mat3 linear(draw.Transform);
			const float scale = std::max({ glm::length(linear[0]), glm::length(linear[1]), glm::length(linear[2]) });
			draw.Lod = distance > 0.0f ? MeshLods::Select(submesh, scale, distance, pixelsPerMeter) : 0;
		}
	}

	void SceneRenderer::SubmitLine(const glm::vec3& from, const glm::vec3& to, const glm::vec4& color)
	{
		m_LineVertices.push_back({ from, color });
		m_LineVertices.push_back({ to, color });
	}

	void SceneRenderer::SubmitWireBox(const glm::mat4& transform, const glm::vec3& halfExtents, const glm::vec4& color)
	{
		std::array<glm::vec3, 8> corners;
		for (int i = 0; i < 8; i++)
		{
			const glm::vec3 local((i & 1) ? halfExtents.x : -halfExtents.x, (i & 2) ? halfExtents.y : -halfExtents.y, (i & 4) ? halfExtents.z : -halfExtents.z);
			corners[i] = glm::vec3(transform * glm::vec4(local, 1.0f));
		}
		constexpr int edges[12][2] = { { 0, 1 }, { 2, 3 }, { 4, 5 }, { 6, 7 }, { 0, 2 }, { 1, 3 }, { 4, 6 }, { 5, 7 }, { 0, 4 }, { 1, 5 }, { 2, 6 }, { 3, 7 } };
		for (const auto& edge : edges)
			SubmitLine(corners[edge[0]], corners[edge[1]], color);
	}

	void SceneRenderer::SubmitWireSphere(const glm::vec3& center, float radius, const glm::vec4& color)
	{
		constexpr int segments = 48;
		for (int axis = 0; axis < 3; axis++)
		{
			for (int i = 0; i < segments; i++)
			{
				const float a0 = static_cast<float>(i) / segments * glm::two_pi<float>();
				const float a1 = static_cast<float>(i + 1) / segments * glm::two_pi<float>();
				auto point = [&](float angle)
				{
					const float c = std::cos(angle) * radius;
					const float s = std::sin(angle) * radius;
					if (axis == 0) return center + glm::vec3(0.0f, c, s);
					if (axis == 1) return center + glm::vec3(c, 0.0f, s);
					return center + glm::vec3(c, s, 0.0f);
				};
				SubmitLine(point(a0), point(a1), color);
			}
		}
	}

	void SceneRenderer::SubmitWireCapsule(const glm::mat4& transform, float radius, float halfHeight, const glm::vec4& color)
	{
		constexpr int segments = 32;
		auto toWorld = [&](const glm::vec3& local) { return glm::vec3(transform * glm::vec4(local, 1.0f)); };

		for (int i = 0; i < segments; i++)
		{
			const float a0 = static_cast<float>(i) / segments * glm::two_pi<float>();
			const float a1 = static_cast<float>(i + 1) / segments * glm::two_pi<float>();
			for (float y : { -halfHeight, halfHeight })
			{
				SubmitLine(toWorld({ std::cos(a0) * radius, y, std::sin(a0) * radius }),
					toWorld({ std::cos(a1) * radius, y, std::sin(a1) * radius }), color);
			}
		}
		for (int i = 0; i < 4; i++)
		{
			const float angle = static_cast<float>(i) * glm::half_pi<float>();
			const glm::vec3 offset(std::cos(angle) * radius, 0.0f, std::sin(angle) * radius);
			SubmitLine(toWorld(offset + glm::vec3(0.0f, -halfHeight, 0.0f)), toWorld(offset + glm::vec3(0.0f, halfHeight, 0.0f)), color);
		}
		for (int plane = 0; plane < 2; plane++)
		{
			for (int i = 0; i < segments / 2; i++)
			{
				const float a0 = static_cast<float>(i) / (segments / 2) * glm::pi<float>();
				const float a1 = static_cast<float>(i + 1) / (segments / 2) * glm::pi<float>();
				for (int cap = 0; cap < 2; cap++)
				{
					const float sign = cap == 0 ? 1.0f : -1.0f;
					auto point = [&](float angle)
					{
						const float horizontal = std::cos(angle) * radius;
						const float vertical = std::sin(angle) * radius * sign + halfHeight * sign;
						return plane == 0 ? glm::vec3(horizontal, vertical, 0.0f) : glm::vec3(0.0f, vertical, horizontal);
					};
					SubmitLine(toWorld(point(a0)), toWorld(point(a1)), color);
				}
			}
		}
	}

	void SceneRenderer::SetSelectedEntities(const std::vector<uint32_t>& entityIDs)
	{
		m_SelectedEntities = entityIDs;
	}

	void SceneRenderer::ComputeCascades(ShaderInterop::FrameData& frame)
	{
		const uint32_t cascadeCount = std::clamp(m_Settings.CascadeCount, 1u, ShaderInterop::MaxCascades);
		const float nearClip = m_Camera.NearClip;
		const float farClip = std::min(m_Camera.FarClip, std::max(m_Settings.ShadowDistance, nearClip + 1.0f));
		const float lambda = std::clamp(m_Settings.CascadeSplitLambda, 0.0f, 1.0f);

		// Frustum corners at the near and far plane, relative to the camera like everything the GPU gets.
		const glm::mat4 inverseViewProjection = glm::inverse(m_RelativeViewProjection);
		std::array<glm::vec3, 4> nearCorners, farCorners;
		const glm::vec2 ndcCorners[4] = { { -1, -1 }, { 1, -1 }, { 1, 1 }, { -1, 1 } };
		for (int i = 0; i < 4; i++)
		{
			glm::vec4 nearPoint = inverseViewProjection * glm::vec4(ndcCorners[i], 0.0f, 1.0f);
			glm::vec4 farPoint = inverseViewProjection * glm::vec4(ndcCorners[i], 1.0f, 1.0f);
			nearCorners[i] = glm::vec3(nearPoint) / nearPoint.w;
			farCorners[i] = glm::vec3(farPoint) / farPoint.w;
		}

		const float cameraRange = m_Camera.FarClip - m_Camera.NearClip;
		const glm::vec3 lightDirection = m_DirectionalLight.Direction;
		const glm::vec3 up = std::abs(lightDirection.y) > 0.99f ? glm::vec3(0.0f, 0.0f, 1.0f) : glm::vec3(0.0f, 1.0f, 0.0f);
		const float shadowMapSize = static_cast<float>(std::clamp(m_Settings.ShadowMapSize, 256u, 8192u));

		float previousSplit = nearClip;
		for (uint32_t cascade = 0; cascade < ShaderInterop::MaxCascades; cascade++)
		{
			if (cascade >= cascadeCount)
			{
				frame.CascadeViewProjection[cascade] = frame.CascadeViewProjection[cascadeCount - 1];
				frame.CascadeInfo[cascade] = frame.CascadeInfo[cascadeCount - 1];
				frame.CascadeSplits[static_cast<int>(cascade)] = farClip;
				continue;
			}

			// Practical split scheme: blend of logarithmic and uniform distributions.
			const float p = static_cast<float>(cascade + 1) / static_cast<float>(cascadeCount);
			const float logSplit = nearClip * std::pow(farClip / nearClip, p);
			const float uniformSplit = nearClip + (farClip - nearClip) * p;
			const float split = lambda * logSplit + (1.0f - lambda) * uniformSplit;

			const float t0 = (previousSplit - m_Camera.NearClip) / cameraRange;
			const float t1 = (split - m_Camera.NearClip) / cameraRange;

			std::array<glm::vec3, 8> corners;
			glm::vec3 center(0.0f);
			for (int i = 0; i < 4; i++)
			{
				corners[i] = glm::mix(nearCorners[i], farCorners[i], t0);
				corners[i + 4] = glm::mix(nearCorners[i], farCorners[i], t1);
			}
			for (const glm::vec3& corner : corners)
				center += corner;
			center /= 8.0f;

			// A bounding sphere keeps the projection size constant while the camera rotates (no shimmering).
			float radius = 0.0f;
			for (const glm::vec3& corner : corners)
				radius = std::max(radius, glm::length(corner - center));
			radius = std::ceil(radius * 16.0f) / 16.0f;

			// Pull the light's near plane back far enough to include every caster in the scene.
			float casterExtension = 0.0f;
			if (m_SceneBounds.IsValid())
			{
				float minimumProjection = std::numeric_limits<float>::max();
				for (int i = 0; i < 8; i++)
				{
					const glm::vec3 corner((i & 1) ? m_SceneBounds.Max.x : m_SceneBounds.Min.x,
						(i & 2) ? m_SceneBounds.Max.y : m_SceneBounds.Min.y, (i & 4) ? m_SceneBounds.Max.z : m_SceneBounds.Min.z);
					minimumProjection = std::min(minimumProjection, glm::dot(ToRelative(corner), lightDirection));
				}
				const float sphereNear = glm::dot(center, lightDirection) - radius;
				casterExtension = std::clamp(sphereNear - minimumProjection, 0.0f, 1000.0f);
			}

			glm::mat4 lightView = glm::lookAt(center - lightDirection * (radius + casterExtension), center, up);

			// Snap the cascade to whole shadow-map texels of the world, so shadow edges hold still as the
			// camera moves: the world's origin, seen from the camera (where this space has its origin), lands
			// on a texel corner. Double precision keeps that exact kilometers out.
			const double texelsPerUnit = static_cast<double>(shadowMapSize) / (static_cast<double>(radius) * 2.0);
			const glm::dvec4 worldOrigin = glm::dmat4(lightView) * glm::dvec4(-glm::dvec3(m_RenderOrigin), 1.0);
			const glm::dvec2 texels = glm::dvec2(worldOrigin) * texelsPerUnit;
			const glm::dvec2 offset = (glm::round(texels) - texels) / texelsPerUnit;
			lightView[3][0] += static_cast<float>(offset.x);
			lightView[3][1] += static_cast<float>(offset.y);

			const float depthRange = radius * 2.0f + casterExtension;
			const glm::mat4 lightProjection = Math::OrthographicProjection(-radius, radius, -radius, radius, 0.0f, depthRange);

			frame.CascadeViewProjection[cascade] = lightProjection * lightView;
			frame.CascadeInfo[cascade] = glm::vec4(depthRange, radius * 2.0f, 0.0f, 0.0f);
			frame.CascadeSplits[static_cast<int>(cascade)] = split;
			previousSplit = split;
		}

		frame.ShadowParams = glm::vec4(m_Settings.ShadowBias, m_Settings.ShadowNormalBias, m_Settings.ShadowSoftness, static_cast<float>(cascadeCount));
		frame.ShadowParams2 = glm::vec4(1.0f / shadowMapSize, farClip, farClip * 0.1f, static_cast<float>(std::clamp(m_Settings.ShadowPCFSamples, 1u, 16u)));
	}

	void SceneRenderer::UpdateFrameConstants(nvrhi::ICommandList* commandList)
	{
		ShaderInterop::FrameData& frame = m_FrameData;
		frame = {};

		// The mesh passes work relative to the camera: it sits at the origin of their space.
		frame.View = m_RelativeView;
		frame.Projection = m_Camera.Projection;
		frame.ViewProjection = m_RelativeViewProjection;
		frame.InverseView = glm::inverse(m_RelativeView);
		frame.InverseProjection = glm::inverse(m_Camera.Projection);
		frame.InverseViewProjection = glm::inverse(m_RelativeViewProjection);
		frame.CameraPosition = glm::vec4(0.0f);
		frame.ViewportSize = glm::vec4(static_cast<float>(m_RenderWidth), static_cast<float>(m_RenderHeight),
			1.0f / static_cast<float>(m_RenderWidth), 1.0f / static_cast<float>(m_RenderHeight));
		const bool castShadows = m_HasDirectionalLight && m_DirectionalLight.CastShadows && m_Settings.ShadowsEnabled;
		frame.CameraParams = glm::vec4(m_Camera.NearClip, m_Camera.FarClip, m_Settings.Exposure, UseContactShadows() ? 1.0f : 0.0f);
		if (m_HasDirectionalLight)
		{
			frame.DirectionalLightDirection = glm::vec4(m_DirectionalLight.Direction, m_DirectionalLight.Intensity);
			frame.DirectionalLightColor = glm::vec4(m_DirectionalLight.Color, castShadows ? 1.0f : 0.0f);
			ComputeCascades(frame);
		}

		const bool hasEnvironment = m_BoundEnvironment != nullptr;
		const float prefilteredMips = hasEnvironment ? static_cast<float>(m_BoundEnvironment->GetPrefilteredMap()->GetMipCount()) : 1.0f;
		frame.EnvironmentParams = glm::vec4(m_Environment.Intensity, m_Environment.Rotation, prefilteredMips, hasEnvironment ? 1.0f : 0.0f);
		frame.AmbientColor = glm::vec4(m_Environment.AmbientColor, 1.0f);
		frame.FeatureFlags = glm::vec4(m_Settings.SSAOEnabled ? 1.0f : 0.0f, m_Settings.SSAOStrength,
			static_cast<float>(m_PointLights.size()), static_cast<float>(m_SpotLights.size()));
		const FogShaderParams fog = GetFogShaderParams();
		frame.FogColor = fog.Color;
		frame.FogParams = fog.Params;
		frame.FogParams2 = fog.Params2;
		frame.UnjitteredViewProjection = m_DisplayViewProjection;
		frame.PreviousViewProjection = m_HasPreviousViewProjection
			? glm::mat4(m_PreviousViewProjection * glm::translate(glm::dmat4(1.0), glm::dvec3(m_RenderOrigin))) : m_DisplayViewProjection;
		// Drawn smaller, textures are sampled as sharply as at the view's size (a mip bias of log2 of the scale).
		const float lodBias = m_Upscaling ? std::log2(static_cast<float>(m_RenderHeight) / static_cast<float>(m_ViewportHeight)) : 0.0f;
		frame.TemporalParams = glm::vec4(m_TemporalActive ? 1.0f : 0.0f, lodBias, 0.0f, 0.0f);
		frame.AreaLightParams = glm::vec4(static_cast<float>(m_AreaLights.size()),
			1.0f / static_cast<float>(m_AreaShadowMap ? m_AreaShadowMap->getDesc().width : 1u),
			static_cast<float>(std::clamp(m_Settings.ShadowPCFSamples, 1u, 16u)), 0.0f);
		// Custom shaders read true world positions (WORLD_POSITION) and TIME, and last frame's TIME for TAA's
		// motion vectors (this frame's on the first, so nothing seems to move).
		const float shaderTime = CustomShaders::GetTime();
		frame.CustomShaderParams = glm::vec4(m_RenderOrigin, shaderTime);
		frame.CustomShaderPrevious = glm::vec4(m_LastShaderTime.value_or(shaderTime), 0.0f, 0.0f, 0.0f);
		m_LastShaderTime = shaderTime;

		commandList->writeBuffer(m_FrameBuffer, &frame, sizeof(frame));

		ShaderInterop::LightData lights {};
		for (size_t i = 0; i < m_PointLights.size(); i++)
		{
			const PointLightData& light = m_PointLights[i];
			lights.PointLights[i].PositionRange = glm::vec4(ToRelative(light.Position), std::max(light.Range, 0.01f));
			lights.PointLights[i].ColorIntensity = glm::vec4(light.Color, light.Intensity);
		}
		for (size_t i = 0; i < m_SpotLights.size(); i++)
		{
			const SpotLightData& light = m_SpotLights[i];
			const float outer = std::clamp(light.OuterAngle, 0.001f, glm::half_pi<float>() - 0.001f);
			const float inner = std::clamp(light.InnerAngle, 0.0f, outer);
			lights.SpotLights[i].PositionRange = glm::vec4(ToRelative(light.Position), std::max(light.Range, 0.01f));
			lights.SpotLights[i].DirectionCosOuter = glm::vec4(glm::normalize(light.Direction), std::cos(outer));
			lights.SpotLights[i].ColorIntensity = glm::vec4(light.Color, light.Intensity);
			lights.SpotLights[i].Params = glm::vec4(std::cos(inner), 0.0f, 0.0f, 0.0f);
		}
		for (size_t i = 0; i < m_AreaLights.size(); i++)
		{
			const AreaLightData& light = m_AreaLights[i];
			const AreaLightGeometry& shape = light.Geometry;
			ShaderInterop::AreaLight& out = lights.AreaLights[i];
			out.PositionRange = glm::vec4(ToRelative(shape.Center), std::max(light.Range, 0.01f));
			out.RightShape = glm::vec4(shape.Right, static_cast<float>(shape.Shape));
			out.UpTwoSided = glm::vec4(shape.Up, shape.TwoSided ? 1.0f : 0.0f);
			out.ColorRadiance = glm::vec4(light.Color, std::max(light.Intensity, 0.0f) / std::max(AreaLighting::EmittingArea(shape), 1e-6f));
			out.Size = glm::vec4(shape.Width, shape.Height, shape.Radius, shape.Length);
			out.Shadow = glm::vec4(-1.0f, 0.0f, 0.0f, 0.0f);
		}
		PlaceAreaShadows(lights);
		commandList->writeBuffer(m_LightBuffer, &lights, sizeof(lights));
		ShaderInterop::AreaShadowData areaShadows {};
		for (const AreaShadowFace& face : m_AreaShadowFaces)
			areaShadows.FaceViewProjection[face.Layer] = face.ViewProjection;
		commandList->writeBuffer(m_AreaShadowBuffer, &areaShadows, sizeof(areaShadows));
		UploadGIVolumes(commandList);
		UploadReflectionProbes(commandList);

		m_Statistics.PointLights = static_cast<uint32_t>(m_PointLights.size());
		m_Statistics.SpotLights = static_cast<uint32_t>(m_SpotLights.size());
		m_Statistics.AreaLights = static_cast<uint32_t>(m_AreaLights.size());
	}

	void SceneRenderer::PlaceAreaShadows(ShaderInterop::LightData& lights)
	{
		m_AreaShadowFaces.clear();
		m_Statistics.ShadowedAreaLights = 0;
		if (!m_Settings.ShadowsEnabled || !m_AreaShadowMap)
			return;

		// The nearest lights that cast shadows get them.
		std::vector<size_t> casting;
		for (size_t i = 0; i < m_AreaLights.size(); i++)
			if (m_AreaLights[i].CastShadows && m_AreaLights[i].Intensity > 0.0f)
				casting.push_back(i);
		const glm::vec3 eye = m_Camera.Position;
		std::sort(casting.begin(), casting.end(), [this, &eye](size_t a, size_t b)
		{
			return glm::distance(m_AreaLights[a].Geometry.Center, eye) < glm::distance(m_AreaLights[b].Geometry.Center, eye);
		});
		if (casting.size() > ShaderInterop::MaxShadowedAreaLights)
			casting.resize(ShaderInterop::MaxShadowedAreaLights);

		// Six faces round the light's center, each 1.6 times as wide as a cube's so a soft shadow's samples
		// near its edge stay on it (AreaLights.glsl keeps them within that margin). World-aligned, in the order the shader picks them by: +X, -X, +Y, -Y, +Z, -Z.
		constexpr float tanHalf = 1.6f;
		const glm::vec3 directions[6] = { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 } };
		const glm::vec3 ups[6] = { { 0, 1, 0 }, { 0, 1, 0 }, { 0, 0, -1 }, { 0, 0, 1 }, { 0, 1, 0 }, { 0, 1, 0 } };
		for (uint32_t slot = 0; slot < casting.size(); slot++)
		{
			const size_t index = casting[slot];
			const AreaLightData& light = m_AreaLights[index];
			const AreaLightGeometry& shape = light.Geometry;
			const float range = std::max(light.Range, 0.1f);
			const float nearPlane = std::min(0.05f, range * 0.1f);
			const glm::mat4 projection = glm::perspective(2.0f * std::atan(tanHalf), 1.0f, nearPlane, range);
			const glm::vec3 center = ToRelative(shape.Center);
			const glm::vec3 front = glm::cross(shape.Up, shape.Right);
			const bool oneSided = !shape.TwoSided && (shape.Shape == AreaLightShape::Rectangle || shape.Shape == AreaLightShape::Disk);
			for (uint32_t face = 0; face < 6; face++)
			{
				// A face wholly behind a one-sided light has nothing it lights.
				if (oneSided && glm::dot(directions[face], front) < -0.8f)
					continue;
				AreaShadowFace& out = m_AreaShadowFaces.emplace_back();
				out.Layer = slot * 6 + face;
				out.ViewProjection = projection * glm::lookAt(center, center + directions[face], ups[face]);
			}
			lights.AreaLights[index].Shadow = glm::vec4(static_cast<float>(slot * 6), tanHalf, projection[2][2], projection[3][2]);
		}
		m_Statistics.ShadowedAreaLights = static_cast<uint32_t>(casting.size());
	}

	void SceneRenderer::RenderAreaShadows(nvrhi::ICommandList* commandList)
	{
		if (m_AreaShadowFaces.empty())
			return;
		const uint32_t size = m_AreaShadowMap->getDesc().width;
		for (const AreaShadowFace& face : m_AreaShadowFaces)
		{
			commandList->clearDepthStencilTexture(m_AreaShadowMap, nvrhi::TextureSubresourceSet(0, 1, face.Layer, 1), true, 1.0f, false, 0);
			for (const DrawBatch& batch : face.Batches)
			{
				const DrawCommand& draw = face.Casters[batch.First];
				const Submesh& submesh = draw.MeshPtr->GetSubmeshes()[draw.SubmeshIndex];

				nvrhi::GraphicsState state;
				state.pipeline = GetShadowPipeline(draw);
				state.framebuffer = m_AreaShadowFramebuffers[face.Layer];
				state.viewport.addViewportAndScissorRect(nvrhi::Viewport(static_cast<float>(size), static_cast<float>(size)));
				state.bindings = { m_ShadowSet, draw.MaterialPtr->Prepare(commandList) };
				state.vertexBuffers = { nvrhi::VertexBufferBinding().setBuffer(draw.MeshPtr->GetVertexBuffer()).setSlot(0).setOffset(0) };
				if (draw.Skinned)
				{
					state.bindings.push_back(m_SkinSet);
					state.vertexBuffers.push_back(nvrhi::VertexBufferBinding().setBuffer(draw.MeshPtr->GetSkinVertexBuffer()).setSlot(1).setOffset(0));
				}
				else
				{
					state.vertexBuffers.push_back(nvrhi::VertexBufferBinding().setBuffer(m_InstanceBuffer).setSlot(1).setOffset(0));
				}
				state.bindings.push_back(draw.MeshPtr->GetUVMapsBindingSet());
				state.indexBuffer = nvrhi::IndexBufferBinding().setBuffer(draw.MeshPtr->GetIndexBuffer()).setFormat(nvrhi::Format::R32_UINT).setOffset(0);
				commandList->setGraphicsState(state);

				ShaderInterop::ShadowData push {};
				push.LightViewProjection = face.ViewProjection;
				push.Skin.x = draw.Skinned ? draw.JointOffset : 0;
				push.CustomShaderParams = m_FrameData.CustomShaderParams;
				commandList->setPushConstants(&push, sizeof(push));

				nvrhi::DrawArguments args;
				draw.GetIndexRange(args.startIndexLocation, args.vertexCount);
				args.instanceCount = batch.Count;
				args.startVertexLocation = submesh.BaseVertex;
				args.startInstanceLocation = draw.Skinned ? 0 : batch.FirstInstance;
				commandList->drawIndexed(args);
				m_Statistics.ShadowDrawCalls++;
			}
		}
	}

	void SceneRenderer::SetGpuTimingName(const char* name)
	{
		if (name)
			m_GpuTimer = CreateScope<GpuTimer>(name);
		else
			m_GpuTimer.reset();
	}

	void SceneRenderer::EndScene()
	{
		// The CPU side: recording and submitting the passes. GPU time is not part of it.
		BW_PROFILE_SCOPE("Render Passes");
		BW_CORE_ASSERT(m_InScene, "EndScene called without BeginScene");
		m_InScene = false;

		if (m_CaptureMode)
		{
			// A probe sees the light as it falls: nothing drawn over it or smoothed across frames.
			m_Settings.SSAOEnabled = false;
			m_Settings.BloomEnabled = false;
			m_Settings.TAAEnabled = false;
			m_Settings.FXAAEnabled = false;
			m_Settings.SSREnabled = false;
			m_Settings.ContactShadowsEnabled = false;
			m_Settings.FogEnabled = false;
			m_Settings.RenderScale = 1.0f;
			m_Settings.ShowGrid = false;
			m_Settings.ShowSelectionOutline = false;
			m_Settings.ShowSelectionGlow = false;
			m_Settings.ShowUI = false;
			m_Settings.ShowScreenEffects = false;
		}

		const bool decalAtlasMade = PrepareDecals();
		const bool giTexturesMade = UpdateGIProbeTextures();
		const bool reflectionCubesMade = UpdateReflectionProbeCubes();

		// React to settings that require new GPU resources.
		const bool shadowResize = !m_ShadowMap || m_Settings.ShadowMapSize != m_AppliedSettings.ShadowMapSize
			|| m_Settings.CascadeCount != m_AppliedSettings.CascadeCount;
		const bool ssaoResize = m_Settings.SSAOHalfResolution != m_AppliedSettings.SSAOHalfResolution
			|| m_Settings.RenderScale != m_AppliedSettings.RenderScale;
		const bool environmentChanged = m_Environment.EnvironmentMap != m_BoundEnvironment;
		// The area lights' shadow map is made the first time one casts shadows.
		const bool areaShadowsWanted = m_Settings.ShadowsEnabled
			&& std::any_of(m_AreaLights.begin(), m_AreaLights.end(), [](const AreaLightData& light) { return light.CastShadows; });
		const bool areaShadowResize = areaShadowsWanted
			&& (!m_AreaShadowMap || m_AreaShadowMap->getDesc().width != std::clamp(m_Settings.AreaShadowMapSize, 128u, 2048u));
		if (m_TargetsDirty || shadowResize || ssaoResize || environmentChanged || decalAtlasMade || areaShadowResize || giTexturesMade || reflectionCubesMade || !m_SceneSet)
		{
			Renderer::GetDevice()->waitForIdle();
			if (m_TargetsDirty || ssaoResize || !m_DepthTexture)
				CreateRenderTargets();
			if (shadowResize)
				CreateShadowMap();
			if (areaShadowResize)
				CreateAreaShadowMap();
			m_BoundEnvironment = m_Environment.EnvironmentMap;
			CreateBindingSets();
			m_TargetsDirty = false;
			m_AppliedSettings = m_Settings;
		}

		// Frustum culling and sorting.
		const FrustumPlanes frustum(m_Camera.Projection * m_Camera.View);
		auto culled = [&frustum](const DrawCommand& draw) { return !frustum.Intersects(draw.Bounds); };

		m_ShadowCasters.clear();
		for (const DrawCommand& draw : m_OpaqueDraws)
		{
			if (draw.CastShadows)
				m_ShadowCasters.push_back(draw);
		}
		// Each draw is tested on the job system; the ones in view are then kept in order.
		const auto cull = [](std::vector<DrawCommand>& draws, const auto& leaveOut)
		{
			std::vector<uint8_t> outside(draws.size());
			JobSystem::ParallelFor(draws.size(), 4096, [&](size_t begin, size_t end)
			{
				for (size_t i = begin; i < end; i++)
					outside[i] = leaveOut(draws[i]) ? 1 : 0;
			});
			size_t kept = 0;
			for (size_t i = 0; i < draws.size(); i++)
			{
				if (!outside[i])
				{
					if (kept != i)
						draws[kept] = std::move(draws[i]);
					kept++;
				}
			}
			draws.resize(kept);
		};
		cull(m_OpaqueDraws, culled);
		cull(m_TransparentDraws, culled);
		// Then what the biggest opaque things in view hide, transparent draws too.
		// On a GPU that snaps triangles coarser than the buffer's edge margin, nothing is hidden.
		if (m_Settings.OcclusionCulling && OcclusionBuffer::SupportsSubpixelBits(Renderer::GetRenderDevice().GetSubpixelPrecisionBits())
			&& BuildOcclusionBuffer())
		{
			const size_t before = m_OpaqueDraws.size() + m_TransparentDraws.size();
			const auto hidden = [this](const DrawCommand& draw)
			{
				// What a custom vertex() moves isn't where its triangles say: never hidden on their account.
				if (draw.MovedByShader)
					return false;
				// Bounds are in world space and the buffer is relative to the camera; the subtraction
				// rounds, so the box grows by more than it could move.
				AABB box(ToRelative(draw.Bounds.Min), ToRelative(draw.Bounds.Max));
				const glm::vec3 reach = glm::max(glm::abs(draw.Bounds.Min), glm::abs(draw.Bounds.Max));
				const float rounding = std::max({ reach.x, reach.y, reach.z, 1.0f }) * 1e-6f;
				box.Min -= glm::vec3(rounding);
				box.Max += glm::vec3(rounding);
				return m_Occlusion->IsOccluded(box);
			};
			cull(m_OpaqueDraws, hidden);
			cull(m_TransparentDraws, hidden);
			m_Statistics.OccludedDraws = static_cast<uint32_t>(before - m_OpaqueDraws.size() - m_TransparentDraws.size());
		}

		// Copies of the same submesh with the same material end up side by side, so they draw as one
		// instanced batch; near to far after that. Shadows don't cull faces, so winding doesn't split them.
		auto batchOrder = [](const DrawCommand& a, const DrawCommand& b, bool byWinding)
		{
			if (a.MaterialPtr != b.MaterialPtr) return a.MaterialPtr < b.MaterialPtr;
			if (a.MeshPtr != b.MeshPtr) return a.MeshPtr < b.MeshPtr;
			if (a.SubmeshIndex != b.SubmeshIndex) return a.SubmeshIndex < b.SubmeshIndex;
			if (a.Lod != b.Lod) return a.Lod < b.Lod;
			if (a.Skinned != b.Skinned) return b.Skinned;
			if (byWinding && a.Mirrored != b.Mirrored) return b.Mirrored;
			return a.SortKey < b.SortKey;
		};
		std::sort(m_OpaqueDraws.begin(), m_OpaqueDraws.end(), [&](const DrawCommand& a, const DrawCommand& b) { return batchOrder(a, b, true); });
		std::sort(m_ShadowCasters.begin(), m_ShadowCasters.end(), [&](const DrawCommand& a, const DrawCommand& b) { return batchOrder(a, b, false); });
		std::sort(m_TransparentDraws.begin(), m_TransparentDraws.end(), [](const DrawCommand& a, const DrawCommand& b)
		{
			return a.SortKey > b.SortKey;
		});

		nvrhi::ICommandList* commandList = m_CommandList;
		commandList->open();
		if (m_GpuTimer)
			m_GpuTimer->Begin(commandList);
		// Times one pass on the GPU, when this renderer is timed.
		const auto timed = [this, commandList](const char* name, const auto& pass)
		{
			if (m_GpuTimer)
				m_GpuTimer->BeginScope(commandList, name);
			pass();
			if (m_GpuTimer)
				m_GpuTimer->EndScope(commandList);
		};

		// Material constants and binding sets are refreshed up front.
		timed("Uploads", [&]
		{
			for (const auto* draws : { &m_OpaqueDraws, &m_TransparentDraws, &m_ShadowCasters })
			{
				for (const DrawCommand& draw : *draws)
					draw.MaterialPtr->Prepare(commandList);
			}
			PruneCustomPipelines();
			UpdateFrameConstants(commandList);
			BuildInstanceBatches();		// After UpdateFrameConstants, which places the shadow cascades
			UploadInstances(commandList);
			UploadJointMatrices(commandList);
			UploadDecals(commandList);
		});

		timed("Shadows", [&] { RenderShadows(commandList); });
		timed("Area Light Shadows", [&] { RenderAreaShadows(commandList); });
		timed("Depth Prepass", [&] { RenderPrepass(commandList); });
		timed("Ambient Occlusion", [&] { RenderSSAO(commandList); });
		timed("Contact Shadows", [&] { RenderContactShadows(commandList); });
		timed("Opaque", [&] { RenderOpaque(commandList); });
		timed("Sky", [&] { RenderSkybox(commandList); });
		timed("Reflections", [&] { RenderReflections(commandList); });
		timed("Transparent", [&] { RenderTransparent(commandList); });
		timed("Particles", [&] { RenderParticles(commandList); });
		timed("TAA", [&] { RenderTemporalResolve(commandList); });
		timed("Upscale", [&] { RenderUpscale(commandList); });
		timed("Bloom", [&] { RenderBloom(commandList); });
		timed("Tone Mapping", [&] { RenderTonemap(commandList); });
		timed("Sprites", [&] { RenderSprites(commandList); });
		timed("Text", [&] { RenderText(commandList); });
		timed("Screen Effects", [&] { RenderScreenEffects(commandList); });
		timed("Overlays", [&] { RenderOverlays(commandList); });
		timed("Game UI", [&] { RenderUI(commandList); });
		timed("Color Filter", [&] { RenderColorFilter(commandList); });
		timed("Selection Outline", [&] { RenderSelectionOutline(commandList); });

		if (m_GpuTimer)
			m_GpuTimer->End(commandList);
		commandList->close();
		Renderer::GetDevice()->executeCommandList(commandList);

		if (m_TemporalActive)
		{
			m_PreviousViewProjection = glm::dmat4(m_UnjitteredProjection) * glm::dmat4(m_Camera.View);
			m_HasPreviousViewProjection = true;
		}
	}

	void SceneRenderer::RenderShadows(nvrhi::ICommandList* commandList)
	{
		commandList->clearDepthStencilTexture(m_ShadowMap, nvrhi::AllSubresources, true, 1.0f, false, 0);
		const uint32_t size = m_ShadowMap->getDesc().width;
		for (size_t cascade = 0; cascade < m_CascadeBatches.size(); cascade++)
		{
			const std::vector<DrawCommand>& casters = m_CascadeCasters[cascade];
			for (const DrawBatch& batch : m_CascadeBatches[cascade])
			{
				const DrawCommand& draw = casters[batch.First];
				const Submesh& submesh = draw.MeshPtr->GetSubmeshes()[draw.SubmeshIndex];

				nvrhi::GraphicsState state;
				state.pipeline = GetShadowPipeline(draw);
				state.framebuffer = m_ShadowFramebuffers[cascade];
				state.viewport.addViewportAndScissorRect(nvrhi::Viewport(static_cast<float>(size), static_cast<float>(size)));
				state.bindings = { m_ShadowSet, draw.MaterialPtr->Prepare(commandList) };
				state.vertexBuffers = { nvrhi::VertexBufferBinding().setBuffer(draw.MeshPtr->GetVertexBuffer()).setSlot(0).setOffset(0) };
				if (draw.Skinned)
				{
					state.bindings.push_back(m_SkinSet);
					state.vertexBuffers.push_back(nvrhi::VertexBufferBinding().setBuffer(draw.MeshPtr->GetSkinVertexBuffer()).setSlot(1).setOffset(0));
				}
				else
				{
					state.vertexBuffers.push_back(nvrhi::VertexBufferBinding().setBuffer(m_InstanceBuffer).setSlot(1).setOffset(0));
				}
				state.bindings.push_back(draw.MeshPtr->GetUVMapsBindingSet());
				state.indexBuffer = nvrhi::IndexBufferBinding().setBuffer(draw.MeshPtr->GetIndexBuffer()).setFormat(nvrhi::Format::R32_UINT).setOffset(0);
				commandList->setGraphicsState(state);

				ShaderInterop::ShadowData push {};
				push.LightViewProjection = m_FrameData.CascadeViewProjection[cascade];
				push.Skin.x = draw.Skinned ? draw.JointOffset : 0;
				push.CustomShaderParams = m_FrameData.CustomShaderParams;
				commandList->setPushConstants(&push, sizeof(push));

				nvrhi::DrawArguments args;
				draw.GetIndexRange(args.startIndexLocation, args.vertexCount);
				args.instanceCount = batch.Count;
				args.startVertexLocation = submesh.BaseVertex;
				args.startInstanceLocation = draw.Skinned ? 0 : batch.FirstInstance;
				commandList->drawIndexed(args);
				m_Statistics.ShadowDrawCalls++;
			}
		}
	}

	void SceneRenderer::BuildBatches(const std::vector<DrawCommand>& draws, std::vector<DrawBatch>& batches, bool sameWinding)
	{
		batches.clear();
		for (uint32_t i = 0; i < static_cast<uint32_t>(draws.size()); i++)
		{
			const DrawCommand& draw = draws[i];
			const ShaderInterop::InstanceData instance { ToRelative(draw.Transform), glm::uvec4(draw.EntityID, 0u, 0u, 0u), ToRelative(draw.PreviousTransform) };
			if (!draw.Skinned && !batches.empty())
			{
				DrawBatch& last = batches.back();
				const DrawCommand& first = draws[last.First];
				if (!first.Skinned && first.MeshPtr == draw.MeshPtr && first.SubmeshIndex == draw.SubmeshIndex
					&& first.MaterialPtr == draw.MaterialPtr && first.Lod == draw.Lod && (!sameWinding || first.Mirrored == draw.Mirrored))
				{
					m_Instances.push_back(instance);
					last.Count++;
					continue;
				}
			}
			batches.push_back({ i, 1, static_cast<uint32_t>(m_Instances.size()) });
			if (!draw.Skinned)
				m_Instances.push_back(instance);
		}
	}

	void SceneRenderer::BuildInstanceBatches()
	{
		m_Instances.clear();
		BuildBatches(m_OpaqueDraws, m_OpaqueBatches, true);
		BuildBatches(m_TransparentDraws, m_TransparentBatches, true);

		// Each cascade draws the casters beside its frustum: only sideways culling, so casters in front of
		// the near plane still cast.
		const bool shadows = m_HasDirectionalLight && m_DirectionalLight.CastShadows && m_Settings.ShadowsEnabled;
		const size_t cascades = shadows ? m_ShadowFramebuffers.size() : 0;
		m_CascadeCasters.resize(cascades);
		m_CascadeBatches.resize(cascades);
		for (size_t cascade = 0; cascade < cascades; cascade++)
		{
			const FrustumPlanes cascadeFrustum(m_FrameData.CascadeViewProjection[cascade]);
			std::vector<DrawCommand>& casters = m_CascadeCasters[cascade];
			casters.clear();
			for (const DrawCommand& draw : m_ShadowCasters)
			{
				// The cascades are relative to the camera, as the copies they draw are.
				AABB bounds;
				bounds.Min = ToRelative(draw.Bounds.Min);
				bounds.Max = ToRelative(draw.Bounds.Max);
				bool outside = false;
				for (int plane = 0; plane < 4 && !outside; plane++)
				{
					const glm::vec4& p = cascadeFrustum.Planes[plane];
					const glm::vec3 positive(p.x >= 0 ? bounds.Max.x : bounds.Min.x, p.y >= 0 ? bounds.Max.y : bounds.Min.y, p.z >= 0 ? bounds.Max.z : bounds.Min.z);
					outside = glm::dot(glm::vec3(p), positive) + p.w < 0.0f;
				}
				if (!outside)
					casters.push_back(draw);
			}
			BuildBatches(casters, m_CascadeBatches[cascade], false);
		}

		// Each area light shadow face draws the casters in its view.
		for (AreaShadowFace& face : m_AreaShadowFaces)
		{
			const FrustumPlanes faceFrustum(face.ViewProjection);
			face.Casters.clear();
			for (const DrawCommand& draw : m_ShadowCasters)
			{
				if (faceFrustum.Intersects(AABB(ToRelative(draw.Bounds.Min), ToRelative(draw.Bounds.Max))))
					face.Casters.push_back(draw);
			}
			BuildBatches(face.Casters, face.Batches, false);
		}
	}

	void SceneRenderer::UploadInstances(nvrhi::ICommandList* commandList)
	{
		// Room for this frame's copies (at least one, so a static draw always has a stream), growing by
		// doubling so a growing city doesn't make a new buffer every frame.
		const size_t needed = std::max<size_t>(m_Instances.size(), 1);
		const size_t capacity = m_InstanceBuffer ? m_InstanceBuffer->getDesc().byteSize / sizeof(ShaderInterop::InstanceData) : 0;
		if (needed > capacity)
		{
			size_t newCapacity = std::max<size_t>(capacity, 1024);
			while (newCapacity < needed)
				newCapacity *= 2;
			nvrhi::BufferDesc desc;
			desc.byteSize = newCapacity * sizeof(ShaderInterop::InstanceData);
			desc.isVertexBuffer = true;
			desc.debugName = "MeshInstances";
			desc.initialState = nvrhi::ResourceStates::VertexBuffer;
			desc.keepInitialState = true;
			m_InstanceBuffer = Renderer::GetDevice()->createBuffer(desc);
		}
		if (!m_Instances.empty())
			commandList->writeBuffer(m_InstanceBuffer, m_Instances.data(), m_Instances.size() * sizeof(ShaderInterop::InstanceData));
	}

	void SceneRenderer::UploadJointMatrices(nvrhi::ICommandList* commandList)
	{
		// Room for this frame's matrices (at least one, so the binding set always has a buffer), growing
		// by doubling so a growing crowd doesn't make a new buffer every frame.
		const size_t needed = std::max<size_t>(m_JointMatrices.size(), 1);
		const size_t capacity = m_JointBuffer ? m_JointBuffer->getDesc().byteSize / sizeof(glm::mat4) : 0;
		if (needed > capacity)
		{
			size_t newCapacity = std::max<size_t>(capacity, 256);
			while (newCapacity < needed)
				newCapacity *= 2;
			nvrhi::BufferDesc desc;
			desc.byteSize = newCapacity * sizeof(glm::mat4);
			desc.structStride = sizeof(glm::mat4);
			desc.debugName = "JointMatrices";
			desc.initialState = nvrhi::ResourceStates::ShaderResource;
			desc.keepInitialState = true;
			nvrhi::IDevice* device = Renderer::GetDevice();
			m_JointBuffer = device->createBuffer(desc);
			nvrhi::BindingSetDesc setDesc;
			setDesc.addItem(nvrhi::BindingSetItem::StructuredBuffer_SRV(0, m_JointBuffer));
			m_SkinSet = device->createBindingSet(setDesc, Renderer::GetSkinBindingLayout());
		}
		if (!m_JointMatrices.empty())
		{
			for (glm::mat4& joint : m_JointMatrices)
				joint = ToRelative(joint);
			commandList->writeBuffer(m_JointBuffer, m_JointMatrices.data(), m_JointMatrices.size() * sizeof(glm::mat4));
		}
	}

	bool SceneRenderer::MeshPassPipelines::IsComplete() const
	{
		for (const auto& skinned : Pipelines)
			for (const auto& sided : skinned)
				for (const nvrhi::GraphicsPipelineHandle& pipeline : sided)
					if (!pipeline)
						return false;
		return true;
	}

	nvrhi::GraphicsPipelineHandle SceneRenderer::CreateMeshPipeline(nvrhi::IShader* vs, nvrhi::IShader* ps, bool skinned, nvrhi::IBindingLayout* passLayout,
		const nvrhi::FramebufferInfo& info, const nvrhi::RenderState& state) const
	{
		nvrhi::GraphicsPipelineDesc desc;
		desc.VS = vs;
		desc.PS = ps;
		desc.inputLayout = skinned ? m_SkinnedMeshInputLayout : m_MeshInputLayout;
		desc.primType = nvrhi::PrimitiveType::TriangleList;
		desc.bindingLayouts = { passLayout, Renderer::GetMaterialBindingLayout() };
		if (skinned)
			desc.bindingLayouts.push_back(Renderer::GetSkinBindingLayout());
		desc.bindingLayouts.push_back(Renderer::GetMeshUVMapsBindingLayout());
		desc.renderState = state;
		return Renderer::GetDevice()->createGraphicsPipeline(desc, info);
	}

	SceneRenderer::MeshPassPipelines SceneRenderer::CreateMeshPass(nvrhi::IShader* staticVS, nvrhi::IShader* skinnedVS, nvrhi::IShader* ps,
		const nvrhi::FramebufferInfo& info, nvrhi::RenderState state) const
	{
		MeshPassPipelines pass;
		for (int skinned = 0; skinned < 2; skinned++)
			for (int doubleSided = 0; doubleSided < 2; doubleSided++)
				for (int mirrored = 0; mirrored < 2; mirrored++)
				{
					state.rasterState = MeshRasterState(doubleSided != 0, mirrored != 0);
					pass.Pipelines[skinned][doubleSided][mirrored] = CreateMeshPipeline(skinned ? skinnedVS : staticVS, ps, skinned != 0,
						Renderer::GetSceneBindingLayout(), info, state);
				}
		return pass;
	}

	SceneRenderer::CustomPipelines* SceneRenderer::FindCustomPipelines(const Ref<CustomShader>& shader)
	{
		// Materials draw with surface shaders only: one of another kind leaves them as they are.
		if (!shader || !shader->IsReady() || shader->GetKind() != CustomShaderKind::Surface)
			return nullptr;
		auto [found, added] = m_CustomPipelines.try_emplace(shader->GetID());
		if (added)
			found->second.Shader = shader;
		return found->second.Failed ? nullptr : &found->second;
	}

	nvrhi::IGraphicsPipeline* SceneRenderer::GetCustomPipeline(const Material& material, MeshPass pass, bool skinned, bool doubleSided, bool mirrored)
	{
		const Ref<CustomShader>& shader = material.GetShader();
		CustomPipelines* found = FindCustomPipelines(shader);
		if (!found)
			return nullptr;
		CustomPipelines& custom = *found;
		nvrhi::GraphicsPipelineHandle& pipeline = custom.Passes[static_cast<size_t>(pass)].Pipelines[skinned][doubleSided][mirrored];
		if (!pipeline)
		{
			nvrhi::RenderState state = pass == MeshPass::Prepass ? m_PrepassState : pass == MeshPass::Opaque ? m_OpaqueState : m_TransparentState;
			state.rasterState = MeshRasterState(doubleSided, mirrored);
			pipeline = CreateMeshPipeline(shader->GetShader(skinned ? CustomShaderStage::SkinnedVertex : CustomShaderStage::MeshVertex),
				shader->GetShader(pass == MeshPass::Prepass ? CustomShaderStage::Prepass : CustomShaderStage::Surface), skinned,
				Renderer::GetSceneBindingLayout(), pass == MeshPass::Prepass ? m_PrepassInfo : m_SurfaceInfo, state);
			if (!pipeline)
			{
				custom.Failed = true;
				BW_CORE_ERROR("The GPU couldn't make a pipeline for the custom shader '{}': its materials are drawn as they are", shader->GetPath());
				return nullptr;
			}
		}
		return pipeline;
	}

	nvrhi::IGraphicsPipeline* SceneRenderer::GetShadowPipeline(const DrawCommand& draw)
	{
		nvrhi::IGraphicsPipeline* plain = draw.Skinned ? m_ShadowSkinnedPipeline.Get() : m_ShadowPipeline.Get();
		const Ref<CustomShader>& shader = draw.MaterialPtr->GetShader();
		CustomPipelines* found = FindCustomPipelines(shader);
		if (!found)
			return plain;
		CustomPipelines& custom = *found;
		nvrhi::GraphicsPipelineHandle& pipeline = custom.Shadow[draw.Skinned ? 1 : 0];
		if (!pipeline)
		{
			pipeline = CreateMeshPipeline(shader->GetShader(draw.Skinned ? CustomShaderStage::ShadowSkinnedVertex : CustomShaderStage::ShadowVertex),
				shader->GetShader(CustomShaderStage::Shadow), draw.Skinned, Renderer::GetShadowBindingLayout(),
				nvrhi::FramebufferInfo().setDepthFormat(c_DepthFormat), m_ShadowState);
			if (!pipeline)
			{
				custom.Failed = true;
				BW_CORE_ERROR("The GPU couldn't make a pipeline for the custom shader '{}': its materials are drawn as they are", shader->GetPath());
				return plain;
			}
		}
		return pipeline;
	}

	void SceneRenderer::PruneCustomPipelines()
	{
		// A shader nothing holds, or one that took on new code (a new ID), has no use for its pipelines.
		std::erase_if(m_CustomPipelines, [](const auto& entry)
		{
			const Ref<CustomShader> shader = entry.second.Shader.lock();
			return !shader || shader->GetID() != entry.first;
		});
		std::erase_if(m_SpriteShaderPipelines, [](const auto& entry)
		{
			const Ref<CustomShader> shader = entry.second.Shader.lock();
			return !shader || shader->GetID() != entry.first;
		});
		// Sprite settings no sprite has drawn with for a few frames (a value changed, or the sprite went).
		std::erase_if(m_SpriteShaderSets, [this](const auto& entry) { return entry.second.LastFrame + 3 < m_SpriteFrame; });
	}

	void SceneRenderer::DrawMeshes(nvrhi::ICommandList* commandList, const std::vector<DrawCommand>& draws, const std::vector<DrawBatch>& batches,
		nvrhi::IFramebuffer* framebuffer, const MeshPassPipelines& pipelines, MeshPass pass, bool lightingPass)
	{
		const nvrhi::Viewport viewport(static_cast<float>(m_RenderWidth), static_cast<float>(m_RenderHeight));
		for (const DrawBatch& batch : batches)
		{
			const DrawCommand& draw = draws[batch.First];
			const Submesh& submesh = draw.MeshPtr->GetSubmeshes()[draw.SubmeshIndex];
			const bool doubleSided = draw.MaterialPtr->GetProperties().DoubleSided;

			nvrhi::GraphicsState state;
			state.pipeline = pipelines.Get(draw.Skinned, doubleSided, draw.Mirrored);
			if (nvrhi::IGraphicsPipeline* custom = GetCustomPipeline(*draw.MaterialPtr, pass, draw.Skinned, doubleSided, draw.Mirrored))
				state.pipeline = custom;
			state.framebuffer = framebuffer;
			state.viewport.addViewportAndScissorRect(viewport);
			state.bindings = { m_SceneSet, draw.MaterialPtr->Prepare(commandList) };
			// A terrain chunk blends its layers where it's lit; elsewhere it's a plain mesh.
			if (lightingPass && draw.TerrainSet)
			{
				state.pipeline = m_TerrainPipelines[draw.Mirrored];
				state.bindings[1] = draw.TerrainSet;
			}
			state.vertexBuffers = { nvrhi::VertexBufferBinding().setBuffer(draw.MeshPtr->GetVertexBuffer()).setSlot(0).setOffset(0) };
			if (draw.Skinned)
			{
				state.bindings.push_back(m_SkinSet);
				state.vertexBuffers.push_back(nvrhi::VertexBufferBinding().setBuffer(draw.MeshPtr->GetSkinVertexBuffer()).setSlot(1).setOffset(0));
			}
			else
			{
				state.vertexBuffers.push_back(nvrhi::VertexBufferBinding().setBuffer(m_InstanceBuffer).setSlot(1).setOffset(0));
			}
			// Set 3: the mesh's UV maps after its first (the last set, after the skin's on skinned pipelines).
			state.bindings.push_back(draw.MeshPtr->GetUVMapsBindingSet());
			state.indexBuffer = nvrhi::IndexBufferBinding().setBuffer(draw.MeshPtr->GetIndexBuffer()).setFormat(nvrhi::Format::R32_UINT).setOffset(0);
			commandList->setGraphicsState(state);

			// A skinned draw's joint matrices are already in world space, and it takes its entity ID from
			// push constants; static copies read theirs from the instance stream and leave them zero.
			ShaderInterop::ObjectData push {};
			if (draw.Skinned)
			{
				push.EntityID = draw.EntityID;
				push.JointOffset = draw.JointOffset;
				push.PreviousJointOffset = draw.PreviousJointOffset;
			}
			commandList->setPushConstants(&push, sizeof(push));

			nvrhi::DrawArguments args;
			draw.GetIndexRange(args.startIndexLocation, args.vertexCount);
			args.instanceCount = batch.Count;
			args.startVertexLocation = submesh.BaseVertex;
			args.startInstanceLocation = draw.Skinned ? 0 : batch.FirstInstance;
			commandList->drawIndexed(args);

			m_Statistics.DrawCalls++;
			m_Statistics.Triangles += args.vertexCount / 3 * batch.Count;
		}
	}

	void SceneRenderer::DrawFullscreen(nvrhi::ICommandList* commandList, nvrhi::IGraphicsPipeline* pipeline, nvrhi::IFramebuffer* framebuffer,
		nvrhi::IBindingSet* bindingSet, uint32_t width, uint32_t height)
	{
		nvrhi::GraphicsState state;
		state.pipeline = pipeline;
		state.framebuffer = framebuffer;
		state.viewport.addViewportAndScissorRect(nvrhi::Viewport(static_cast<float>(width), static_cast<float>(height)));
		state.bindings = { bindingSet };
		commandList->setGraphicsState(state);
		commandList->draw(nvrhi::DrawArguments().setVertexCount(3));
	}

	void SceneRenderer::RenderPrepass(nvrhi::ICommandList* commandList)
	{
		commandList->clearDepthStencilTexture(m_DepthTexture, nvrhi::AllSubresources, true, 1.0f, false, 0);
		commandList->clearTextureFloat(m_NormalTexture, nvrhi::AllSubresources, nvrhi::Color(0.5f, 0.5f, 1.0f, 0.0f));
		commandList->clearTextureUInt(m_EntityIDTexture, nvrhi::AllSubresources, 0);
		commandList->clearTextureFloat(m_MotionTexture, nvrhi::AllSubresources, nvrhi::Color(c_NoMotion));
		DrawMeshes(commandList, m_OpaqueDraws, m_OpaqueBatches, m_PrepassFramebuffer, m_PrepassPipelines, MeshPass::Prepass);
	}

	SceneRenderer::FogShaderParams SceneRenderer::GetFogShaderParams() const
	{
		FogShaderParams fog;
		const auto finite = [](float value, float fallback) { return std::isfinite(value) ? value : fallback; };
		const float density = m_Settings.FogEnabled ? std::clamp(finite(m_Settings.FogDensity, 0.0f), 0.0f, 10.0f) : 0.0f;
		fog.Color = glm::vec4(glm::max(m_Settings.FogColor, glm::vec3(0.0f)), density);
		fog.Params = glm::vec4(std::max(finite(m_Settings.FogStart, 0.0f), 0.0f), finite(m_Settings.FogHeight, 0.0f),
			std::clamp(finite(m_Settings.FogHeightFalloff, 0.0f), 0.0f, 10.0f), m_RenderOrigin.y);
		fog.Params2 = glm::vec4(std::max(finite(m_Settings.FogSunScatter, 0.0f), 0.0f), std::clamp(finite(m_Settings.FogMaxOpacity, 1.0f), 0.0f, 1.0f),
			std::clamp(finite(m_Settings.FogSky, 1.0f), 0.0f, 1.0f), 0.0f);
		return fog;
	}

	bool SceneRenderer::UseContactShadows() const
	{
		return m_Settings.ContactShadowsEnabled && m_HasDirectionalLight && m_DirectionalLight.CastShadows && m_Settings.ShadowsEnabled
			&& m_DirectionalLight.Intensity > 0.0f;
	}

	void SceneRenderer::RenderContactShadows(nvrhi::ICommandList* commandList)
	{
		// Off, the surfaces don't read it (CameraParams.w), so nothing is drawn.
		if (!UseContactShadows())
			return;
		const glm::vec3 towardSun = -glm::vec3(m_RelativeView * glm::vec4(m_DirectionalLight.Direction, 0.0f));
		const float length = glm::length(towardSun);
		if (!(length > 1e-6f))
		{
			commandList->clearTextureFloat(m_ContactShadowTexture, nvrhi::AllSubresources, nvrhi::Color(1.0f));
			return;
		}

		ContactShadowConstants constants;
		constants.Projection = m_Camera.Projection;
		constants.InverseProjection = glm::inverse(m_Camera.Projection);
		constants.LightDirection = glm::vec4(towardSun / length, std::clamp(m_Settings.ContactShadowLength, 0.01f, 10.0f));
		constants.Params = glm::vec4(std::clamp(m_Settings.ContactShadowThickness, 0.001f, 10.0f),
			static_cast<float>(std::clamp(m_Settings.ContactShadowSteps, 4u, 64u)), std::clamp(m_Settings.ContactShadowStrength, 0.0f, 1.0f), 0.0f);
		constants.TargetSize = glm::vec4(static_cast<float>(m_RenderWidth), static_cast<float>(m_RenderHeight),
			1.0f / static_cast<float>(m_RenderWidth), 1.0f / static_cast<float>(m_RenderHeight));
		commandList->writeBuffer(m_ContactShadowConstants, &constants, sizeof(constants));
		DrawFullscreen(commandList, m_ContactShadowPipeline, m_ContactShadowFramebuffer, m_ContactShadowSet, m_RenderWidth, m_RenderHeight);

		// Each pixel starts its march at a different point, which leaves a fine grain: a small blur that
		// keeps to one surface (the SSAO blur) smooths it out.
		BlurConstants blur;
		blur.InverseProjection = constants.InverseProjection;
		blur.Direction = glm::vec4(constants.TargetSize.z, 0.0f, 16.0f, 0.0f);
		commandList->writeBuffer(m_ContactShadowBlurConstantsH, &blur, sizeof(blur));
		DrawFullscreen(commandList, m_SSAOBlurPipeline, m_ContactShadowBlurFramebuffer, m_ContactShadowBlurSetH, m_RenderWidth, m_RenderHeight);
		blur.Direction = glm::vec4(0.0f, constants.TargetSize.w, 16.0f, 0.0f);
		commandList->writeBuffer(m_ContactShadowBlurConstantsV, &blur, sizeof(blur));
		DrawFullscreen(commandList, m_SSAOBlurPipeline, m_ContactShadowFramebuffer, m_ContactShadowBlurSetV, m_RenderWidth, m_RenderHeight);
	}

	void SceneRenderer::RenderReflections(nvrhi::ICommandList* commandList)
	{
		if (!m_Settings.SSREnabled)
			return;
		ReflectionConstants constants;
		constants.Projection = m_Camera.Projection;
		constants.InverseProjection = glm::inverse(m_Camera.Projection);
		constants.TargetSize = glm::vec4(static_cast<float>(m_RenderWidth), static_cast<float>(m_RenderHeight),
			1.0f / static_cast<float>(m_RenderWidth), 1.0f / static_cast<float>(m_RenderHeight));
		const auto finite = [](float value, float fallback) { return std::isfinite(value) ? value : fallback; };
		constants.Params = glm::vec4(std::clamp(finite(m_Settings.SSRMaxRoughness, 0.5f), 0.0f, 1.0f),
			std::clamp(finite(m_Settings.SSRMaxDistance, 50.0f), 0.1f, 10000.0f), std::clamp(finite(m_Settings.SSRThickness, 0.5f), 0.001f, 100.0f),
			static_cast<float>(std::clamp(m_Settings.SSRSteps, 8u, 256u)));
		// With TAA, each frame starts its rays at a different point, which the blend smooths into a finer
		// march; without it, the same each frame so a still picture stays still.
		const float offset = m_TemporalActive ? static_cast<float>(m_TemporalFrame % 8) * 0.618034f : 0.0f;
		constants.Params2 = glm::vec4(offset - std::floor(offset), std::clamp(finite(m_Settings.SSRStrength, 1.0f), 0.0f, 1.0f), 0.0f, 0.0f);
		commandList->writeBuffer(m_ReflectionConstants, &constants, sizeof(constants));
		DrawFullscreen(commandList, m_ReflectionPipeline, m_ReflectionFramebuffer, m_ReflectionSet, m_RenderWidth, m_RenderHeight);
		DrawFullscreen(commandList, m_ReflectionCompositePipeline, m_HDRFramebuffer, m_ReflectionCompositeSet, m_RenderWidth, m_RenderHeight);
	}

	void SceneRenderer::RenderTemporalResolve(nvrhi::ICommandList* commandList)
	{
		if (!m_TemporalActive)
		{
			m_TemporalHistoryValid = false;
			return;
		}
		TemporalConstants constants;
		constants.InverseViewProjection = glm::inverse(m_DisplayViewProjection);
		constants.PreviousViewProjection = m_FrameData.PreviousViewProjection;
		constants.TargetSize = glm::vec4(static_cast<float>(m_ViewportWidth), static_cast<float>(m_ViewportHeight),
			1.0f / static_cast<float>(m_ViewportWidth), 1.0f / static_cast<float>(m_ViewportHeight));
		// A tenth of each new frame goes in: about the last twenty frames show, and edges settle in a few.
		constants.Params = glm::vec4(m_TemporalHistoryValid ? 1.0f : 0.0f, 0.1f, 0.0f, 0.0f);
		constants.RenderSize = glm::vec4(static_cast<float>(m_RenderWidth), static_cast<float>(m_RenderHeight),
			1.0f / static_cast<float>(m_RenderWidth), 1.0f / static_cast<float>(m_RenderHeight));
		// The upscaling blend weighs this frame by exp(-2 d^2), d being how far (in view pixels) the
		// nearest sample landed from the view pixel's middle; its average over the shifts, where d is
		// spread evenly up to half a render pixel each way, divides it out.
		const auto averageWeight = [](float halfSpan)
		{
			return std::sqrt(glm::pi<float>() / 2.0f) * std::erf(std::sqrt(2.0f) * halfSpan) / (2.0f * halfSpan);
		};
		const float halfX = 0.5f * static_cast<float>(m_ViewportWidth) / static_cast<float>(m_RenderWidth);
		const float halfY = 0.5f * static_cast<float>(m_ViewportHeight) / static_cast<float>(m_RenderHeight);
		constants.Shift = glm::vec4(m_TemporalShift, m_Upscaling ? 1.0f : 0.0f, 1.0f / (averageWeight(halfX) * averageWeight(halfY)));
		commandList->writeBuffer(m_TemporalConstants, &constants, sizeof(constants));
		DrawFullscreen(commandList, m_TemporalPipeline, m_TemporalFramebuffers[m_TemporalWrite], m_TemporalSets[m_TemporalWrite], m_ViewportWidth, m_ViewportHeight);
		// The blended frame goes on to bloom and tone mapping, and is next frame's history.
		commandList->copyTexture(m_DisplayHDRTexture, nvrhi::TextureSlice(), m_TemporalHistory[m_TemporalWrite], nvrhi::TextureSlice());
		m_TemporalWrite ^= 1u;
		m_TemporalHistoryValid = true;
	}

	void SceneRenderer::RenderUpscale(nvrhi::ICommandList* commandList)
	{
		if (!m_Upscaling)
			return;
		UpscaleConstants constants;
		constants.SourceSize = glm::vec4(static_cast<float>(m_RenderWidth), static_cast<float>(m_RenderHeight),
			1.0f / static_cast<float>(m_RenderWidth), 1.0f / static_cast<float>(m_RenderHeight));
		commandList->writeBuffer(m_UpscaleConstants, &constants, sizeof(constants));
		// TAA already brought the picture up to size.
		if (!m_TemporalActive)
			DrawFullscreen(commandList, m_UpscalePipeline, m_DisplayHDRFramebuffer, m_UpscaleSet, m_ViewportWidth, m_ViewportHeight);
		DrawFullscreen(commandList, m_DisplayCopyPipeline, m_DisplayCopyFramebuffer, m_DisplayCopySet, m_ViewportWidth, m_ViewportHeight);
	}

	void SceneRenderer::RenderSSAO(nvrhi::ICommandList* commandList)
	{
		if (!m_Settings.SSAOEnabled)
		{
			commandList->clearTextureFloat(m_SSAOTexture, nvrhi::AllSubresources, nvrhi::Color(1.0f));
			return;
		}

		SSAOConstants constants;
		constants.Projection = m_Camera.Projection;
		constants.InverseProjection = glm::inverse(m_Camera.Projection);
		constants.Params = glm::vec4(m_Settings.SSAORadius, m_Settings.SSAOBias, m_Settings.SSAOPower,
			static_cast<float>(std::clamp(m_Settings.SSAOSamples, 4u, 64u)));
		constants.TargetSize = glm::vec4(static_cast<float>(m_SSAOWidth), static_cast<float>(m_SSAOHeight),
			1.0f / static_cast<float>(m_SSAOWidth), 1.0f / static_cast<float>(m_SSAOHeight));
		commandList->writeBuffer(m_SSAOConstants, &constants, sizeof(constants));
		DrawFullscreen(commandList, m_SSAOPipeline, m_SSAOFramebuffer, m_SSAOSet, m_SSAOWidth, m_SSAOHeight);

		BlurConstants blur;
		blur.InverseProjection = constants.InverseProjection;
		blur.Direction = glm::vec4(1.0f / static_cast<float>(m_SSAOWidth), 0.0f, 8.0f, 0.0f);
		commandList->writeBuffer(m_SSAOBlurConstantsH, &blur, sizeof(blur));
		DrawFullscreen(commandList, m_SSAOBlurPipeline, m_SSAOBlurFramebuffer, m_SSAOBlurSetH, m_SSAOWidth, m_SSAOHeight);

		blur.Direction = glm::vec4(0.0f, 1.0f / static_cast<float>(m_SSAOHeight), 8.0f, 0.0f);
		commandList->writeBuffer(m_SSAOBlurConstantsV, &blur, sizeof(blur));
		DrawFullscreen(commandList, m_SSAOBlurPipeline, m_SSAOFramebuffer, m_SSAOBlurSetV, m_SSAOWidth, m_SSAOHeight);
	}

	void SceneRenderer::RenderOpaque(nvrhi::ICommandList* commandList)
	{
		commandList->clearTextureFloat(m_HDRTexture, nvrhi::AllSubresources, nvrhi::Color(0.0f, 0.0f, 0.0f, 1.0f));
		if (m_Settings.SSREnabled)
		{
			// Where nothing is drawn (the sky), no reflection; read only by the reflection passes.
			commandList->clearTextureFloat(m_EnvironmentReflectionTexture, nvrhi::AllSubresources, nvrhi::Color(0.0f, 0.0f, 0.0f, 1.0f));
			commandList->clearTextureFloat(m_ReflectionWeightTexture, nvrhi::AllSubresources, nvrhi::Color(0.0f));
		}
		DrawMeshes(commandList, m_OpaqueDraws, m_OpaqueBatches, m_SurfaceFramebuffer, m_OpaquePipelines, MeshPass::Opaque, true);
	}

	void SceneRenderer::RenderSkybox(nvrhi::ICommandList* commandList)
	{
		SkyConstants constants;
		// Only directions matter to the sky, so it uses the camera-relative view: worked out from the
		// world view, a direction far from the origin would lose its precision.
		constants.InverseViewProjection = glm::inverse(m_RelativeViewProjection);
		constants.CameraPosition = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
		constants.Params = glm::vec4(m_Environment.Intensity, m_Environment.Rotation, m_Environment.SkyboxBlur, m_BoundEnvironment ? 1.0f : 0.0f);
		constants.FallbackZenith = glm::vec4(0.09f, 0.11f, 0.15f, 1.0f);
		constants.FallbackHorizon = glm::vec4(0.20f, 0.22f, 0.25f, 1.0f);
		constants.FogColor = m_FrameData.FogColor;
		constants.FogParams = m_FrameData.FogParams;
		constants.FogParams2 = m_FrameData.FogParams2;
		constants.SunDirection = m_FrameData.DirectionalLightDirection;
		constants.SunColor = m_FrameData.DirectionalLightColor;
		commandList->writeBuffer(m_SkyConstants, &constants, sizeof(constants));
		DrawFullscreen(commandList, m_SkyboxPipeline, m_HDRFramebuffer, m_SkySet, m_RenderWidth, m_RenderHeight);
	}

	void SceneRenderer::RenderTransparent(nvrhi::ICommandList* commandList)
	{
		DrawMeshes(commandList, m_TransparentDraws, m_TransparentBatches, m_SurfaceFramebuffer, m_TransparentPipelines, MeshPass::Transparent);
	}

	void SceneRenderer::RenderBloom(nvrhi::ICommandList* commandList)
	{
		if (!m_Settings.BloomEnabled)
			return;

		for (size_t i = 0; i < m_BloomMips.size(); i++)
		{
			const nvrhi::TextureDesc& source = i == 0 ? m_HDRTexture->getDesc() : m_BloomMips[i - 1]->getDesc();
			const nvrhi::TextureDesc& target = m_BloomMips[i]->getDesc();
			BloomConstants constants;
			constants.SourceTexelSize = glm::vec4(1.0f / static_cast<float>(source.width), 1.0f / static_cast<float>(source.height), 0.0f, 0.0f);
			constants.Params = glm::vec4(i == 0 ? 1.0f : 0.0f, m_Settings.BloomThreshold, m_Settings.BloomKnee, 0.0f);
			commandList->writeBuffer(m_BloomConstants[i], &constants, sizeof(constants));
			DrawFullscreen(commandList, m_BloomDownsamplePipeline, m_BloomFramebuffers[i], m_BloomDownsampleSets[i], target.width, target.height);
		}

		for (size_t i = m_BloomMips.size() - 1; i > 0; i--)
		{
			const nvrhi::TextureDesc& source = m_BloomMips[i]->getDesc();
			const nvrhi::TextureDesc& target = m_BloomMips[i - 1]->getDesc();
			BloomConstants constants;
			constants.SourceTexelSize = glm::vec4(1.0f / static_cast<float>(source.width), 1.0f / static_cast<float>(source.height), 0.0f, 0.0f);
			constants.Params = glm::vec4(m_Settings.BloomRadius, 0.0f, 0.0f, 0.0f);
			commandList->writeBuffer(m_BloomConstants[c_MaxBloomMips + i], &constants, sizeof(constants));
			DrawFullscreen(commandList, m_BloomUpsamplePipeline, m_BloomFramebuffers[i - 1], m_BloomUpsampleSets[i], target.width, target.height);
		}
	}

	void SceneRenderer::RenderTonemap(nvrhi::ICommandList* commandList)
	{
		TonemapConstants tonemap;
		tonemap.Params = glm::vec4(m_Settings.Exposure, m_Settings.BloomIntensity, static_cast<float>(m_Settings.ToneMapper), m_Settings.Vignette);
		// Sharpened when TAA is on or the picture was drawn smaller, which both soften it.
		const float sharpness = std::isfinite(m_Settings.Sharpness) ? std::clamp(m_Settings.Sharpness, 0.0f, 1.0f) : 0.0f;
		tonemap.Params2 = glm::vec4(m_Settings.BloomEnabled ? 1.0f : 0.0f, m_TemporalActive || m_Upscaling ? sharpness : 0.0f, 0.0f, 0.0f);
		tonemap.Highlights = glm::vec4(0.0f);
		if (m_DisplayOutput.HDR)
		{
			const HDR::HighlightCurve curve = HDR::ComputeHighlightCurve(static_cast<uint32_t>(m_Settings.ToneMapper),
				m_DisplayOutput.PeakNits, m_DisplayOutput.UINits);
			tonemap.Highlights = glm::vec4(curve.Knee, curve.KneeInput, curve.Slope, curve.Peak);
		}
		commandList->writeBuffer(m_TonemapConstants, &tonemap, sizeof(tonemap));
		DrawFullscreen(commandList, m_TonemapPipeline, m_LDRFramebuffer, m_TonemapSet, m_ViewportWidth, m_ViewportHeight);

		FXAAConstants fxaa;
		fxaa.TexelSize = glm::vec4(1.0f / static_cast<float>(m_ViewportWidth), 1.0f / static_cast<float>(m_ViewportHeight), 0.0f, 0.0f);
		fxaa.Params = glm::vec4(m_Settings.FXAAEnabled ? 1.0f : 0.0f, m_DisplayOutput.HDR ? 1.0f : 0.0f, 0.0f, 0.0f);
		commandList->writeBuffer(m_FXAAConstants, &fxaa, sizeof(fxaa));
		DrawFullscreen(commandList, m_FXAAPipeline, m_FinalFramebuffer, m_FXAASet, m_ViewportWidth, m_ViewportHeight);

		// The SDR copy: the same picture tone-mapped as for an SDR screen (no highlight curve), into its own
		// image. The LDR image is free again once FXAA has read it.
		m_DrawSDRCopy = m_KeepSDRImage && m_DisplayOutput.HDR;
		if (!m_DrawSDRCopy)
			return;
		if (!m_SDRTexture)
		{
			nvrhi::IDevice* device = Renderer::GetDevice();
			nvrhi::TextureDesc desc = m_FinalTexture->getDesc();
			desc.debugName = "SceneSDRCopy";
			m_SDRTexture = device->createTexture(desc);
			m_SDRFramebuffer = device->createFramebuffer(nvrhi::FramebufferDesc().addColorAttachment(m_SDRTexture));
			m_SDRDepthFramebuffer = device->createFramebuffer(nvrhi::FramebufferDesc().addColorAttachment(m_SDRTexture).setDepthAttachment(m_DisplayDepthTexture));
		}
		tonemap.Highlights = glm::vec4(0.0f);
		commandList->writeBuffer(m_TonemapConstants, &tonemap, sizeof(tonemap));
		DrawFullscreen(commandList, m_TonemapPipeline, m_LDRFramebuffer, m_TonemapSet, m_ViewportWidth, m_ViewportHeight);
		fxaa.Params.y = 0.0f;
		commandList->writeBuffer(m_FXAAConstants, &fxaa, sizeof(fxaa));
		DrawFullscreen(commandList, m_FXAAPipeline, m_SDRFramebuffer, m_FXAASet, m_ViewportWidth, m_ViewportHeight);
	}

	void SceneRenderer::SubmitText(const Ref<Font>& font, const TextLayout& layout, const glm::mat4& layoutToWorld, const TextStyle& style,
		uint32_t entityID, const glm::vec4* clipRect)
	{
		if (!font || layout.Quads.empty())
			return;
		// The atlas texture is uploaded here, before EndScene opens the frame's command list.
		GetTextBindingSet(font);

		const float outlineWidth = std::clamp(style.OutlineWidth * font->GetGlyphSize() / font->GetDistanceRange(), 0.0f, 0.49f);
		TextDraw draw;
		draw.FontRef = font;
		draw.FirstVertex = static_cast<uint32_t>(m_TextVertices.size());
		draw.Distance = glm::length(glm::vec3(layoutToWorld[3]) - m_Camera.Position);
		for (const TextGlyphQuad& glyph : layout.Quads)
		{
			glm::vec2 min = glyph.Min, max = glyph.Max;
			glm::vec2 uvMin = glyph.UVMin, uvMax = glyph.UVMax;
			if (clipRect)
			{
				// Cut the quad at the clip edges, moving its UVs with it.
				const glm::vec2 clippedMin = glm::max(min, glm::vec2(clipRect->x, clipRect->y));
				const glm::vec2 clippedMax = glm::min(max, glm::vec2(clipRect->z, clipRect->w));
				if (clippedMin.x >= clippedMax.x || clippedMin.y >= clippedMax.y)
					continue;
				const glm::vec2 size = max - min;
				const glm::vec2 uvSize = uvMax - uvMin;
				const glm::vec2 newUVMin = uvMin + (clippedMin - min) / size * uvSize;
				const glm::vec2 newUVMax = uvMin + (clippedMax - min) / size * uvSize;
				min = clippedMin;
				max = clippedMax;
				uvMin = newUVMin;
				uvMax = newUVMax;
			}

			const glm::vec4 color = style.Color * glyph.Color;
			const bool ownOutline = glyph.OutlineWidth >= 0.0f;
			const glm::vec4 outlineColor = ownOutline ? glyph.OutlineColor : style.OutlineColor;
			const float glyphOutline = ownOutline ? std::clamp(glyph.OutlineWidth * font->GetGlyphSize() / font->GetDistanceRange(), 0.0f, 0.49f)
				: outlineWidth;
			const auto vertex = [&](float x, float y, float u, float v)
			{
				TextVertex result;
				result.Position = glm::vec3(layoutToWorld * glm::vec4(x, y, 0.0f, 1.0f));
				result.TexCoord = glm::vec2(u, v);
				result.Color = color;
				result.OutlineColor = glm::vec4(glm::vec3(outlineColor), outlineColor.a * color.a);
				result.OutlineWidth = glyphOutline;
				result.EntityID = entityID;
				m_TextVertices.push_back(result);
			};
			vertex(min.x, min.y, uvMin.x, uvMin.y);
			vertex(max.x, min.y, uvMax.x, uvMin.y);
			vertex(max.x, max.y, uvMax.x, uvMax.y);
			vertex(min.x, min.y, uvMin.x, uvMin.y);
			vertex(max.x, max.y, uvMax.x, uvMax.y);
			vertex(min.x, max.y, uvMin.x, uvMax.y);
		}
		draw.VertexCount = static_cast<uint32_t>(m_TextVertices.size()) - draw.FirstVertex;
		if (draw.VertexCount > 0)
			m_TextDraws.push_back(std::move(draw));
	}

	void SceneRenderer::SubmitParticles(const ParticleQuad* quads, size_t count, bool additive, const Ref<Texture2D>& texture,
		const ShaderParameters* shader)
	{
		if (!quads || count == 0)
			return;
		const Ref<Texture2D>& image = texture ? texture : Renderer::GetWhiteTexture();
		GetTextureBindingSet(image->GetHandle(), image);

		// The camera's right and up in world space, from the rows of its view matrix.
		const glm::vec3 right(m_Camera.View[0][0], m_Camera.View[1][0], m_Camera.View[2][0]);
		const glm::vec3 up(m_Camera.View[0][1], m_Camera.View[1][1], m_Camera.View[2][1]);

		m_ParticleOrder.resize(count);
		for (size_t i = 0; i < count; i++)
			m_ParticleOrder[i] = static_cast<uint32_t>(i);
		if (!additive)
		{
			// Without depth writes, nearer particles must be drawn last to cover the ones behind.
			const glm::vec3 camera = m_Camera.Position;
			std::stable_sort(m_ParticleOrder.begin(), m_ParticleOrder.end(), [&](uint32_t a, uint32_t b)
			{
				const glm::vec3 da = quads[a].Position - camera, db = quads[b].Position - camera;
				return glm::dot(da, da) > glm::dot(db, db);
			});
		}

		// A particle_draw shader gets each corner unplaced: the quad's center and its two directions at
		// rotation 0 (and a stretched one's added length), placed on the GPU after its vertex().
		const bool custom = shader && shader->GetKind() == CustomShaderKind::ParticleDraw && shader->HasReadyShader();
		ParticleDraw draw;
		draw.TextureRef = image;
		draw.Params[0] = glm::vec4(texture ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f);
		draw.Additive = additive;
		if (custom)
		{
			draw.Shader = *shader;
			draw.ShaderKey = shader;
		}
		const auto vertexCount = [&] { return custom ? m_CustomParticleVertices.size() : m_ParticleVertices.size(); };
		draw.FirstVertex = static_cast<uint32_t>(vertexCount());
		glm::vec3 center(0.0f);
		for (uint32_t index : m_ParticleOrder)
		{
			const ParticleQuad& quad = quads[index];
			// An unseen one is skipped, unless a shader may still give it a size or color.
			if (!custom && (!(quad.Size > 0.0f) || quad.Color.a <= 0.0f))
				continue;
			const float half = quad.Size * 0.5f;
			glm::vec3 x, y;
			glm::vec3 axisX = right, axisY = up;
			float rotation = 0.0f, stretch = 0.0f;
			if (quad.Facing == ParticleQuad::FacingMode::Stretched)
			{
				// Long along the way it moves (as the camera sees it), wide across it; the texture's
				// top (v = 0) leads. Not moving, or moving straight at the camera: a plain square.
				const glm::vec3 toCamera = m_Camera.Position - quad.Position;
				const glm::vec3 across = glm::cross(quad.Axis, toCamera);
				const float acrossLength = glm::length(across);
				const float axisLength = glm::length(quad.Axis);
				if (acrossLength > 1e-6f && axisLength > 1e-6f)
				{
					axisX = across / acrossLength;
					axisY = quad.Axis / axisLength;
					stretch = quad.Length;
					x = axisX * half;
					y = axisY * (half + quad.Length * 0.5f);
				}
				else
				{
					x = right * half;
					y = up * half;
				}
			}
			else
			{
				glm::vec3 baseX = right, baseY = up;
				if (quad.Facing == ParticleQuad::FacingMode::Flat)
				{
					const float normalLength = glm::length(quad.Axis);
					const glm::vec3 normal = normalLength > 1e-6f ? quad.Axis / normalLength : glm::vec3(0.0f, 1.0f, 0.0f);
					const glm::vec3 helper = std::abs(normal.z) < 0.9f ? glm::vec3(0.0f, 0.0f, 1.0f) : glm::vec3(1.0f, 0.0f, 0.0f);
					baseX = glm::normalize(glm::cross(helper, normal));
					baseY = glm::cross(normal, baseX);
				}
				const float c = std::cos(quad.Rotation), s = std::sin(quad.Rotation);
				x = (baseX * c + baseY * s) * half;
				y = (baseY * c - baseX * s) * half;
				axisX = baseX;
				axisY = baseY;
				rotation = quad.Rotation;
			}
			const glm::vec4& uv = quad.TexRect;
			// UV (0, 0) is the image's top-left, so v grows downward.
			if (custom)
			{
				const auto corner = [&](float cornerX, float cornerY, float u, float v)
				{
					m_CustomParticleVertices.push_back({ quad.Position, glm::vec2(cornerX, cornerY), axisX, axisY, glm::vec3(quad.Size, rotation, stretch),
						glm::vec2(u, v), quad.Color, glm::vec3(quad.Life, quad.Age, quad.Random), quad.Index, glm::vec4(0.0f) });
				};
				corner(-0.5f, -0.5f, uv.x, uv.w);
				corner(0.5f, -0.5f, uv.z, uv.w);
				corner(0.5f, 0.5f, uv.z, uv.y);
				corner(-0.5f, -0.5f, uv.x, uv.w);
				corner(0.5f, 0.5f, uv.z, uv.y);
				corner(-0.5f, 0.5f, uv.x, uv.y);
			}
			else
			{
				const auto vertex = [&](const glm::vec3& position, float u, float v)
				{
					m_ParticleVertices.push_back({ position, glm::vec2(u, v), quad.Color });
				};
				vertex(quad.Position - x - y, uv.x, uv.w);
				vertex(quad.Position + x - y, uv.z, uv.w);
				vertex(quad.Position + x + y, uv.z, uv.y);
				vertex(quad.Position - x - y, uv.x, uv.w);
				vertex(quad.Position + x + y, uv.z, uv.y);
				vertex(quad.Position - x + y, uv.x, uv.y);
			}
			center += quad.Position;
		}
		draw.VertexCount = static_cast<uint32_t>(vertexCount()) - draw.FirstVertex;
		if (draw.VertexCount == 0)
			return;
		const uint32_t drawn = draw.VertexCount / 6;
		draw.Distance = glm::length(center / static_cast<float>(drawn) - m_Camera.Position);
		m_Statistics.Particles += drawn;
		m_ParticleDraws.push_back(std::move(draw));
	}

	void SceneRenderer::SubmitGpuParticles(const Ref<GpuParticleEmitter>& emitter, bool additive, const Ref<Texture2D>& texture, const glm::vec3& center,
		const ShaderParameters* shader)
	{
		if (!emitter || !emitter->IsValid() || !emitter->HasStepped())
			return;
		ParticleDraw draw;
		draw.TextureRef = texture ? texture : Renderer::GetWhiteTexture();
		draw.Params[0] = glm::vec4(texture ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f);
		draw.Additive = additive;
		draw.Gpu = emitter;
		if (shader && shader->GetKind() == CustomShaderKind::ParticleDraw && shader->HasReadyShader())
		{
			draw.Shader = *shader;
			draw.ShaderKey = shader;
		}
		draw.Distance = glm::length(center - m_Camera.Position);
		m_Statistics.Particles += emitter->GetAliveCount();
		m_ParticleDraws.push_back(std::move(draw));
	}

	void SceneRenderer::SubmitStrip(const StripPoint* points, size_t count, bool additive, const Ref<Texture2D>& texture, bool repeatTexture,
		const ShaderParameters* shader, float random)
	{
		if (!points || count < 2)
			return;
		const Ref<Texture2D>& image = texture ? texture : Renderer::GetWhiteTexture();
		GetTextureBindingSet(image->GetHandle(), image, repeatTexture);

		ParticleDraw draw;
		draw.TextureRef = image;
		draw.Params[0] = glm::vec4(texture ? 1.0f : 0.0f, 1.0f, 0.0f, 0.0f);
		draw.Additive = additive;
		draw.RepeatTexture = repeatTexture;
		const bool custom = shader && shader->GetKind() == CustomShaderKind::ParticleDraw && shader->HasReadyShader();
		if (custom)
		{
			draw.Shader = *shader;
			draw.ShaderKey = shader;
		}
		const auto vertexCount = [&] { return custom ? m_CustomParticleVertices.size() : m_ParticleVertices.size(); };
		draw.FirstVertex = static_cast<uint32_t>(vertexCount());

		// Each point's side: the one it gives, or else across the strip's direction there and the view
		// to it, so the strip shows its face to the camera all along. Where it can't be told (two points
		// in the same place, or looking straight down the strip), a point takes its neighbor's.
		std::vector<glm::vec3>& sides = m_StripSides;
		std::vector<uint8_t>& known = m_StripSideKnown;
		sides.assign(count, glm::vec3(0.0f));
		known.assign(count, 0);
		for (size_t i = 0; i < count; i++)
		{
			const glm::vec3 along = points[i + 1 < count ? i + 1 : i].Position - points[i > 0 ? i - 1 : i].Position;
			const bool given = glm::dot(points[i].Side, points[i].Side) > 1e-12f;
			const glm::vec3 side = given ? points[i].Side : glm::cross(along, m_Camera.Position - points[i].Position);
			const float length = glm::length(side);
			if (length > 1e-8f && std::isfinite(length))
			{
				sides[i] = side / length;
				known[i] = 1;
			}
		}
		const auto first = std::find(known.begin(), known.end(), uint8_t(1));
		if (first == known.end())
			return;
		glm::vec3 carried = sides[static_cast<size_t>(first - known.begin())];
		for (size_t i = 0; i < count; i++)
		{
			if (known[i])
				carried = sides[i];
			else
				sides[i] = carried;
		}
		const auto edge = [&](size_t i, float sign) { return points[i].Position + sides[i] * (points[i].Width * 0.5f * sign); };

		glm::vec3 center(0.0f);
		for (size_t i = 0; i + 1 < count; i++)
		{
			const StripPoint& a = points[i];
			const StripPoint& b = points[i + 1];
			if (!custom && a.Color.a <= 0.0f && b.Color.a <= 0.0f)
				continue;
			if (custom)
			{
				// A particle_draw shader gets each edge corner unplaced: the point, its side, and VERTEX's x
				// saying which edge (0.5 is V = 0), in widths.
				const auto corner = [&](size_t point, float sign, float u, float v)
				{
					const StripPoint& p = points[point];
					m_CustomParticleVertices.push_back({ p.Position, glm::vec2(sign, 0.0f), sides[point], glm::vec3(0.0f), glm::vec3(p.Width, 0.0f, 0.0f),
						glm::vec2(u, v), p.Color, glm::vec3(p.Life, p.Age, random), static_cast<uint32_t>(point), glm::vec4(0.0f) });
				};
				corner(i, 0.5f, a.U, 0.0f);
				corner(i, -0.5f, a.U, 1.0f);
				corner(i + 1, -0.5f, b.U, 1.0f);
				corner(i, 0.5f, a.U, 0.0f);
				corner(i + 1, -0.5f, b.U, 1.0f);
				corner(i + 1, 0.5f, b.U, 0.0f);
			}
			else
			{
				const auto vertex = [&](const glm::vec3& position, float u, float v, const glm::vec4& color)
				{
					m_ParticleVertices.push_back({ position, glm::vec2(u, v), color });
				};
				vertex(edge(i, 1.0f), a.U, 0.0f, a.Color);
				vertex(edge(i, -1.0f), a.U, 1.0f, a.Color);
				vertex(edge(i + 1, -1.0f), b.U, 1.0f, b.Color);
				vertex(edge(i, 1.0f), a.U, 0.0f, a.Color);
				vertex(edge(i + 1, -1.0f), b.U, 1.0f, b.Color);
				vertex(edge(i + 1, 1.0f), b.U, 0.0f, b.Color);
			}
			center += a.Position;
		}
		draw.VertexCount = static_cast<uint32_t>(vertexCount()) - draw.FirstVertex;
		if (draw.VertexCount == 0)
			return;
		const uint32_t segments = draw.VertexCount / 6;
		draw.Distance = glm::length(center / static_cast<float>(segments) - m_Camera.Position);
		m_Statistics.Particles += segments;
		m_ParticleDraws.push_back(std::move(draw));
	}

	void SceneRenderer::SubmitEffectMesh(const EffectVertex* vertices, size_t count, const EffectMaterial& material)
	{
		count -= count % 3;
		const bool distorts = material.Distortion > 0.0f;
		if (!vertices || count == 0 || (material.Color.a <= 0.0f && !distorts))
			return;
		const Ref<Texture2D>& image = material.Texture ? material.Texture : Renderer::GetWhiteTexture();
		GetTextureBindingSet(image->GetHandle(), image, true);

		ParticleDraw draw;
		draw.TextureRef = image;
		draw.Additive = material.Additive;
		draw.RepeatTexture = true;
		draw.Params[0] = glm::vec4(material.Texture ? 1.0f : 0.0f, 2.0f, material.Offset);
		draw.Params[1] = glm::vec4(material.Tiling, material.EdgeFade, material.Dissolve);
		draw.Params[2] = glm::vec4(glm::vec3(material.DissolveEdgeColor), material.DissolveEdgeWidth);
		draw.Params[3] = glm::vec4(std::max(1.0f, std::round(material.NoiseCells.x)), std::max(material.NoiseCells.y, 0.0f), material.DissolveEdgeColor.a, 0.0f);
		draw.FirstVertex = static_cast<uint32_t>(m_ParticleVertices.size());

		// The rim fade is worked out per corner here, where the camera is known: faces seen edge-on keep
		// their color, faces turned toward the camera fade.
		glm::vec3 center(0.0f);
		for (size_t i = 0; i < count; i++)
		{
			const EffectVertex& vertex = vertices[i];
			glm::vec4 color = material.Color;
			if (material.Rim > 0.0f)
			{
				const glm::vec3 toCamera = m_Camera.Position - vertex.Position;
				const float distance = glm::length(toCamera);
				const float normalLength = glm::length(vertex.Normal);
				const float facing = distance > 1e-6f && normalLength > 1e-6f
					? std::abs(glm::dot(vertex.Normal / normalLength, toCamera / distance)) : 0.0f;
				color.a *= std::pow(std::clamp(1.0f - facing, 0.0f, 1.0f), material.Rim);
			}
			m_ParticleVertices.push_back({ vertex.Position, vertex.UV, color });
			center += vertex.Position;
		}
		draw.VertexCount = static_cast<uint32_t>(count);
		draw.Distance = glm::length(center / static_cast<float>(count) - m_Camera.Position);
		m_Statistics.Particles += static_cast<uint32_t>(count / 3);

		if (distorts)
		{
			// The same corners again, bending the scene behind them by the same coverage.
			ParticleDraw bend = draw;
			bend.Distort = true;
			bend.Params[0] = glm::vec4(material.Distortion, material.DistortionPhase, material.DissolveEdgeWidth, 0.0f);
			bend.Params[1] = glm::vec4(1.0f / static_cast<float>(std::max(m_RenderWidth, 1u)), 1.0f / static_cast<float>(std::max(m_RenderHeight, 1u)),
				material.EdgeFade, material.Dissolve);
			bend.Params[2] = glm::vec4(std::max(1.0f, std::round(material.DistortionWaves.x)), std::max(material.DistortionWaves.y, 0.0f), 0.0f, 0.0f);
			bend.Params[3] = draw.Params[3];
			m_ParticleDraws.push_back(std::move(bend));
		}
		// Additive with no color adds nothing: a surface that only distorts needs no color pass.
		const bool invisible = material.Color.a <= 0.0f || (material.Additive && glm::all(glm::lessThanEqual(glm::vec3(material.Color), glm::vec3(0.0f))));
		if (!invisible)
			m_ParticleDraws.push_back(std::move(draw));
	}

	void SceneRenderer::SubmitDecal(const glm::mat4& boxToWorld, const glm::vec4& color, const Ref<Texture2D>& texture, float maxAngleDegrees, int sortOrder)
	{
		// A box flattened to nothing on any axis has no inside to project through.
		if (std::abs(glm::determinant(glm::mat3(boxToWorld))) < 1e-12f || color.a <= 0.0f)
			return;
		DecalDraw decal;
		decal.BoxToWorld = boxToWorld;
		decal.Color = color;
		decal.TextureRef = texture;
		decal.CosMaxAngle = std::cos(glm::radians(std::clamp(maxAngleDegrees, 1.0f, 89.0f)));
		decal.SortOrder = sortOrder;
		m_Decals.push_back(std::move(decal));
	}

	bool SceneRenderer::PrepareDecals()
	{
		m_DecalFrame++;
		m_DecalData.Count = glm::uvec4(0);
		if (m_Decals.empty())
			return false;

		// The highest sort orders win when there are too many; then they're drawn lowest first, so
		// higher ones land on top (and, at one sort order, later ones on top of earlier ones).
		std::stable_sort(m_Decals.begin(), m_Decals.end(), [](const DecalDraw& a, const DecalDraw& b) { return a.SortOrder > b.SortOrder; });
		if (m_Decals.size() > ShaderInterop::MaxDecals)
		{
			if (!m_WarnedDecalLimit)
				BW_CORE_WARN("SceneRenderer: {} decals in view; only {} are drawn (the highest sort orders)", m_Decals.size(), ShaderInterop::MaxDecals);
			m_WarnedDecalLimit = true;
			m_Decals.resize(ShaderInterop::MaxDecals);
		}
		std::reverse(m_Decals.begin(), m_Decals.end());
		std::stable_sort(m_Decals.begin(), m_Decals.end(), [](const DecalDraw& a, const DecalDraw& b) { return a.SortOrder < b.SortOrder; });

		bool madeAtlas = false;
		uint32_t count = 0;
		for (const DecalDraw& decal : m_Decals)
		{
			float layer = -1.0f;
			if (decal.TextureRef)
			{
				if (!m_DecalAtlas)
				{
					nvrhi::TextureDesc desc;
					desc.setWidth(c_DecalAtlasSize).setHeight(c_DecalAtlasSize).setArraySize(ShaderInterop::MaxDecalTextures)
						.setMipLevels(c_DecalAtlasMips).setDimension(nvrhi::TextureDimension::Texture2DArray).setFormat(c_DecalAtlasFormat)
						.setIsRenderTarget(true).setInitialState(nvrhi::ResourceStates::ShaderResource).setKeepInitialState(true)
						.setDebugName("DecalAtlas");
					nvrhi::IDevice* device = Renderer::GetDevice();
					m_DecalAtlas = device->createTexture(desc);
					m_DecalAtlasFramebuffers.clear();
					for (uint32_t atlasLayer = 0; atlasLayer < ShaderInterop::MaxDecalTextures; atlasLayer++)
					{
						for (uint32_t mip = 0; mip < c_DecalAtlasMips; mip++)
						{
							m_DecalAtlasFramebuffers.push_back(device->createFramebuffer(nvrhi::FramebufferDesc().addColorAttachment(
								nvrhi::FramebufferAttachment().setTexture(m_DecalAtlas).setArraySlice(atlasLayer).setMipLevel(mip))));
						}
					}
					m_DecalLayers.assign(ShaderInterop::MaxDecalTextures, DecalLayer());
					madeAtlas = true;
				}

				// The layer already holding this image, else an empty one, else the one unused longest
				// (never one another decal uses this frame).
				int chosen = -1;
				for (size_t i = 0; i < m_DecalLayers.size() && chosen < 0; i++)
				{
					if (m_DecalLayers[i].TextureRef == decal.TextureRef)
						chosen = static_cast<int>(i);
				}
				for (size_t i = 0; i < m_DecalLayers.size() && chosen < 0; i++)
				{
					if (!m_DecalLayers[i].TextureRef)
						chosen = static_cast<int>(i);
				}
				if (chosen < 0)
				{
					for (size_t i = 0; i < m_DecalLayers.size(); i++)
					{
						if (m_DecalLayers[i].LastUsed < m_DecalFrame && (chosen < 0 || m_DecalLayers[i].LastUsed < m_DecalLayers[chosen].LastUsed))
							chosen = static_cast<int>(i);
					}
				}
				if (chosen < 0)
				{
					if (!m_WarnedDecalImageLimit)
						BW_CORE_WARN("SceneRenderer: more than {} different decal images in view; the rest aren't drawn", ShaderInterop::MaxDecalTextures);
					m_WarnedDecalImageLimit = true;
					continue;
				}
				DecalLayer& slot = m_DecalLayers[chosen];
				if (slot.TextureRef != decal.TextureRef)
				{
					slot.TextureRef = decal.TextureRef;
					slot.Filled = false;
				}
				slot.LastUsed = m_DecalFrame;
				layer = static_cast<float>(chosen);
			}

			ShaderInterop::Decal& data = m_DecalData.Decals[count++];
			data.WorldToDecal = glm::inverse(ToRelative(decal.BoxToWorld));
			data.Color = decal.Color;
			data.Up = glm::vec4(glm::normalize(glm::vec3(decal.BoxToWorld[1])), decal.CosMaxAngle);
			data.Params = glm::vec4(layer, 0.0f, 0.0f, 0.0f);
		}
		m_DecalData.Count = glm::uvec4(count, 0, 0, 0);
		m_Statistics.Decals = count;
		return madeAtlas;
	}

	void SceneRenderer::UploadDecals(nvrhi::ICommandList* commandList)
	{
		commandList->writeBuffer(m_DecalBuffer, &m_DecalData, sizeof(m_DecalData));

		// New images go into their layers, every mip from the image's own matching mip. One constant
		// write per mip, shared by every layer that needs filling.
		std::vector<uint32_t> pending;
		for (uint32_t i = 0; i < m_DecalLayers.size(); i++)
		{
			if (m_DecalLayers[i].TextureRef && !m_DecalLayers[i].Filled)
				pending.push_back(i);
		}
		if (pending.empty())
			return;
		std::vector<nvrhi::BindingSetHandle> sets;
		for (uint32_t layer : pending)
			sets.push_back(CreatePostProcessSet(m_DecalCopyConstants, { m_DecalLayers[layer].TextureRef->GetHandle() }));
		for (uint32_t mip = 0; mip < c_DecalAtlasMips; mip++)
		{
			const uint32_t size = std::max(c_DecalAtlasSize >> mip, 1u);
			const glm::vec4 params(static_cast<float>(size), 0.0f, 0.0f, 0.0f);
			commandList->writeBuffer(m_DecalCopyConstants, &params, sizeof(params));
			for (size_t i = 0; i < pending.size(); i++)
				DrawFullscreen(commandList, m_DecalCopyPipeline, m_DecalAtlasFramebuffers[pending[i] * c_DecalAtlasMips + mip], sets[i], size, size);
		}
		for (uint32_t layer : pending)
			m_DecalLayers[layer].Filled = true;
	}

	void SceneRenderer::RenderParticles(nvrhi::ICommandList* commandList)
	{
		if (m_ParticleDraws.empty())
			return;

		if (m_ParticleVertices.size() > m_ParticleVertexCapacity)
		{
			m_ParticleVertexCapacity = std::max<size_t>(m_ParticleVertices.size() * 2, 6 * 1024);
			m_ParticleVertexBuffer = Renderer::GetDevice()->createBuffer(nvrhi::BufferDesc()
				.setByteSize(m_ParticleVertexCapacity * sizeof(ParticleVertex))
				.setIsVertexBuffer(true)
				.setInitialState(nvrhi::ResourceStates::VertexBuffer)
				.setKeepInitialState(true)
				.setDebugName("ParticleVertices"));
		}
		for (ParticleVertex& vertex : m_ParticleVertices)
			vertex.Position = ToRelative(vertex.Position);
		// Only GPU emitters: nothing to upload.
		if (!m_ParticleVertices.empty())
			commandList->writeBuffer(m_ParticleVertexBuffer, m_ParticleVertices.data(), m_ParticleVertices.size() * sizeof(ParticleVertex));
		if (m_CustomParticleVertices.size() > m_CustomParticleVertexCapacity)
		{
			m_CustomParticleVertexCapacity = std::max<size_t>(m_CustomParticleVertices.size() * 2, 6 * 256);
			m_CustomParticleVertexBuffer = Renderer::GetDevice()->createBuffer(nvrhi::BufferDesc()
				.setByteSize(m_CustomParticleVertexCapacity * sizeof(CustomParticleVertex))
				.setIsVertexBuffer(true)
				.setInitialState(nvrhi::ResourceStates::VertexBuffer)
				.setKeepInitialState(true)
				.setDebugName("CustomParticleVertices"));
		}
		for (CustomParticleVertex& vertex : m_CustomParticleVertices)
			vertex.Center = ToRelative(vertex.Center);
		if (!m_CustomParticleVertices.empty())
			commandList->writeBuffer(m_CustomParticleVertexBuffer, m_CustomParticleVertices.data(), m_CustomParticleVertices.size() * sizeof(CustomParticleVertex));

		// particle_draw shaders: pipelines of shaders gone or reloaded (under a new ID) go, and so does the set
		// of an emitter not drawn with one this frame.
		std::erase_if(m_ParticleShaderPipelines, [](const auto& entry)
		{
			const Ref<CustomShader> shader = entry.second.Shader.lock();
			return !shader || shader->GetID() != entry.first;
		});
		for (auto& [key, set] : m_ParticleShaderSets)
			set.Used = false;

		// Emitters far to near, so an alpha emitter in front covers one behind it. Distortion goes first,
		// bending the scene as it was before any particle, and the glows draw over it.
		std::stable_sort(m_ParticleDraws.begin(), m_ParticleDraws.end(), [](const ParticleDraw& a, const ParticleDraw& b)
		{
			if (a.Distort != b.Distort)
				return a.Distort;
			return a.Distance > b.Distance;
		});
		if (std::any_of(m_ParticleDraws.begin(), m_ParticleDraws.end(), [](const ParticleDraw& draw) { return draw.Distort; }))
			commandList->copyTexture(m_SceneCopyTexture, nvrhi::TextureSlice(), m_HDRTexture, nvrhi::TextureSlice());

		ShaderInterop::TextData constants;
		constants.ViewProjection = m_RelativeViewProjection;
		// The camera's right and up in world space, for GPU particles' quads.
		const glm::vec3 cameraRight(m_Camera.View[0][0], m_Camera.View[1][0], m_Camera.View[2][0]);
		const glm::vec3 cameraUp(m_Camera.View[0][1], m_Camera.View[1][1], m_Camera.View[2][1]);
		for (const ParticleDraw& draw : m_ParticleDraws)
		{
			if (draw.Gpu)
			{
				RenderGpuParticles(commandList, draw, cameraRight, cameraUp);
				continue;
			}
			nvrhi::GraphicsState state;
			state.pipeline = draw.Distort ? m_ParticleDistortPipeline : draw.Additive ? m_ParticleAdditivePipeline : m_ParticleAlphaPipeline;
			state.framebuffer = m_HDRDepthFramebuffer;
			state.viewport.addViewportAndScissorRect(nvrhi::Viewport(static_cast<float>(m_RenderWidth), static_cast<float>(m_RenderHeight)));
			state.bindings = { draw.Distort ? m_SceneCopySet.Get() : GetTextureBindingSet(draw.TextureRef->GetHandle(), draw.TextureRef, draw.RepeatTexture),
				m_FrameSet.Get() };
			state.vertexBuffers = { nvrhi::VertexBufferBinding().setBuffer(m_ParticleVertexBuffer).setSlot(0).setOffset(0) };
			if (draw.Shader)
			{
				nvrhi::IGraphicsPipeline* pipeline = GetParticleShaderPipeline(draw.Shader->GetShader(), false, draw.Additive);
				if (!pipeline)
					continue;
				CustomShaderSet& set = m_ParticleShaderSets[draw.ShaderKey];
				set.Used = true;
				state.pipeline = pipeline;
				state.bindings[1] = PrepareCustomShaderSet(commandList, set, *draw.Shader, "ParticleShaderSettings");
				state.vertexBuffers = { nvrhi::VertexBufferBinding().setBuffer(m_CustomParticleVertexBuffer).setSlot(0).setOffset(0) };
			}
			commandList->setGraphicsState(state);
			constants.Params = draw.Params[0];
			// Particle.frag fogs added light out and covering light over: x + 2 says it's added.
			if (draw.Additive && !draw.Distort)
				constants.Params.x += 2.0f;
			constants.Params2 = draw.Params[1];
			constants.Params3 = draw.Params[2];
			constants.Params4 = draw.Params[3];
			commandList->setPushConstants(&constants, sizeof(constants));
			commandList->draw(nvrhi::DrawArguments().setVertexCount(draw.VertexCount).setStartVertexLocation(draw.FirstVertex));
			m_Statistics.DrawCalls++;
		}
		std::erase_if(m_ParticleShaderSets, [](const auto& entry) { return !entry.second.Used; });
	}

	void SceneRenderer::RenderGpuParticles(nvrhi::ICommandList* commandList, const ParticleDraw& draw, const glm::vec3& cameraRight, const glm::vec3& cameraUp)
	{
		GpuParticleEmitter& emitter = *draw.Gpu;
		const bool sorted = !draw.Additive;
		if (sorted)
		{
			// Far to near from this camera, in the particles' own space.
			const ShaderInterop::GpuParticleData& data = emitter.GetData();
			const bool worldSpace = data.Life.z > 0.5f;
			const glm::vec3 camera = worldSpace ? m_Camera.Position : glm::vec3(glm::inverse(data.EmitterToWorld) * glm::vec4(m_Camera.Position, 1.0f));
			emitter.Sort(commandList, camera);
		}

		nvrhi::GraphicsState state;
		state.pipeline = draw.Additive ? m_GpuParticleAdditivePipeline : m_GpuParticleAlphaPipeline;
		state.framebuffer = m_HDRDepthFramebuffer;
		state.viewport.addViewportAndScissorRect(nvrhi::Viewport(static_cast<float>(m_RenderWidth), static_cast<float>(m_RenderHeight)));
		state.bindings = { emitter.GetDrawSet(draw.TextureRef->GetHandle(), Renderer::GetLinearClampSampler(), sorted), m_FrameSet.Get() };
		if (draw.Shader)
		{
			nvrhi::IGraphicsPipeline* pipeline = GetParticleShaderPipeline(draw.Shader->GetShader(), true, draw.Additive);
			if (!pipeline)
				return;
			CustomShaderSet& set = m_ParticleShaderSets[draw.ShaderKey];
			set.Used = true;
			state.pipeline = pipeline;
			state.bindings[1] = PrepareCustomShaderSet(commandList, set, *draw.Shader, "ParticleShaderSettings");
		}
		state.indirectParams = emitter.GetArguments();
		commandList->setGraphicsState(state);
		ShaderInterop::TextData constants;
		constants.ViewProjection = m_RelativeViewProjection;
		constants.Params = draw.Params[0];
		if (draw.Additive)
			constants.Params.x += 2.0f;
		constants.Params2 = glm::vec4(m_RenderOrigin, 0.0f);
		constants.Params3 = glm::vec4(cameraRight, 0.0f);
		constants.Params4 = glm::vec4(cameraUp, 0.0f);
		commandList->setPushConstants(&constants, sizeof(constants));
		commandList->drawIndirect(0);
		m_Statistics.DrawCalls++;
	}

	nvrhi::IGraphicsPipeline* SceneRenderer::GetParticleShaderPipeline(const Ref<CustomShader>& shader, bool gpu, bool additive)
	{
		ParticleShaderPipelines& entry = m_ParticleShaderPipelines[shader->GetID()];
		entry.Shader = shader;
		const size_t slot = (gpu ? 2 : 0) + (additive ? 0 : 1);
		if (!entry.Tried[slot])
		{
			entry.Tried[slot] = true;
			// As the built-in particles' pipelines, with the shader's vertex and pixel stages and its settings
			// in set 1.
			nvrhi::GraphicsPipelineDesc desc;
			desc.VS = shader->GetShader(gpu ? CustomShaderStage::GpuParticleVertex : CustomShaderStage::ParticleVertex);
			desc.PS = shader->GetShader(CustomShaderStage::ParticleFragment);
			if (!gpu)
				desc.inputLayout = m_CustomParticleInputLayout;
			desc.bindingLayouts = { gpu ? Renderer::GetGpuParticleDrawLayout() : Renderer::GetTextBindingLayout(), Renderer::GetEffectShaderBindingLayout() };
			desc.renderState.rasterState.setCullNone().setDepthClipEnable(true);
			desc.renderState.depthStencilState.setDepthTestEnable(true).setDepthWriteEnable(false).setDepthFunc(nvrhi::ComparisonFunc::LessOrEqual);
			nvrhi::BlendState::RenderTarget blend;
			blend.setBlendEnable(true)
				.setSrcBlend(nvrhi::BlendFactor::One).setDestBlend(additive ? nvrhi::BlendFactor::One : nvrhi::BlendFactor::InvSrcAlpha)
				.setSrcBlendAlpha(nvrhi::BlendFactor::Zero).setDestBlendAlpha(nvrhi::BlendFactor::One);
			desc.renderState.blendState.targets[0] = blend;
			if (desc.VS && desc.PS)
				entry.Pipelines[slot] = Renderer::GetDevice()->createGraphicsPipeline(desc, nvrhi::FramebufferInfo().addColorFormat(c_HDRFormat).setDepthFormat(c_DepthFormat));
			if (!entry.Pipelines[slot])
				BW_CORE_ERROR("The GPU couldn't make a pipeline for the particle shader '{}': the particles using it are skipped", shader->GetPath());
		}
		return entry.Pipelines[slot];
	}

	nvrhi::IBindingSet* SceneRenderer::GetTextureBindingSet(nvrhi::ITexture* texture, std::shared_ptr<const void> owner, bool repeat)
	{
		auto& sets = repeat ? m_RepeatTextureSets : m_TextureSets;
		auto it = sets.find(texture);
		if (it != sets.end())
			return it->second.Set;

		nvrhi::BindingSetDesc desc;
		desc.addItem(nvrhi::BindingSetItem::Texture_SRV(0, texture));
		desc.addItem(nvrhi::BindingSetItem::Sampler(1, repeat ? Renderer::GetLinearWrapSampler() : Renderer::GetLinearClampSampler()));
		desc.addItem(nvrhi::BindingSetItem::PushConstants(c_PushConstantSlot, sizeof(ShaderInterop::TextData)));
		TextureBinding binding { std::move(owner), Renderer::GetDevice()->createBindingSet(desc, Renderer::GetTextBindingLayout()) };
		return sets.emplace(texture, std::move(binding)).first->second.Set;
	}

	nvrhi::IBindingSet* SceneRenderer::GetTextBindingSet(const Ref<Font>& font)
	{
		return GetTextureBindingSet(font->GetAtlasTexture()->GetHandle(), font);
	}

	nvrhi::IBindingSet* SceneRenderer::GetPointTextureBindingSet(nvrhi::ITexture* texture, std::shared_ptr<const void> owner)
	{
		auto it = m_PointTextureSets.find(texture);
		if (it != m_PointTextureSets.end())
			return it->second.Set;

		nvrhi::BindingSetDesc desc;
		desc.addItem(nvrhi::BindingSetItem::Texture_SRV(0, texture));
		desc.addItem(nvrhi::BindingSetItem::Sampler(1, Renderer::GetPointClampSampler()));
		desc.addItem(nvrhi::BindingSetItem::PushConstants(c_PushConstantSlot, sizeof(ShaderInterop::TextData)));
		TextureBinding binding { std::move(owner), Renderer::GetDevice()->createBindingSet(desc, Renderer::GetTextBindingLayout()) };
		return m_PointTextureSets.emplace(texture, std::move(binding)).first->second.Set;
	}

	void SceneRenderer::SubmitSprites(const SpriteVertex* vertices, size_t count, const Ref<Texture2D>& texture, TextureFilter filter,
		int sortingLayer, int orderInLayer, const ShaderParameters* shader, const glm::mat4* world)
	{
		count -= count % 6;
		if (!vertices || count == 0)
			return;
		SpriteDraw draw;
		draw.TextureRef = texture ? texture : Renderer::GetWhiteTexture();
		draw.Filter = filter;
		draw.SortingLayer = sortingLayer;
		draw.OrderInLayer = orderInLayer;
		glm::vec3 center(0.0f);
		for (size_t i = 0; i < count; i++)
			center += vertices[i].Position;
		// Depth along the view, not straight-line distance: sprites in one plane facing a 2D camera are at
		// one depth, so they keep their submission order.
		draw.Distance = -(m_Camera.View * glm::vec4(center / static_cast<float>(count), 1.0f)).z;
		draw.Sequence = static_cast<uint32_t>(m_SpriteDraws.size());
		draw.FirstVertex = static_cast<uint32_t>(m_SpriteVertices.size());
		draw.VertexCount = static_cast<uint32_t>(count);
		// A sprite shader of another kind, or one that didn't compile, leaves the sprite as it is; one with
		// vertex() needs the sprite's matrix to place what it moves.
		if (shader && shader->GetKind() == CustomShaderKind::Sprite && shader->HasReadyShader()
			&& (world || !shader->GetShader()->GetDescription().HasVertex))
		{
			SpriteShaderDraw custom;
			custom.Shader = shader->GetShader();
			custom.Settings = shader->PackSettings();
			custom.Textures = shader->GetSlotTextures();
			for (const auto& [name, value] : shader->GetTextures())
			{
				if (const ShaderSetting* setting = custom.Shader->GetDescription().FindSetting(name))
				{
					if (setting->Type == ShaderSettingType::Texture)
						custom.KeepTextures[setting->TextureSlot] = value.Texture;
				}
			}
			if (world)
				custom.World = *world;
			draw.Shader = static_cast<int32_t>(m_SpriteShaderDraws.size());
			m_SpriteShaderDraws.push_back(std::move(custom));
		}
		m_SpriteVertices.insert(m_SpriteVertices.end(), vertices, vertices + count);
		m_SpriteDraws.push_back(std::move(draw));
		m_Statistics.Sprites += static_cast<uint32_t>(count / 6);
	}

	void SceneRenderer::RenderSprites(nvrhi::ICommandList* commandList)
	{
		if (m_SpriteDraws.empty())
			return;

		// Layer, then order in the layer, then far to near (no depth writes), then the order submitted.
		std::sort(m_SpriteDraws.begin(), m_SpriteDraws.end(), [](const SpriteDraw& a, const SpriteDraw& b)
		{
			if (a.SortingLayer != b.SortingLayer)
				return a.SortingLayer < b.SortingLayer;
			if (a.OrderInLayer != b.OrderInLayer)
				return a.OrderInLayer < b.OrderInLayer;
			if (a.Distance != b.Distance)
				return a.Distance > b.Distance;
			return a.Sequence < b.Sequence;
		});

		// The vertices in drawing order, so neighbors with one texture and filter make one draw. A sprite
		// with a custom shader joins its neighbors only when they share its shader, settings and textures and
		// it has no vertex(), whose matrix is the sprite's own.
		m_SpriteFrame++;
		const float shaderTime = CustomShaders::GetTime();
		struct Batch
		{
			nvrhi::IBindingSet* Set = nullptr;
			nvrhi::IBindingSet* ShaderSet = nullptr;		// Set 1 of a custom shader, else null
			SpriteShaderPipelines* Pipelines = nullptr;
			bool OwnMatrix = false;
			glm::vec4 Params { 0.0f };
			glm::vec4 Rows[3] { glm::vec4(0.0f), glm::vec4(0.0f), glm::vec4(0.0f) };
			uint32_t FirstVertex = 0;
			uint32_t VertexCount = 0;
		};
		std::vector<Batch> batches;
		m_SortedSpriteVertices.clear();
		m_SortedSpriteVertices.reserve(m_SpriteVertices.size());
		for (const SpriteDraw& draw : m_SpriteDraws)
		{
			nvrhi::ITexture* texture = draw.TextureRef->GetHandle();
			nvrhi::IBindingSet* set = draw.Filter == TextureFilter::Nearest ? GetPointTextureBindingSet(texture, draw.TextureRef)
				: GetTextureBindingSet(texture, draw.TextureRef);
			Batch next { set };
			if (draw.Shader >= 0)
			{
				const SpriteShaderDraw& custom = m_SpriteShaderDraws[static_cast<size_t>(draw.Shader)];
				if (SpriteShaderPipelines* pipelines = GetSpriteShaderPipelines(custom.Shader))
				{
					next.Pipelines = pipelines;
					next.ShaderSet = GetSpriteShaderSet(commandList, custom);
					const float width = static_cast<float>(std::max(1u, draw.TextureRef->GetWidth()));
					const float height = static_cast<float>(std::max(1u, draw.TextureRef->GetHeight()));
					next.Params = glm::vec4(shaderTime, 1.0f / width, 1.0f / height, 0.0f);
					if (custom.Shader->GetDescription().HasVertex)
					{
						// The matrix's rows, with its move relative to the camera like the vertices'.
						glm::mat4 world = custom.World;
						world[3] = glm::vec4(ToRelative(glm::vec3(world[3])), 1.0f);
						const glm::mat4 rows = glm::transpose(world);
						next.Rows[0] = rows[0];
						next.Rows[1] = rows[1];
						next.Rows[2] = rows[2];
						next.OwnMatrix = true;
					}
				}
			}
			const uint32_t first = static_cast<uint32_t>(m_SortedSpriteVertices.size());
			m_SortedSpriteVertices.insert(m_SortedSpriteVertices.end(), m_SpriteVertices.begin() + draw.FirstVertex,
				m_SpriteVertices.begin() + draw.FirstVertex + draw.VertexCount);
			if (!batches.empty() && batches.back().Set == set && batches.back().ShaderSet == next.ShaderSet
				&& batches.back().Pipelines == next.Pipelines && !next.OwnMatrix && !batches.back().OwnMatrix)
				batches.back().VertexCount += draw.VertexCount;
			else
			{
				next.FirstVertex = first;
				next.VertexCount = draw.VertexCount;
				batches.push_back(next);
			}
		}

		if (m_SortedSpriteVertices.size() > m_SpriteVertexCapacity)
		{
			m_SpriteVertexCapacity = std::max<size_t>(m_SortedSpriteVertices.size() * 2, 6 * 1024);
			m_SpriteVertexBuffer = Renderer::GetDevice()->createBuffer(nvrhi::BufferDesc()
				.setByteSize(m_SpriteVertexCapacity * sizeof(SpriteVertex))
				.setIsVertexBuffer(true)
				.setInitialState(nvrhi::ResourceStates::VertexBuffer)
				.setKeepInitialState(true)
				.setDebugName("SpriteVertices"));
		}
		for (SpriteVertex& vertex : m_SortedSpriteVertices)
			vertex.Position = ToRelative(vertex.Position);
		commandList->writeBuffer(m_SpriteVertexBuffer, m_SortedSpriteVertices.data(), m_SortedSpriteVertices.size() * sizeof(SpriteVertex));

		// Colors and IDs in sorted order without writing depth (a higher layer goes over a nearer sprite),
		// then the depth of all of them.
		// The SDR copy's colors come right after the final image's, before the depth pass, so both see the same depth.
		enum class SpritePass { Color, ID, Depth };
		for (const auto& [pass, framebuffer] : { std::pair(SpritePass::Color, m_FinalDepthFramebuffer.Get()),
			std::pair(SpritePass::Color, m_DrawSDRCopy ? m_SDRDepthFramebuffer.Get() : nullptr),
			std::pair(SpritePass::ID, m_EntityIDDepthFramebuffer.Get()), std::pair(SpritePass::Depth, m_EntityIDDepthFramebuffer.Get()) })
		{
			if (!framebuffer)
				continue;
			for (const Batch& batch : batches)
			{
				nvrhi::GraphicsState state;
				if (batch.Pipelines)
				{
					state.pipeline = pass == SpritePass::Color ? batch.Pipelines->Color.Get()
						: pass == SpritePass::ID ? batch.Pipelines->ID.Get() : batch.Pipelines->Depth.Get();
					state.bindings = { batch.Set, batch.ShaderSet };
				}
				else
				{
					state.pipeline = pass == SpritePass::Color ? m_SpritePipeline.Get() : pass == SpritePass::ID ? m_SpriteIDPipeline.Get() : m_SpriteDepthPipeline.Get();
					state.bindings = { batch.Set };
				}
				state.framebuffer = framebuffer;
				state.viewport.addViewportAndScissorRect(nvrhi::Viewport(static_cast<float>(m_ViewportWidth), static_cast<float>(m_ViewportHeight)));
				state.vertexBuffers = { nvrhi::VertexBufferBinding().setBuffer(m_SpriteVertexBuffer).setSlot(0).setOffset(0) };
				commandList->setGraphicsState(state);
				ShaderInterop::TextData constants {};
				constants.ViewProjection = m_DisplayViewProjection;
				constants.Params = batch.Params;
				constants.Params2 = batch.Rows[0];
				constants.Params3 = batch.Rows[1];
				constants.Params4 = batch.Rows[2];
				commandList->setPushConstants(&constants, sizeof(constants));
				commandList->draw(nvrhi::DrawArguments().setVertexCount(batch.VertexCount).setStartVertexLocation(batch.FirstVertex));
				m_Statistics.DrawCalls++;
			}
		}
	}

	SceneRenderer::SpriteShaderPipelines* SceneRenderer::GetSpriteShaderPipelines(const Ref<CustomShader>& shader)
	{
		if (!shader || !shader->IsReady() || shader->GetKind() != CustomShaderKind::Sprite)
			return nullptr;
		auto [found, added] = m_SpriteShaderPipelines.try_emplace(shader->GetID());
		SpriteShaderPipelines& pipelines = found->second;
		if (!added)
			return pipelines.Failed ? nullptr : &pipelines;
		pipelines.Shader = shader;

		// The built-in sprite passes' states, with the shader's stages and its settings in set 1.
		nvrhi::IDevice* device = Renderer::GetDevice();
		nvrhi::GraphicsPipelineDesc desc;
		desc.VS = shader->GetShader(CustomShaderStage::SpriteVertex);
		desc.PS = shader->GetShader(CustomShaderStage::SpriteFragment);
		desc.inputLayout = m_SpriteShaderInputLayout;
		desc.bindingLayouts = { Renderer::GetTextBindingLayout(), m_SpriteShaderLayout };
		desc.renderState = m_SpriteState;
		nvrhi::IShader* idShader = shader->GetShader(CustomShaderStage::SpriteID);
		if (desc.VS && desc.PS && idShader)
		{
			pipelines.Color = device->createGraphicsPipeline(desc, nvrhi::FramebufferInfo().addColorFormat(c_LDRFormat).setDepthFormat(c_DepthFormat));
			desc.PS = idShader;
			desc.renderState.blendState.targets[0] = nvrhi::BlendState::RenderTarget();
			pipelines.ID = device->createGraphicsPipeline(desc, nvrhi::FramebufferInfo().addColorFormat(c_EntityIDFormat).setDepthFormat(c_DepthFormat));
			desc.renderState.depthStencilState.setDepthWriteEnable(true);
			desc.renderState.blendState.targets[0] = nvrhi::BlendState::RenderTarget().setColorWriteMask(nvrhi::ColorMask(0));
			pipelines.Depth = device->createGraphicsPipeline(desc, nvrhi::FramebufferInfo().addColorFormat(c_EntityIDFormat).setDepthFormat(c_DepthFormat));
		}
		if (!pipelines.Color || !pipelines.ID || !pipelines.Depth)
		{
			pipelines.Failed = true;
			BW_CORE_ERROR("The GPU couldn't make a pipeline for the custom shader '{}': its sprites are drawn as they are", shader->GetPath());
			return nullptr;
		}
		return &pipelines;
	}

	nvrhi::IBindingSet* SceneRenderer::GetSpriteShaderSet(nvrhi::ICommandList* commandList, const SpriteShaderDraw& draw)
	{
		// Keyed by everything in the set: sprites with the same shader, values and textures share one.
		std::string key(reinterpret_cast<const char*>(draw.Settings.data()), draw.Settings.size());
		const uint64_t shaderID = draw.Shader->GetID();
		key.append(reinterpret_cast<const char*>(&shaderID), sizeof(shaderID));
		for (nvrhi::ITexture* texture : draw.Textures)
			key.append(reinterpret_cast<const char*>(&texture), sizeof(texture));
		auto [found, added] = m_SpriteShaderSets.try_emplace(std::move(key));
		SpriteShaderSet& entry = found->second;
		entry.LastFrame = m_SpriteFrame;
		if (!added)
			return entry.Set;
		nvrhi::IDevice* device = Renderer::GetDevice();
		entry.Settings = device->createBuffer(nvrhi::BufferDesc()
			.setByteSize(CustomShaders::c_MaxSettingsBytes)
			.setIsConstantBuffer(true)
			.setInitialState(nvrhi::ResourceStates::ConstantBuffer)
			.setKeepInitialState(true)
			.setDebugName("SpriteShaderSettings"));
		commandList->writeBuffer(entry.Settings, draw.Settings.data(), draw.Settings.size());
		nvrhi::BindingSetDesc desc;
		desc.addItem(nvrhi::BindingSetItem::ConstantBuffer(CustomShaders::c_SettingsBinding, entry.Settings));
		for (uint32_t slot = 0; slot < CustomShaders::c_MaxTextures; slot++)
			desc.addItem(nvrhi::BindingSetItem::Texture_SRV(CustomShaders::c_FirstTextureBinding + slot, draw.Textures[slot]));
		desc.addItem(nvrhi::BindingSetItem::Sampler(CustomShaders::c_SamplerBinding, Renderer::GetLinearWrapSampler()));
		entry.Set = device->createBindingSet(desc, m_SpriteShaderLayout);
		return entry.Set;
	}

	void SceneRenderer::RenderText(nvrhi::ICommandList* commandList)
	{
		if (m_TextDraws.empty())
			return;

		if (m_TextVertices.size() > m_TextVertexCapacity)
		{
			m_TextVertexCapacity = std::max<size_t>(m_TextVertices.size() * 2, 6 * 1024);
			m_TextVertexBuffer = Renderer::GetDevice()->createBuffer(nvrhi::BufferDesc()
				.setByteSize(m_TextVertexCapacity * sizeof(TextVertex))
				.setIsVertexBuffer(true)
				.setInitialState(nvrhi::ResourceStates::VertexBuffer)
				.setKeepInitialState(true)
				.setDebugName("TextVertices"));
		}
		for (TextVertex& vertex : m_TextVertices)
			vertex.Position = ToRelative(vertex.Position);
		commandList->writeBuffer(m_TextVertexBuffer, m_TextVertices.data(), m_TextVertices.size() * sizeof(TextVertex));

		// Without depth writes, nearer text must be drawn last to land on top.
		std::stable_sort(m_TextDraws.begin(), m_TextDraws.end(), [](const TextDraw& a, const TextDraw& b) { return a.Distance > b.Distance; });

		ShaderInterop::TextData constants;
		constants.ViewProjection = m_DisplayViewProjection;
		for (const auto& [pipeline, framebuffer] : { std::pair(m_TextPipeline.Get(), m_FinalDepthFramebuffer.Get()),
			std::pair(m_TextPipeline.Get(), m_DrawSDRCopy ? m_SDRDepthFramebuffer.Get() : nullptr),
			std::pair(m_TextIDPipeline.Get(), m_EntityIDDepthFramebuffer.Get()) })
		{
			if (!framebuffer)
				continue;
			for (const TextDraw& draw : m_TextDraws)
			{
				nvrhi::GraphicsState state;
				state.pipeline = pipeline;
				state.framebuffer = framebuffer;
				state.viewport.addViewportAndScissorRect(nvrhi::Viewport(static_cast<float>(m_ViewportWidth), static_cast<float>(m_ViewportHeight)));
				state.bindings = { GetTextBindingSet(draw.FontRef) };
				state.vertexBuffers = { nvrhi::VertexBufferBinding().setBuffer(m_TextVertexBuffer).setSlot(0).setOffset(0) };
				commandList->setGraphicsState(state);
				constants.Params = glm::vec4(draw.FontRef->GetDistanceRange(), 0.0f, 0.0f, 0.0f);
				commandList->setPushConstants(&constants, sizeof(constants));
				commandList->draw(nvrhi::DrawArguments().setVertexCount(draw.VertexCount).setStartVertexLocation(draw.FirstVertex));
				m_Statistics.DrawCalls++;
			}
		}
	}

	void SceneRenderer::RenderOverlays(nvrhi::ICommandList* commandList)
	{
		const glm::mat4 viewProjection = m_UnjitteredProjection * m_Camera.View;

		if (m_Settings.ShowGrid)
		{
			GridConstants grid;
			grid.ViewProjection = viewProjection;
			grid.InverseViewProjection = glm::inverse(viewProjection);
			grid.CameraPosition = glm::vec4(m_Camera.Position, 1.0f);
			const float cellSize = std::max(m_Settings.GridCellSize, 1.0e-4f);
			grid.Params = glm::vec4(cellSize, std::max(150.0f, std::abs(m_Camera.Position.y) * 30.0f),
				cellSize * static_cast<float>(std::clamp(m_Settings.GridMajorEvery, 1, 1000)), m_Settings.GridOnXY ? 1.0f : 0.0f);
			grid.MinorColor = glm::vec4(0.55f, 0.57f, 0.62f, 0.22f);
			grid.MajorColor = glm::vec4(0.62f, 0.64f, 0.70f, 0.42f);
			commandList->writeBuffer(m_GridConstants, &grid, sizeof(grid));
			DrawFullscreen(commandList, m_GridPipeline, m_FinalDepthFramebuffer, m_GridSet, m_ViewportWidth, m_ViewportHeight);
		}

		if (!m_LineVertices.empty())
		{
			if (m_LineVertices.size() > m_LineVertexCapacity)
			{
				m_LineVertexCapacity = std::max<size_t>(m_LineVertices.size() * 2, 4096);
				m_LineVertexBuffer = Renderer::GetDevice()->createBuffer(nvrhi::BufferDesc()
					.setByteSize(m_LineVertexCapacity * sizeof(LineVertex))
					.setIsVertexBuffer(true)
					.setInitialState(nvrhi::ResourceStates::VertexBuffer)
					.setKeepInitialState(true)
					.setDebugName("DebugLines"));
			}
			for (LineVertex& vertex : m_LineVertices)
				vertex.Position = ToRelative(vertex.Position);
			commandList->writeBuffer(m_LineVertexBuffer, m_LineVertices.data(), m_LineVertices.size() * sizeof(LineVertex));

			// Debug lines are part of what the player sees, so the SDR copy gets them too.
			for (nvrhi::IFramebuffer* framebuffer : { m_FinalDepthFramebuffer.Get(), m_DrawSDRCopy ? m_SDRDepthFramebuffer.Get() : nullptr })
			{
				if (!framebuffer)
					continue;
				nvrhi::GraphicsState state;
				state.pipeline = m_LinePipeline;
				state.framebuffer = framebuffer;
				state.viewport.addViewportAndScissorRect(nvrhi::Viewport(static_cast<float>(m_ViewportWidth), static_cast<float>(m_ViewportHeight)));
				state.bindings = { m_LineSet };
				state.vertexBuffers = { nvrhi::VertexBufferBinding().setBuffer(m_LineVertexBuffer).setSlot(0).setOffset(0) };
				commandList->setGraphicsState(state);
				commandList->setPushConstants(&m_DisplayViewProjection, sizeof(m_DisplayViewProjection));
				commandList->draw(nvrhi::DrawArguments().setVertexCount(static_cast<uint32_t>(m_LineVertices.size())));
			}
		}
	}

	void SceneRenderer::RenderSelectionOutline(nvrhi::ICommandList* commandList)
	{
		// Last, so selected UI (drawn into the entity ID image too) gets its outline on top.
		if (m_Settings.ShowSelectionOutline && !m_SelectedEntities.empty())
		{
			OutlineConstants outline {};
			outline.Color = m_Settings.OutlineColor;
			const uint32_t count = static_cast<uint32_t>(std::min<size_t>(m_SelectedEntities.size(), 32));
			// The glow reaches about 12 pixels at 1080p and scales with the image, so it looks alike at any size.
			const float glow = m_Settings.ShowSelectionGlow ? std::max(std::round(12.0f * static_cast<float>(m_ViewportHeight) / 1080.0f), 4.0f) : 0.0f;
			outline.Params = glm::vec4(2.0f, static_cast<float>(count), glow, 0.0f);
			for (uint32_t i = 0; i < count; i++)
				outline.SelectedIDs[i / 4][static_cast<int>(i % 4)] = m_SelectedEntities[i];
			commandList->writeBuffer(m_OutlineConstants, &outline, sizeof(outline));
			DrawFullscreen(commandList, m_OutlinePipeline, m_FinalFramebuffer, m_OutlineSet, m_ViewportWidth, m_ViewportHeight);
		}
	}

	void SceneRenderer::RenderColorFilter(nvrhi::ICommandList* commandList)
	{
		if (m_ColorFilter == glm::mat3(1.0f))
			return;
		const nvrhi::TextureDesc& finalDesc = m_FinalTexture->getDesc();
		if (!m_ColorFilterSource || m_ColorFilterSource->getDesc().width != finalDesc.width || m_ColorFilterSource->getDesc().height != finalDesc.height)
		{
			nvrhi::TextureDesc desc = finalDesc;
			desc.debugName = "ColorFilterSource";
			desc.isRenderTarget = false;
			desc.initialState = nvrhi::ResourceStates::ShaderResource;
			desc.keepInitialState = true;
			m_ColorFilterSource = Renderer::GetDevice()->createTexture(desc);
			m_ColorFilterSet = CreatePostProcessSet(m_ColorFilterConstants, { m_ColorFilterSource });
		}
		const glm::vec4 columns[3] = { glm::vec4(m_ColorFilter[0], 0.0f), glm::vec4(m_ColorFilter[1], 0.0f), glm::vec4(m_ColorFilter[2], 0.0f) };
		commandList->writeBuffer(m_ColorFilterConstants, columns, sizeof(columns));
		// The SDR copy for screenshots gets the same filter, so a screenshot shows what the player sees.
		const auto filter = [&](nvrhi::ITexture* image, nvrhi::IFramebuffer* framebuffer)
		{
			commandList->copyTexture(m_ColorFilterSource, nvrhi::TextureSlice(), image, nvrhi::TextureSlice());
			DrawFullscreen(commandList, m_ColorFilterPipeline, framebuffer, m_ColorFilterSet, m_ViewportWidth, m_ViewportHeight);
		};
		filter(m_FinalTexture, m_FinalFramebuffer);
		if (m_DrawSDRCopy && m_SDRTexture)
			filter(m_SDRTexture, m_SDRFramebuffer);
	}

	nvrhi::IBindingSet* SceneRenderer::PrepareCustomShaderSet(nvrhi::ICommandList* commandList, CustomShaderSet& set, const ShaderParameters& parameters,
		const char* name)
	{
		nvrhi::IBuffer* settings = set.Settings.Update(commandList, parameters, name);
		const uint64_t shaderID = parameters.GetShader()->GetID();
		if (!set.Set || set.BoundBuffer != settings || set.BindingsVersion != parameters.GetBindingsVersion() || set.ShaderID != shaderID)
		{
			nvrhi::BindingSetDesc desc;
			desc.addItem(nvrhi::BindingSetItem::ConstantBuffer(0, m_FrameBuffer));
			set.Settings.AddBindings(desc, parameters, Renderer::GetLinearWrapSampler());
			set.Set = Renderer::GetDevice()->createBindingSet(desc, Renderer::GetEffectShaderBindingLayout());
			set.BoundBuffer = settings;
			set.BindingsVersion = parameters.GetBindingsVersion();
			set.ShaderID = shaderID;
		}
		return set.Set;
	}

	nvrhi::IGraphicsPipeline* SceneRenderer::GetScreenEffectPipeline(const Ref<CustomShader>& shader)
	{
		auto [found, added] = m_ScreenEffectPipelines.try_emplace(shader->GetID());
		if (added)
		{
			nvrhi::GraphicsPipelineDesc desc;
			desc.VS = Renderer::GetShader("Fullscreen.vert");
			desc.PS = shader->GetShader(CustomShaderStage::ScreenFragment);
			desc.primType = nvrhi::PrimitiveType::TriangleList;
			desc.bindingLayouts = { Renderer::GetPostProcessBindingLayout(), Renderer::GetEffectShaderBindingLayout() };
			desc.renderState.rasterState.setCullNone().setDepthClipEnable(true);
			desc.renderState.depthStencilState.setDepthTestEnable(false).setDepthWriteEnable(false);
			if (desc.PS)
				found->second = Renderer::GetDevice()->createGraphicsPipeline(desc, nvrhi::FramebufferInfo().addColorFormat(c_LDRFormat));
			if (!found->second)
				BW_CORE_ERROR("The GPU couldn't make a pipeline for the screen shader '{}': its effects are skipped", shader->GetPath());
		}
		return found->second;
	}

	void SceneRenderer::RenderScreenEffects(nvrhi::ICommandList* commandList)
	{
		// Pipelines of shaders no effect uses any more (removed, or reloaded under a new ID) go.
		std::erase_if(m_ScreenEffectPipelines, [this](const auto& entry)
		{
			return std::none_of(m_ScreenEffects.begin(), m_ScreenEffects.end(),
				[&](const ShaderParameters& effect) { return effect.GetShader() && effect.GetShader()->GetID() == entry.first; });
		});
		if (m_ScreenEffectStates.size() > m_ScreenEffects.size())
			m_ScreenEffectStates.resize(m_ScreenEffects.size());
		const bool any = std::any_of(m_ScreenEffects.begin(), m_ScreenEffects.end(), [](const ShaderParameters& effect) { return effect.HasReadyShader(); });
		if (!any)
		{
			// No effects any more: the copy of the image and the set holding the depth texture go too.
			m_ScreenEffectSet = nullptr;
			m_ScreenEffectSource = nullptr;
			m_ScreenEffectDepth = nullptr;
			return;
		}
		if (!m_Settings.ShowScreenEffects)
			return;

		const nvrhi::TextureDesc& finalDesc = m_FinalTexture->getDesc();
		if (!m_ScreenEffectSource || m_ScreenEffectSource->getDesc().width != finalDesc.width || m_ScreenEffectSource->getDesc().height != finalDesc.height
			|| m_ScreenEffectDepth != m_DisplayDepthTexture.Get())
		{
			nvrhi::TextureDesc desc = finalDesc;
			desc.debugName = "ScreenEffectSource";
			desc.isRenderTarget = false;
			desc.initialState = nvrhi::ResourceStates::ShaderResource;
			desc.keepInitialState = true;
			m_ScreenEffectSource = Renderer::GetDevice()->createTexture(desc);
			m_ScreenEffectDepth = m_DisplayDepthTexture.Get();
			m_ScreenEffectSet = CreatePostProcessSet(m_ScreenEffectConstants, { m_ScreenEffectSource, m_DisplayDepthTexture });
		}

		ShaderInterop::ScreenEffectData data;
		data.InverseProjection = glm::inverse(m_UnjitteredProjection);
		data.Screen = glm::vec4(1.0f / static_cast<float>(m_ViewportWidth), 1.0f / static_cast<float>(m_ViewportHeight), m_Camera.NearClip, m_Camera.FarClip);
		data.Time = glm::vec4(CustomShaders::GetTime(), 0.0f, 0.0f, 0.0f);
		commandList->writeBuffer(m_ScreenEffectConstants, &data, sizeof(data));

		m_ScreenEffectStates.resize(m_ScreenEffects.size());
		for (size_t index = 0; index < m_ScreenEffects.size(); index++)
		{
			const ShaderParameters& effect = m_ScreenEffects[index];
			if (!effect.HasReadyShader())
				continue;
			nvrhi::IGraphicsPipeline* pipeline = GetScreenEffectPipeline(effect.GetShader());
			if (!pipeline)
				continue;
			nvrhi::IBindingSet* effectSet = PrepareCustomShaderSet(commandList, m_ScreenEffectStates[index], effect, "ScreenEffectSettings");
			// Each effect reads a copy of the image so far and draws over it; the SDR copy for screenshots gets
			// the same, so a screenshot shows what the player sees.
			const auto draw = [&](nvrhi::ITexture* image, nvrhi::IFramebuffer* framebuffer)
			{
				commandList->copyTexture(m_ScreenEffectSource, nvrhi::TextureSlice(), image, nvrhi::TextureSlice());
				nvrhi::GraphicsState graphics;
				graphics.pipeline = pipeline;
				graphics.framebuffer = framebuffer;
				graphics.viewport.addViewportAndScissorRect(nvrhi::Viewport(static_cast<float>(m_ViewportWidth), static_cast<float>(m_ViewportHeight)));
				graphics.bindings = { m_ScreenEffectSet, effectSet };
				commandList->setGraphicsState(graphics);
				commandList->draw(nvrhi::DrawArguments().setVertexCount(3));
			};
			draw(m_FinalTexture, m_FinalFramebuffer);
			if (m_DrawSDRCopy && m_SDRTexture)
				draw(m_SDRTexture, m_SDRFramebuffer);
		}
	}

	void SceneRenderer::AddUIQuad(nvrhi::IBindingSet* set, float distanceRange, const glm::vec4* clipRect, const UIVertex (&corners)[4])
	{
		glm::ivec4 scissor(0, 0, static_cast<int>(m_ViewportWidth), static_cast<int>(m_ViewportHeight));
		if (clipRect)
		{
			// Whole pixels the clip rectangle touches, inside the viewport.
			scissor = glm::ivec4(
				std::max(scissor.x, static_cast<int>(std::floor(clipRect->x))), std::max(scissor.y, static_cast<int>(std::floor(clipRect->y))),
				std::min(scissor.z, static_cast<int>(std::ceil(clipRect->z))), std::min(scissor.w, static_cast<int>(std::ceil(clipRect->w))));
			if (scissor.x >= scissor.z || scissor.y >= scissor.w)
				return;
		}

		// Consecutive quads with the same texture, range and clip share one draw.
		if (m_UIDraws.empty() || m_UIDraws.back().Set != set || m_UIDraws.back().DistanceRange != distanceRange
			|| m_UIDraws.back().Scissor != scissor)
		{
			UIDraw draw;
			draw.Set = set;
			draw.DistanceRange = distanceRange;
			draw.Scissor = scissor;
			draw.FirstVertex = static_cast<uint32_t>(m_UIVertices.size());
			m_UIDraws.push_back(draw);
		}
		for (int index : { 0, 1, 2, 0, 2, 3 })
			m_UIVertices.push_back(corners[index]);
		m_UIDraws.back().VertexCount += 6;
	}

	void SceneRenderer::SubmitUIRect(const glm::vec2& min, const glm::vec2& max, const UIRectStyle& style, const Ref<Texture2D>& texture,
		uint32_t entityID, const glm::vec4* clipRect, const glm::vec4& uvRect)
	{
		if (!m_Settings.ShowUI || max.x <= min.x || max.y <= min.y)
			return;
		const bool hasBorder = style.BorderWidth > 0.0f && style.BorderColor.a > 0.0f;
		if (style.Color.a <= 0.0f && !hasBorder)
			return;

		// Created here, before EndScene opens the frame's command list.
		const Ref<Texture2D>& image = texture ? texture : Renderer::GetWhiteTexture();
		nvrhi::IBindingSet* set = GetTextureBindingSet(image->GetHandle(), image);

		const glm::vec2 center = (min + max) * 0.5f;
		const glm::vec2 halfSize = (max - min) * 0.5f;
		const glm::vec4 params(std::max(style.CornerRadius, 0.0f), hasBorder ? style.BorderWidth : 0.0f, 0.0f, 0.0f);
		UIVertex corners[4];
		const glm::vec2 positions[4] = { min, { max.x, min.y }, max, { min.x, max.y } };
		const glm::vec2 texCoords[4] = { { uvRect.x, uvRect.y }, { uvRect.z, uvRect.y }, { uvRect.z, uvRect.w }, { uvRect.x, uvRect.w } };
		for (int i = 0; i < 4; i++)
		{
			corners[i].Position = positions[i];
			corners[i].TexCoord = texCoords[i];
			corners[i].Color = style.Color;
			corners[i].Color2 = style.BorderColor;
			corners[i].Shape = glm::vec4(positions[i] - center, halfSize);
			corners[i].Params = params;
			corners[i].EntityID = entityID;
		}
		AddUIQuad(set, 0.0f, clipRect, corners);
	}

	void SceneRenderer::SubmitUIText(const Ref<Font>& font, const TextLayout& layout, const glm::vec2& origin, const TextStyle& style,
		uint32_t entityID, const glm::vec4* clipRect)
	{
		if (!m_Settings.ShowUI || !font || layout.Quads.empty())
			return;
		nvrhi::IBindingSet* set = GetTextBindingSet(font);
		const float outlineWidth = std::clamp(style.OutlineWidth * font->GetGlyphSize() / font->GetDistanceRange(), 0.0f, 0.49f);
		for (const TextGlyphQuad& glyph : layout.Quads)
		{
			const glm::vec4 color = style.Color * glyph.Color;
			const bool ownOutline = glyph.OutlineWidth >= 0.0f;
			const glm::vec4 outlineColor = ownOutline ? glyph.OutlineColor : style.OutlineColor;
			const glm::vec4 params(0.0f, 0.0f,
				ownOutline ? std::clamp(glyph.OutlineWidth * font->GetGlyphSize() / font->GetDistanceRange(), 0.0f, 0.49f) : outlineWidth, 1.0f);
			const glm::vec2 min = origin + glyph.Min, max = origin + glyph.Max;
			const glm::vec2 positions[4] = { min, { max.x, min.y }, max, { min.x, max.y } };
			const glm::vec2 texCoords[4] = { glyph.UVMin, { glyph.UVMax.x, glyph.UVMin.y }, glyph.UVMax, { glyph.UVMin.x, glyph.UVMax.y } };
			UIVertex corners[4];
			for (int i = 0; i < 4; i++)
			{
				corners[i].Position = positions[i];
				corners[i].TexCoord = texCoords[i];
				corners[i].Color = color;
				corners[i].Color2 = glm::vec4(glm::vec3(outlineColor), outlineColor.a * color.a);
				corners[i].Shape = glm::vec4(0.0f);
				corners[i].Params = params;
				corners[i].EntityID = entityID;
			}
			AddUIQuad(set, font->GetDistanceRange(), clipRect, corners);
		}
	}

	void SceneRenderer::RenderUI(nvrhi::ICommandList* commandList)
	{
		if (m_UIDraws.empty())
			return;

		if (m_UIVertices.size() > m_UIVertexCapacity)
		{
			m_UIVertexCapacity = std::max<size_t>(m_UIVertices.size() * 2, 6 * 1024);
			m_UIVertexBuffer = Renderer::GetDevice()->createBuffer(nvrhi::BufferDesc()
				.setByteSize(m_UIVertexCapacity * sizeof(UIVertex))
				.setIsVertexBuffer(true)
				.setInitialState(nvrhi::ResourceStates::VertexBuffer)
				.setKeepInitialState(true)
				.setDebugName("UIVertices"));
		}
		commandList->writeBuffer(m_UIVertexBuffer, m_UIVertices.data(), m_UIVertices.size() * sizeof(UIVertex));

		// Pixels to clip space: x right, y down from the top-left, Y-up clip space.
		const float width = static_cast<float>(m_ViewportWidth), height = static_cast<float>(m_ViewportHeight);
		ShaderInterop::TextData constants;
		constants.ViewProjection = glm::mat4(1.0f);
		constants.ViewProjection[0][0] = 2.0f / width;
		constants.ViewProjection[1][1] = -2.0f / height;
		constants.ViewProjection[3] = glm::vec4(-1.0f, 1.0f, 0.0f, 1.0f);
		for (const auto& [pipeline, framebuffer] : { std::pair(m_UIPipeline.Get(), m_FinalFramebuffer.Get()),
			std::pair(m_UIPipeline.Get(), m_DrawSDRCopy ? m_SDRFramebuffer.Get() : nullptr),
			std::pair(m_UIIDPipeline.Get(), m_EntityIDFramebuffer.Get()) })
		{
			if (!framebuffer)
				continue;
			for (const UIDraw& draw : m_UIDraws)
			{
				nvrhi::GraphicsState state;
				state.pipeline = pipeline;
				state.framebuffer = framebuffer;
				state.viewport.addViewport(nvrhi::Viewport(width, height));
				state.viewport.addScissorRect(nvrhi::Rect(draw.Scissor.x, draw.Scissor.z, draw.Scissor.y, draw.Scissor.w));
				state.bindings = { draw.Set };
				state.vertexBuffers = { nvrhi::VertexBufferBinding().setBuffer(m_UIVertexBuffer).setSlot(0).setOffset(0) };
				commandList->setGraphicsState(state);
				constants.Params = glm::vec4(draw.DistanceRange, 0.0f, 0.0f, 0.0f);
				commandList->setPushConstants(&constants, sizeof(constants));
				commandList->draw(nvrhi::DrawArguments().setVertexCount(draw.VertexCount).setStartVertexLocation(draw.FirstVertex));
				m_Statistics.DrawCalls++;
			}
		}
	}

	nvrhi::ITexture* SceneRenderer::GetFinalImage() const
	{
		return m_FinalTexture;
	}

	nvrhi::ITexture* SceneRenderer::GetScreenshotImage() const
	{
		return m_DrawSDRCopy && m_SDRTexture ? m_SDRTexture.Get() : m_FinalTexture.Get();
	}

	nvrhi::ITexture* SceneRenderer::GetEntityIDImage() const
	{
		return m_DisplayEntityIDTexture;
	}

	nvrhi::ITexture* SceneRenderer::GetHDRImage() const
	{
		return m_DisplayHDRTexture;
	}

	uint32_t SceneRenderer::ReadEntityID(uint32_t x, uint32_t y) const
	{
		return Renderer::ReadbackPixelUInt(m_DisplayEntityIDTexture, x, y);
	}

}
