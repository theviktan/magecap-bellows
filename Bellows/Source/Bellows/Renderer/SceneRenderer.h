#pragma once

#include "Bellows/Core/Base.h"
#include "Bellows/Math/AABB.h"
#include "Bellows/Renderer/AreaLights.h"
#include "Bellows/Renderer/Environment.h"
#include "Bellows/Renderer/HDROutput.h"
#include "Bellows/Renderer/LightProbes.h"
#include "Bellows/Renderer/Material.h"
#include "Bellows/Renderer/Mesh.h"
#include "Bellows/Renderer/ShaderInterop.h"
#include "Bellows/Renderer/ShaderParameters.h"
#include "Bellows/Renderer/TerrainRenderData.h"
#include "Bellows/Renderer/Texture.h"
#include "Bellows/Text/Font.h"
#include "Bellows/Text/TextLayout.h"

#include <glm/glm.hpp>
#include <nvrhi/nvrhi.h>

#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace Bellows {

	class GpuTimer;
	class GpuParticleEmitter;
	class OcclusionBuffer;

	enum class Tonemapper : uint8_t
	{
		ACES = 0,
		AgX,
		Reinhard,
		None,
	};

	const char* TonemapperToString(Tonemapper tonemapper);
	Tonemapper TonemapperFromString(std::string_view text);

	struct SceneRendererSettings
	{
		// Shadows (directional light, cascaded)
		bool ShadowsEnabled = true;
		uint32_t ShadowMapSize = 2048;
		uint32_t CascadeCount = 4;
		float ShadowDistance = 80.0f;
		float CascadeSplitLambda = 0.85f;
		float ShadowSoftness = 0.03f;		// Light angular size; larger = softer penumbrae
		float ShadowBias = 0.0003f;
		float ShadowNormalBias = 1.5f;		// In shadow-map texels

		// Fog: thickens with distance, and optionally lies low (thick up to FogHeight, thinning above it)
		bool FogEnabled = false;
		glm::vec3 FogColor { 0.62f, 0.68f, 0.76f };	// Linear
		float FogDensity = 0.01f;			// Per meter: about 1 / the distance where it's two-thirds thick
		float FogStart = 0.0f;				// Meters from the camera before it begins
		float FogHeight = 0.0f;				// World height it's thick up to
		float FogHeightFalloff = 0.0f;		// How fast it thins above FogHeight, per meter; 0 = the same everywhere
		float FogSunScatter = 0.0f;			// How much brighter it is looking toward the sun
		float FogMaxOpacity = 1.0f;			// The most it hides, 0 to 1
		float FogSky = 1.0f;				// How much it covers the sky, 0 to 1

		// Temporal anti-aliasing: each frame is shifted by a fraction of a pixel and blended with the
		// last ones, moved to where things are now, for smooth edges that don't shimmer
		bool TAAEnabled = false;

		// Upscaling: the scene is drawn at RenderScale of the view's width and height, then brought up to
		// full size (by TAA, over the frames, when it's on; by a sharp filter when it isn't). Sprites,
		// text, game UI and the editor's overlays are drawn at full size.
		float RenderScale = 1.0f;		// 0.5 to 1
		// Sharpens the finished picture, 0 to 1. It's applied when TAA is on or the render scale is below
		// 1, which both soften the picture a little.
		float Sharpness = 0.25f;

		// Screen-space reflections: smooth surfaces reflect what's on screen (the sky's reflection elsewhere)
		bool SSREnabled = false;
		float SSRMaxRoughness = 0.5f;	// Rougher surfaces keep only the sky's reflection
		float SSRMaxDistance = 50.0f;	// Meters a reflection ray looks
		float SSRThickness = 0.5f;		// Meters a surface is taken to be thick behind what the camera sees
		uint32_t SSRSteps = 48;			// 8 to 256: more find thin things and cost more
		float SSRStrength = 1.0f;		// 0 to 1
		uint32_t ShadowPCFSamples = 16;

		// Contact shadows: the sun's small shadows the shadow map misses, from the depth buffer
		bool ContactShadowsEnabled = false;
		float ContactShadowLength = 0.5f;		// Meters it looks toward the sun from each surface
		float ContactShadowThickness = 0.1f;	// Meters a surface is taken to be thick behind what's seen of it
		float ContactShadowStrength = 1.0f;		// 0 to 1
		uint32_t ContactShadowSteps = 16;		// 4 to 64

		// Area lights' shadows: the nearest four area lights that cast shadows each render six faces this
		// size (the faces behind a one-sided light are left out)
		uint32_t AreaShadowMapSize = 512;		// 128 to 2048

		// Ambient occlusion
		bool SSAOEnabled = true;
		bool SSAOHalfResolution = true;
		float SSAORadius = 0.6f;
		float SSAOBias = 0.025f;
		float SSAOPower = 1.6f;
		float SSAOStrength = 1.0f;
		uint32_t SSAOSamples = 16;

		// Bloom
		bool BloomEnabled = true;
		float BloomIntensity = 0.05f;
		float BloomThreshold = 1.0f;
		float BloomKnee = 0.5f;
		float BloomRadius = 1.0f;

		// Tonemapping and post
		float Exposure = 1.0f;
		Tonemapper ToneMapper = Tonemapper::ACES;
		float Vignette = 0.2f;
		bool FXAAEnabled = true;

		// Performance
		bool OcclusionCulling = true;		// Leave out what the biggest things in view hide (the picture stays the same)

		// Editor overlays
		bool ShowGrid = false;
		bool GridOnXY = false;				// The 2D view's grid: on the X-Y plane, behind everything
		float GridCellSize = 1.0f;
		int GridMajorEvery = 10;				// Cells between the grid's heavier lines
		bool ShowSelectionOutline = true;
		bool ShowSelectionGlow = true;		// A faint glow fading out around the selection's outline
		bool ShowUI = true;					// Screen UI (the editor can hide it while editing the 3D scene)
		bool ShowScreenEffects = true;		// The camera's screen effects (the editor can hide them while editing)
		glm::vec4 OutlineColor { 1.0f, 0.52f, 0.12f, 1.0f };
	};

	struct RenderCamera
	{
		glm::mat4 View { 1.0f };
		glm::mat4 Projection { 1.0f };	// Depth 0..1, Y-up clip space (see Math::PerspectiveProjection)
		glm::vec3 Position { 0.0f };
		float NearClip = 0.1f;
		float FarClip = 1000.0f;
	};

	struct DirectionalLightData
	{
		glm::vec3 Direction { 0.0f, -1.0f, 0.0f };	// Direction the light travels
		glm::vec3 Color { 1.0f };
		float Intensity = 3.0f;
		bool CastShadows = true;
	};

	struct PointLightData
	{
		glm::vec3 Position { 0.0f };
		glm::vec3 Color { 1.0f };
		float Intensity = 10.0f;
		float Range = 10.0f;
	};

	struct SpotLightData
	{
		glm::vec3 Position { 0.0f };
		glm::vec3 Direction { 0.0f, -1.0f, 0.0f };
		glm::vec3 Color { 1.0f };
		float Intensity = 10.0f;
		float Range = 10.0f;
		float InnerAngle = glm::radians(20.0f);
		float OuterAngle = glm::radians(30.0f);
	};

	struct AreaLightData
	{
		AreaLightGeometry Geometry;
		glm::vec3 Color { 1.0f };
		float Intensity = 10.0f;
		float Range = 10.0f;
		bool CastShadows = true;
	};

	struct EnvironmentSettings
	{
		Ref<Environment> EnvironmentMap;	// Null = flat ambient color + gradient background
		float Intensity = 1.0f;
		float Rotation = 0.0f;			// Radians around +Y
		float SkyboxBlur = 0.0f;		// Mip level of the radiance map shown as background
		glm::vec3 AmbientColor { 0.03f, 0.035f, 0.04f };
	};

	// How a block of text is drawn. Colors are sRGB with alpha; the outline grows the glyphs outward
	// by OutlineWidth ems (up to half the font's distance range, 0.1 em with the default atlas). The
	// outline's alpha is multiplied by Color's, so text faded out (a fade tween on its color) takes its
	// outline with it.
	struct TextStyle
	{
		glm::vec4 Color { 1.0f };
		glm::vec4 OutlineColor { 0.0f, 0.0f, 0.0f, 1.0f };
		float OutlineWidth = 0.0f;
	};

	// How a screen UI rectangle is drawn. Sizes are in output pixels; colors are sRGB with alpha. The
	// border is drawn inside the rectangle, and the corner radius is capped at half the shorter side.
	struct UIRectStyle
	{
		glm::vec4 Color { 1.0f };
		float CornerRadius = 0.0f;
		float BorderWidth = 0.0f;
		glm::vec4 BorderColor { 0.0f, 0.0f, 0.0f, 1.0f };
	};

	struct SceneRendererStatistics
	{
		uint32_t DrawCalls = 0;
		uint32_t ShadowDrawCalls = 0;
		uint64_t Triangles = 0;
		uint32_t Meshes = 0;
		uint32_t SkinnedMeshes = 0;		// Meshes drawn in a pose (each also counts in Meshes)
		uint32_t PointLights = 0;
		uint32_t SpotLights = 0;
		uint32_t AreaLights = 0;
		uint32_t ShadowedAreaLights = 0;
		uint32_t Particles = 0;
		uint32_t Decals = 0;
		uint32_t Sprites = 0;			// Quads, each nine-slice piece counting as one
		uint32_t OccludedDraws = 0;		// Meshes' parts in view but hidden behind others, left out
		uint32_t OccluderTriangles = 0;	// Triangles drawn into the occlusion buffer
	};

	// One corner of a sprite quad for SubmitSprites (six per quad: two triangles).
	struct SpriteVertex
	{
		glm::vec3 Position { 0.0f };	// World space
		glm::vec2 TexCoord { 0.0f };
		glm::vec4 Color { 1.0f };		// sRGB with alpha, as the finished frame is
		uint32_t EntityID = 0;			// For picking and the selection outline
		glm::vec2 Local { 0.0f };		// The point in the sprite's own units, before its matrix: a custom shader's VERTEX
	};

	// One camera-facing particle for SubmitParticles.
	struct ParticleQuad
	{
		enum class FacingMode : uint8_t
		{
			Camera,		// Toward the camera, turned by Rotation
			Stretched,	// Along Axis (its world velocity) as seen by the camera, Length longer than it is wide
			Flat,		// Lying across the plane whose normal is Axis, turned by Rotation
		};

		glm::vec3 Position { 0.0f };	// World space, the quad's center
		float Size = 0.1f;				// Meters across
		glm::vec4 Color { 1.0f };		// Linear RGB (may be above 1 to glow) and alpha
		glm::vec4 TexRect { 0.0f, 0.0f, 1.0f, 1.0f };	// The part of the texture shown: u0, v0, u1, v1
		float Rotation = 0.0f;			// Radians
		FacingMode Facing = FacingMode::Camera;
		glm::vec3 Axis { 0.0f, 1.0f, 0.0f };	// Stretched: the way it moves; Flat: the plane's normal (world)
		float Length = 0.0f;			// Stretched: meters added to its length along Axis
		// What a particle_draw shader reads (SubmitParticles' 'shader'): its life (0 born to 1 gone),
		// seconds since born, its own 0-1 random, and its number.
		float Life = 0.0f;
		float Age = 0.0f;
		float Random = 0.0f;
		uint32_t Index = 0;
	};

	// One point along a strip (a trail, a ribbon, a beam): where it is, how wide, its color, and how far
	// along the texture it is (U; V runs across the strip, 0 on one edge and 1 on the other).
	struct StripPoint
	{
		glm::vec3 Position { 0.0f };	// World space
		float Width = 0.1f;				// Meters across
		glm::vec4 Color { 1.0f };		// Linear RGB (may be above 1 to glow) and alpha
		float U = 0.0f;
		// The way across the strip, in world space; zero turns it to the camera there.
		glm::vec3 Side { 0.0f };
		// What a particle_draw shader reads as LIFE and AGE here (SubmitStrip's 'shader'): those of the point
		// a trail laid here (0 new to 1 gone, and seconds); a beam's LIFE is 0 and its AGE its own.
		float Life = 0.0f;
		float Age = 0.0f;
	};

	// One corner of an effect surface (an EffectShape): where it is in the world, the way it faces,
	// and where it lies on the surface (U around, V across, each 0 to 1).
	struct EffectVertex
	{
		glm::vec3 Position { 0.0f };
		glm::vec3 Normal { 0.0f, 1.0f, 0.0f };
		glm::vec2 UV { 0.0f };
	};

	// How an effect surface is shaded: unlit, with a scrolling texture, soft edges across V, a rim
	// fade and a noisy dissolve (Particle.frag).
	struct EffectMaterial
	{
		glm::vec4 Color { 1.0f };		// Linear RGB (may be above 1 to glow) and alpha
		bool Additive = true;
		Ref<Texture2D> Texture;			// Null: plain color
		glm::vec2 Tiling { 1.0f };		// Copies of the texture across U and V
		glm::vec2 Offset { 0.0f };		// Added to the texture's coordinates (scrolling)
		float EdgeFade = 0.0f;			// The part of V at each edge that fades out (0 to 0.5)
		float Rim = 0.0f;				// Fades faces turned toward the camera by (1 - facing)^Rim; 0 is off
		float Dissolve = 0.0f;			// 0 whole to 1 gone
		float DissolveEdgeWidth = 0.0f;
		glm::vec4 DissolveEdgeColor { 0.0f };	// Linear RGB (may be above 1) and alpha
		glm::vec2 NoiseCells { 1.0f };	// Dissolve noise cells across U (whole, so it wraps around) and V
		float Distortion = 0.0f;		// How far it bends what's behind it, as a fraction of the screen; 0 is off
		float DistortionPhase = 0.0f;	// Where its waves are, 0 to 1 (wrapping)
		glm::vec2 DistortionWaves { 1.0f };	// Waves across U (whole, so it wraps around) and V
	};

	// Renders a scene into an off-screen LDR image (GetFinalImage), ready to present or show in the editor.
	//
	// Usage per frame:
	//   BeginScene(camera); Submit...(); EndScene();
	class SceneRenderer
	{
	public:
		SceneRenderer();
		~SceneRenderer();

		SceneRenderer(const SceneRenderer&) = delete;
		SceneRenderer& operator=(const SceneRenderer&) = delete;

		void SetViewportSize(uint32_t width, uint32_t height);
		uint32_t GetViewportWidth() const { return m_ViewportWidth; }
		uint32_t GetViewportHeight() const { return m_ViewportHeight; }

		// Times this renderer's passes on the GPU for the profiler, under 'name' (a string literal), or
		// stops timing them with nullptr. Off by default, so previews and tests don't take queries.
		void SetGpuTimingName(const char* name);

		SceneRendererSettings& GetSettings() { return m_Settings; }
		const SceneRendererSettings& GetSettings() const { return m_Settings; }

		void BeginScene(const RenderCamera& camera);
		void SetEnvironment(const EnvironmentSettings& environment);
		void SubmitDirectionalLight(const DirectionalLightData& light);
		void SubmitPointLight(const PointLightData& light);
		void SubmitSpotLight(const SpotLightData& light);
		void SubmitAreaLight(const AreaLightData& light);
		// A GI Volume's baked probes lighting what's in its box this frame ('probes' holds 'grid'). Up to
		// ShaderInterop::MaxGIVolumes; smaller boxes are laid over bigger ones.
		void SubmitGIVolume(const Ref<LightProbeData>& probes, const LightProbeGrid& grid, float intensity, float fade);
		// A Reflection Probe's baked view reflecting in what's in its box this frame ('probes' holds
		// 'capture'). Up to ShaderInterop::MaxReflectionProbes; smaller boxes are laid over bigger ones.
		// Left out of a capture (SetCaptureMode), which sees the sky's reflections.
		void SubmitReflectionProbe(const Ref<LightProbeData>& probes, const ReflectionProbeCapture& capture, float intensity, float fade, bool boxProjection);

		// For a GI bake's captures (GIBake.h): the scene's light as it falls, without what a probe can't use
		// (SSAO, bloom, TAA, FXAA, reflections, fog, contact shadows, overlays), at full scale. The capture is
		// GetHDRImage(), before exposure.
		void SetCaptureMode(bool capture) { m_CaptureMode = capture; }

		// The most joint matrices a frame can draw (4 MB); skinned meshes past it are drawn as made.
		static constexpr size_t MaxFrameJoints = 65536;

		// Submits every submesh of 'mesh'. 'materialOverride' replaces all of the mesh's own materials.
		// A skinned mesh's skinned submeshes are drawn in the pose 'skinMatrices' gives (one per joint,
		// from Skeleton::ComputeSkinMatrices), or in its rest pose without them.
		// 'materialOverride' replaces every submesh's material; otherwise 'meshMaterials', when given,
		// replaces the mesh's material at each index that isn't null (an entity's own copy of one).
		// 'hiddenSubmeshes', when given, leaves out each submesh whose entry is nonzero (an entity's hidden pieces).
		void SubmitMesh(const Ref<Mesh>& mesh, const glm::mat4& transform, uint32_t entityID = 0,
			const Ref<Material>& materialOverride = nullptr, bool castShadows = true,
			const std::vector<glm::mat4>* skinMatrices = nullptr, const std::vector<Ref<Material>>* meshMaterials = nullptr,
			const std::vector<uint8_t>* hiddenSubmeshes = nullptr);
		// Many copies of a mesh, one per world transform, all with one entity ID and material: each is
		// culled on its own, and copies that survive are drawn in instanced batches. A skinned mesh is
		// drawn as made.
		void SubmitMeshInstances(const Ref<Mesh>& mesh, std::span<const glm::mat4> transforms, uint32_t entityID = 0,
			const Ref<Material>& materialOverride = nullptr, bool castShadows = true);
		// A terrain's chunks under one world transform, each culled on its own. They draw as plain meshes
		// in the depth, shadow and ID passes, and blend their layers in the lighting pass.
		void SubmitTerrain(const Ref<TerrainRenderData>& terrain, const glm::mat4& transform, uint32_t entityID = 0, bool castShadows = true);

		// Overlay lines (drawn after tonemapping, depth-tested against the scene).
		void SubmitLine(const glm::vec3& from, const glm::vec3& to, const glm::vec4& color);
		void SubmitWireBox(const glm::mat4& transform, const glm::vec3& halfExtents, const glm::vec4& color);
		void SubmitWireSphere(const glm::vec3& center, float radius, const glm::vec4& color);
		void SubmitWireCapsule(const glm::mat4& transform, float radius, float halfHeight, const glm::vec4& color);

		// World text, drawn after tonemapping (its colors show exactly as given), depth-tested against the
		// scene, and into the entity ID image so it can be picked. 'layoutToWorld' maps the layout's box
		// space (x right, y down) into the world. A clip rectangle (min xy, max xy in box space) cuts
		// glyphs at its edges.
		void SubmitText(const Ref<Font>& font, const TextLayout& layout, const glm::mat4& layoutToWorld, const TextStyle& style,
			uint32_t entityID = 0, const glm::vec4* clipRect = nullptr);

		// Screen UI, drawn over everything else in submission order, at the output resolution, after
		// tonemapping, FXAA and the editor overlays (so it is never blurred, bloomed or tonemapped), and
		// into the entity ID image. Positions are output pixels with (0, 0) at the top-left and y down. A
		// clip rectangle (min xy, max xy in pixels) hides everything outside it. Nothing is drawn while
		// SceneRendererSettings::ShowUI is off.
		// 'uvRect' (min uv, max uv) is the part of the texture stretched over the rectangle.
		void SubmitUIRect(const glm::vec2& min, const glm::vec2& max, const UIRectStyle& style, const Ref<Texture2D>& texture = nullptr,
			uint32_t entityID = 0, const glm::vec4* clipRect = nullptr, const glm::vec4& uvRect = glm::vec4(0.0f, 0.0f, 1.0f, 1.0f));
		// 'origin' is where the layout's box (0, 0) lands; the layout's units must be output pixels.
		void SubmitUIText(const Ref<Font>& font, const TextLayout& layout, const glm::vec2& origin, const TextStyle& style,
			uint32_t entityID = 0, const glm::vec4* clipRect = nullptr);

		// Particles: camera-facing quads lit by nothing, drawn into the HDR image after the transparent
		// pass (so they're tonemapped and bloom), depth-tested against the scene without writing depth.
		// Additive ones add light; alpha ones are sorted far to near. Without a texture, each quad is
		// a soft round dot; a texture's color and alpha are multiplied by the particle's color.
		// A 'shader' with a ready particle_draw shader draws them through it (docs/Shaders.md); without
		// one, or with a shader of another kind or that isn't ready, they draw the built-in way.
		void SubmitParticles(const ParticleQuad* quads, size_t count, bool additive, const Ref<Texture2D>& texture = nullptr,
			const ShaderParameters* shader = nullptr);
		// A GPU emitter's particles, as its last step left them; 'center' (world) orders it among the
		// other emitters, and an alpha emitter's own particles are sorted on the GPU, far to near.
		void SubmitGpuParticles(const Ref<GpuParticleEmitter>& emitter, bool additive, const Ref<Texture2D>& texture, const glm::vec3& center,
			const ShaderParameters* shader = nullptr);
		// A strip through 'points' (two or more), turned to face the camera along its length, drawn with
		// the particles. 'repeatTexture' tiles the texture along U past 0 to 1 (scrolling beams, tiled
		// trails); otherwise U is clamped. Without a texture, the strip fades out toward its edges.
		// 'shader' as SubmitParticles'; 'random' is the strip's RANDOM there.
		void SubmitStrip(const StripPoint* points, size_t count, bool additive, const Ref<Texture2D>& texture = nullptr, bool repeatTexture = false,
			const ShaderParameters* shader = nullptr, float random = 0.0f);
		// An effect surface as a triangle list ('count' a multiple of 3), drawn with the particles.
		void SubmitEffectMesh(const EffectVertex* vertices, size_t count, const EffectMaterial& material);

		// Sprites: textured quads ('count' a multiple of 6) blended over the finished frame after tone
		// mapping, so the image's sRGB colors come out exactly (pixel art). They're tested against the 3D
		// scene's depth without writing it, and drawn by 'sortingLayer', then 'orderInLayer', then far to
		// near, then in the order submitted; runs of one texture and filter are one draw call. Without a
		// texture, each quad is its vertices' plain color. A sprite shader (one that's ready) runs on the
		// quads: its vertex() moves the vertices' Local points, which 'world' places (so it's needed with a
		// shader that has vertex()), and its fragment() changes their color.
		void SubmitSprites(const SpriteVertex* vertices, size_t count, const Ref<Texture2D>& texture, TextureFilter filter,
			int sortingLayer, int orderInLayer, const ShaderParameters* shader = nullptr, const glm::mat4* world = nullptr);

		// Decals: an image (or a plain color) projected onto opaque surfaces, blended into their color
		// before lighting, so it's lit and shadowed with them. 'boxToWorld' places the unit box (-0.5
		// to 0.5) it fills; it projects down the box's -Y, with the image's top toward its -Z. Surfaces
		// turned more than 'maxAngleDegrees' from the box's +Y fade out. Up to ShaderInterop::MaxDecals
		// are drawn (higher 'sortOrder' first, and on top of lower), with up to MaxDecalTextures images.
		void SubmitDecal(const glm::mat4& boxToWorld, const glm::vec4& color, const Ref<Texture2D>& texture = nullptr,
			float maxAngleDegrees = 60.0f, int sortOrder = 0);

		void SetSelectedEntities(const std::vector<uint32_t>& entityIDs);
		// The color-blind filter (ColorBlindFilter.h) drawn over the finished frame, UI included: a
		// correction matrix in linear RGB; the identity (the default) draws no filter.
		void SetColorFilter(const glm::mat3& correction) { m_ColorFilter = correction; }
		// The screen effects of the camera this view is drawn through (Screen Effects component), in the order
		// they run: each a screen shader and its settings. Drawn after the world's sprites and text, before the
		// editor's overlays and the game's UI, into the SDR copy for screenshots too. One without a ready
		// screen shader is skipped, and none run while SceneRendererSettings::ShowScreenEffects is off.
		void SetScreenEffects(std::vector<ShaderParameters> effects) { m_ScreenEffects = std::move(effects); }

		// Records and submits all passes.
		void EndScene();

		nvrhi::ITexture* GetFinalImage() const;
		// TAA's motion vectors (RG16F, in UV units per frame), as the last frame's prepass wrote them.
		nvrhi::ITexture* GetMotionTexture() const { return m_MotionTexture; }
		// What the finished frame is for: an HDR screen, or SDR (the default). With HDR on, the final
		// image's highlights go above 1.0 (UI white) up to the peak, for the HDR10 pass to send on.
		void SetDisplayOutput(const HDR::DisplayOutput& output) { m_DisplayOutput = output; }
		const HDR::DisplayOutput& GetDisplayOutput() const { return m_DisplayOutput; }
		// Whether, with HDR on, each frame also keeps the picture an SDR screen would show (tone-mapped
		// for SDR, with the sprites, text, lines and UI drawn over it), for screenshots. It costs a tone
		// map and an FXAA pass more, and the 2D drawn twice, and only while HDR is on.
		void SetKeepSDRImage(bool keep) { m_KeepSDRImage = keep; }
		// The last frame as an SDR screen shows it: its SDR copy when one was kept, else the final image.
		nvrhi::ITexture* GetScreenshotImage() const;
		nvrhi::ITexture* GetEntityIDImage() const;
		nvrhi::ITexture* GetHDRImage() const;

		// Entity ID (as submitted, 0 = none) at a viewport pixel. Blocks until the GPU has finished.
		uint32_t ReadEntityID(uint32_t x, uint32_t y) const;

		const SceneRendererStatistics& GetStatistics() const { return m_Statistics; }
	private:
		struct DrawCommand
		{
			const Mesh* MeshPtr = nullptr;
			uint32_t SubmeshIndex = 0;
			Material* MaterialPtr = nullptr;
			glm::mat4 Transform { 1.0f };
			AABB Bounds;					// World space; for a skinned draw, of its pose
			uint32_t EntityID = 0;
			uint32_t JointOffset = 0;		// Skinned: the first of its joint matrices in m_JointMatrices
			uint32_t PreviousJointOffset = 0;	// Skinned: last frame's pose, appended to m_JointMatrices (JointOffset if none)
			glm::mat4 PreviousTransform { 1.0f };	// Where it was last frame (TAA's motion vectors); Transform if it's new
			bool Skinned = false;
			bool Mirrored = false;			// Its transform turns space inside out (a negative scale), so its triangles wind clockwise
			bool CastShadows = true;
			// Its material's custom shader moves points in vertex(): Bounds include the material's Cull
			// Margin, and occlusion culling leaves it alone (it neither hides nor is hidden).
			bool MovedByShader = false;
			float SortKey = 0.0f;
			nvrhi::IBindingSet* TerrainSet = nullptr;	// A terrain chunk: its layers, for the lighting pass
			const TerrainRenderData::Chunk* TerrainChunk = nullptr;	// A terrain chunk: itself
			const TerrainRenderData* Terrain = nullptr;					// and its terrain
			uint32_t Lod = 0;			// Level of detail: 0 is the full submesh, n is its Lods[n - 1]

			// The triangles it draws: its submesh's, or a simpler level's.
			void GetIndexRange(uint32_t& baseIndex, uint32_t& indexCount) const;
		};

		// Draw commands drawn with one draw call: a run of static copies of the same submesh with the same
		// material (and winding), instanced, or a single skinned draw.
		struct DrawBatch
		{
			uint32_t First = 0;			// Into the pass's draw list
			uint32_t Count = 0;			// Copies; always 1 for a skinned draw
			uint32_t FirstInstance = 0;	// Into m_Instances, for a static batch
		};

		// The pipelines of one mesh pass: static or skinned, for one- or two-sided materials, drawn
		// as made or mirrored.
		struct MeshPassPipelines
		{
			nvrhi::GraphicsPipelineHandle Pipelines[2][2][2];	// [skinned][double-sided][mirrored]

			nvrhi::IGraphicsPipeline* Get(bool skinned, bool doubleSided, bool mirrored) const { return Pipelines[skinned][doubleSided][mirrored]; }
			bool IsComplete() const;
		};

		// The mesh passes a material is drawn in (a custom shader has its own pipelines for each).
		enum class MeshPass : uint8_t
		{
			Prepass = 0,
			Opaque,
			Transparent,
		};

		// A custom shader's pipelines: every mesh pass's, and the shadows', each made when a draw first needs
		// it (a material uses few of the variants, so a shader's first frame makes only those).
		struct CustomPipelines
		{
			std::weak_ptr<CustomShader> Shader;
			MeshPassPipelines Passes[3];		// [MeshPass]
			nvrhi::GraphicsPipelineHandle Shadow[2];	// [skinned]
			bool Failed = false;				// The GPU refused one: its materials are drawn as they are
		};

		struct LineVertex
		{
			glm::vec3 Position;
			glm::vec4 Color;
		};

		struct TextVertex
		{
			glm::vec3 Position;
			glm::vec2 TexCoord;
			glm::vec4 Color;
			glm::vec4 OutlineColor;
			float OutlineWidth;		// In the atlas's distance units (0-0.5)
			uint32_t EntityID;
		};

		struct UIVertex
		{
			glm::vec2 Position;		// Output pixels
			glm::vec2 TexCoord;
			glm::vec4 Color;
			glm::vec4 Color2;		// Border or outline color
			glm::vec4 Shape;		// Rectangles: offset from the center, half size (pixels)
			glm::vec4 Params;		// Corner radius, border width, outline width, 0 rectangle / 1 glyph
			uint32_t EntityID;
		};

		// A run of UI vertices sharing a texture, a distance range and a clip rectangle.
		struct UIDraw
		{
			nvrhi::IBindingSet* Set = nullptr;
			float DistanceRange = 0.0f;
			glm::ivec4 Scissor { 0 };		// min xy, max xy in pixels
			uint32_t FirstVertex = 0;
			uint32_t VertexCount = 0;
		};

		struct ParticleVertex
		{
			glm::vec3 Position;
			glm::vec2 TexCoord;
			glm::vec4 Color;
		};

		// A corner of a particle drawn with a particle_draw shader, not yet placed (Particle.vert places it).
		struct CustomParticleVertex
		{
			glm::vec3 Center;		// World space here, camera-relative once uploaded
			glm::vec2 Corner;		// VERTEX: -0.5 to 0.5, in SIZEs
			glm::vec3 AxisX;
			glm::vec3 AxisY;
			glm::vec3 Shape;		// SIZE, ROTATION, meters added along AxisY
			glm::vec2 TexCoord;
			glm::vec4 Color;
			glm::vec3 Life;			// LIFE, AGE, RANDOM
			uint32_t Index;
			glm::vec4 Custom;
		};

		// One emitter's particles: a run of vertices sharing a texture and a blend.
		struct ParticleDraw
		{
			Ref<Texture2D> TextureRef;
			bool Additive = true;
			bool RepeatTexture = false;
			bool Distort = false;		// Bends the scene behind it (ParticleDistort.frag) instead of drawing color
			Ref<GpuParticleEmitter> Gpu;	// A GPU emitter's particles, drawn from its storage (no vertices here)
			// A particle_draw shader's draw: its parameters, kept by what they belong to (the emitter's), with
			// its vertices in m_CustomParticleVertices.
			std::optional<ShaderParameters> Shader;
			const void* ShaderKey = nullptr;
			glm::vec4 Params[4] {};		// The fragment shader's parameters
			uint32_t FirstVertex = 0;
			uint32_t VertexCount = 0;
			float Distance = 0.0f;
		};

		struct DecalDraw
		{
			glm::mat4 BoxToWorld { 1.0f };
			glm::vec4 Color { 1.0f };
			Ref<Texture2D> TextureRef;
			float CosMaxAngle = 0.5f;
			int SortOrder = 0;
		};

		// One layer of the decal atlas and the image it holds.
		struct DecalLayer
		{
			Ref<Texture2D> TextureRef;
			uint64_t LastUsed = 0;		// m_DecalFrame it was last drawn in
			bool Filled = false;		// Its image has been copied in
		};

		// One sprite's quads: a run of vertices sharing a texture, filter and place in the drawing order.
		struct SpriteDraw
		{
			Ref<Texture2D> TextureRef;
			TextureFilter Filter = TextureFilter::Linear;
			int SortingLayer = 0;
			int OrderInLayer = 0;
			float Distance = 0.0f;		// Depth along the view
			uint32_t Sequence = 0;		// The order it was submitted in
			uint32_t FirstVertex = 0;
			uint32_t VertexCount = 0;
			int32_t Shader = -1;		// Its entry in m_SpriteShaderDraws, or -1 for the built-in look
		};

		// What a sprite drawn with a custom shader needs, kept from SubmitSprites to RenderSprites.
		struct SpriteShaderDraw
		{
			Ref<CustomShader> Shader;
			std::array<uint8_t, CustomShaders::c_MaxSettingsBytes> Settings {};
			std::array<nvrhi::ITexture*, CustomShaders::c_MaxTextures> Textures {};
			std::array<Ref<Texture2D>, CustomShaders::c_MaxTextures> KeepTextures;	// Alive until it's drawn
			glm::mat4 World { 1.0f };
		};

		// A sprite shader's pipelines: the color, the entity ID image's and the depth after it, made the first
		// time a sprite draws with it.
		struct SpriteShaderPipelines
		{
			std::weak_ptr<CustomShader> Shader;
			nvrhi::GraphicsPipelineHandle Color, ID, Depth;
			bool Failed = false;			// The GPU refused one: its sprites are drawn as they are
		};

		// A sprite shader's settings and textures as set 1 holds them, kept while sprites draw with them.
		struct SpriteShaderSet
		{
			nvrhi::BufferHandle Settings;
			nvrhi::BindingSetHandle Set;
			uint64_t LastFrame = 0;
		};

		// One block of text: a run of vertices sharing a font, drawn far to near.
		struct TextDraw
		{
			Ref<Font> FontRef;
			uint32_t FirstVertex = 0;
			uint32_t VertexCount = 0;
			float Distance = 0.0f;
		};

		void CreatePipelines();
		void CreateRenderTargets();
		void CreateShadowMap();
		void CreateAreaShadowMap();
		void CreateBindingSets();

		void UpdateFrameConstants(nvrhi::ICommandList* commandList);
		void ComputeCascades(ShaderInterop::FrameData& frame);

		void RenderShadows(nvrhi::ICommandList* commandList);
		void RenderAreaShadows(nvrhi::ICommandList* commandList);
		// Picks the area lights that cast shadows this frame and places their faces (in UpdateFrameConstants).
		void PlaceAreaShadows(ShaderInterop::LightData& lights);
		void RenderPrepass(nvrhi::ICommandList* commandList);
		void RenderSSAO(nvrhi::ICommandList* commandList);
		void RenderTemporalResolve(nvrhi::ICommandList* commandList);
		// Brings the scene up to the view's size when it's drawn smaller and TAA is off, and copies its
		// depth and entity IDs up either way.
		void RenderUpscale(nvrhi::ICommandList* commandList);
		void RenderReflections(nvrhi::ICommandList* commandList);
		bool UseContactShadows() const;
		// TAA's motion tracking: a draw's key for this frame (see m_MotionTransforms), and frame n's
		// sub-pixel shift in pixels (-0.5 to 0.5).
		uint64_t NextMotionKey(uint32_t entityID, const void* part, uint32_t slot);
		// The frame's sub-pixel shift (-0.5 to 0.5 of a pixel each way) from a sequence 'phases' long.
		static glm::vec2 TemporalJitter(uint64_t frame, uint32_t phases);
		static constexpr uint32_t c_MotionPoseSlot = 0xFFFFFFFEu, c_MotionInstancesSlot = 0xFFFFFFFDu;
		// The fog settings as the shaders read them (FrameData's FogColor, FogParams, FogParams2); density 0 when off.
		struct FogShaderParams { glm::vec4 Color { 0.0f }, Params { 0.0f }, Params2 { 0.0f }; };
		FogShaderParams GetFogShaderParams() const;
		void RenderContactShadows(nvrhi::ICommandList* commandList);
		void RenderOpaque(nvrhi::ICommandList* commandList);
		void RenderSkybox(nvrhi::ICommandList* commandList);
		void RenderTransparent(nvrhi::ICommandList* commandList);
		void RenderParticles(nvrhi::ICommandList* commandList);
		void RenderGpuParticles(nvrhi::ICommandList* commandList, const ParticleDraw& draw, const glm::vec3& cameraRight, const glm::vec3& cameraUp);
		// A particle_draw shader's pipeline for CPU (or GPU) particles with that blend, made when first needed.
		nvrhi::IGraphicsPipeline* GetParticleShaderPipeline(const Ref<CustomShader>& shader, bool gpu, bool additive);
		// Picks the frame's decals and their atlas layers; true when it made the atlas (new binding sets needed).
		bool PrepareDecals();
		void UploadDecals(nvrhi::ICommandList* commandList);
		void RenderBloom(nvrhi::ICommandList* commandList);
		void RenderTonemap(nvrhi::ICommandList* commandList);
		void RenderSprites(nvrhi::ICommandList* commandList);
		// A sprite shader's pipelines, made the first time; null when one couldn't be made.
		SpriteShaderPipelines* GetSpriteShaderPipelines(const Ref<CustomShader>& shader);
		// Set 1 of a sprite drawn with a custom shader: its settings and textures, made once for each
		// different set and let go a few frames after the last sprite that used it.
		nvrhi::IBindingSet* GetSpriteShaderSet(nvrhi::ICommandList* commandList, const SpriteShaderDraw& draw);
		void RenderText(nvrhi::ICommandList* commandList);
		void RenderOverlays(nvrhi::ICommandList* commandList);
		void RenderUI(nvrhi::ICommandList* commandList);
		void RenderSelectionOutline(nvrhi::ICommandList* commandList);
		void RenderColorFilter(nvrhi::ICommandList* commandList);
		void RenderScreenEffects(nvrhi::ICommandList* commandList);
		nvrhi::IGraphicsPipeline* GetScreenEffectPipeline(const Ref<CustomShader>& shader);
		// A texture and sampler set for the text and UI pipelines. 'owner' keeps the texture alive while
		// the set exists; sets whose owner nothing else holds are dropped at the next BeginScene.
		nvrhi::IBindingSet* GetTextureBindingSet(nvrhi::ITexture* texture, std::shared_ptr<const void> owner, bool repeat = false);
		nvrhi::IBindingSet* GetTextBindingSet(const Ref<Font>& font);
		// The same with a nearest-pixel sampler (pixel-art sprites).
		nvrhi::IBindingSet* GetPointTextureBindingSet(nvrhi::ITexture* texture, std::shared_ptr<const void> owner);
		void AddUIQuad(nvrhi::IBindingSet* set, float distanceRange, const glm::vec4* clipRect, const UIVertex (&corners)[4]);

		// Files a draw command in the opaque or transparent list, with its sort key, and widens the scene's bounds.
		void AddDraw(DrawCommand& draw);
		// The part of AddDraw that only reads the frame (sort key, level of detail), safe on the job system.
		void PrepareDraw(DrawCommand& draw) const;
		// The rest: the scene's bounds and the draw lists.
		void FileDraw(const DrawCommand& draw);
		// A world transform as the GPU gets it: relative to the camera (m_RenderOrigin), so a world many
		// kilometers across keeps its precision where it's seen.
		glm::mat4 ToRelative(const glm::mat4& world) const;
		// Draws the biggest opaque things in view into m_Occlusion; false when the view has too few
		// draws for it to pay.
		bool BuildOcclusionBuffer();
		glm::vec3 ToRelative(const glm::vec3& world) const { return world - m_RenderOrigin; }
		void DrawFullscreen(nvrhi::ICommandList* commandList, nvrhi::IGraphicsPipeline* pipeline, nvrhi::IFramebuffer* framebuffer,
			nvrhi::IBindingSet* bindingSet, uint32_t width, uint32_t height);
		void DrawMeshes(nvrhi::ICommandList* commandList, const std::vector<DrawCommand>& draws, const std::vector<DrawBatch>& batches,
			nvrhi::IFramebuffer* framebuffer, const MeshPassPipelines& pipelines, MeshPass pass, bool lightingPass = false);
		nvrhi::GraphicsPipelineHandle CreateMeshPipeline(nvrhi::IShader* vs, nvrhi::IShader* ps, bool skinned, nvrhi::IBindingLayout* passLayout,
			const nvrhi::FramebufferInfo& info, const nvrhi::RenderState& state) const;
		// Every pipeline of a mesh pass: static or skinned, one- or two-sided, as made or mirrored.
		MeshPassPipelines CreateMeshPass(nvrhi::IShader* staticVS, nvrhi::IShader* skinnedVS, nvrhi::IShader* ps, const nvrhi::FramebufferInfo& info,
			nvrhi::RenderState state) const;
		// A custom shader's pipelines (made empty the first time), or null when its materials should be drawn as
		// they are (no shader, it isn't ready, or the GPU refused one of its pipelines).
		CustomPipelines* FindCustomPipelines(const Ref<CustomShader>& shader);
		// The pipeline of a material's custom shader for one pass and variant, made on first use; null when the
		// material should be drawn as it is (no shader, it isn't ready, or the GPU refused one of its pipelines).
		nvrhi::IGraphicsPipeline* GetCustomPipeline(const Material& material, MeshPass pass, bool skinned, bool doubleSided, bool mirrored);
		// The shadow pipeline for a caster: its material's custom shader's, or the plain one.
		nvrhi::IGraphicsPipeline* GetShadowPipeline(const DrawCommand& draw);
		void PruneCustomPipelines();
		// Groups a sorted draw list into batches, writing each static batch's copies to m_Instances.
		// 'sameWinding' keeps mirrored copies apart, for passes that cull back faces.
		void BuildBatches(const std::vector<DrawCommand>& draws, std::vector<DrawBatch>& batches, bool sameWinding);
		void BuildInstanceBatches();
		void UploadInstances(nvrhi::ICommandList* commandList);
		void UploadJointMatrices(nvrhi::ICommandList* commandList);

		nvrhi::BindingSetHandle CreatePostProcessSet(nvrhi::IBuffer* constants, std::initializer_list<nvrhi::ITexture*> textures,
			nvrhi::TextureDimension firstDimension = nvrhi::TextureDimension::Texture2D);
		nvrhi::BufferHandle CreateVolatileConstantBuffer(size_t size, const char* name);
		nvrhi::GraphicsPipelineHandle CreateFullscreenPipeline(const char* fragmentShader, const nvrhi::FramebufferInfo& framebufferInfo,
			const nvrhi::BlendState::RenderTarget& blend = nvrhi::BlendState::RenderTarget());
	private:
		SceneRendererSettings m_Settings;
		SceneRendererSettings m_AppliedSettings;
		uint32_t m_ViewportWidth = 1280;
		uint32_t m_ViewportHeight = 720;
		bool m_TargetsDirty = true;

		// Per-frame scene data
		RenderCamera m_Camera;
		// Everything the GPU draws is placed relative to the camera, this point, so that far from the world's
		// origin small things don't jitter: the camera's view without its position, and that view's projection.
		glm::vec3 m_RenderOrigin { 0.0f };
		Scope<OcclusionBuffer> m_Occlusion;
		glm::mat4 m_RelativeView { 1.0f };
		glm::mat4 m_RelativeViewProjection { 1.0f };
		// TAA: the camera's projection without its sub-pixel shift, and the view-projection the passes
		// drawn over the finished frame use (sprites, text, overlays), which aren't shifted.
		glm::mat4 m_UnjitteredProjection { 1.0f };
		glm::mat4 m_DisplayViewProjection { 1.0f };
		glm::dmat4 m_PreviousViewProjection { 1.0 };	// Last frame's unshifted view-projection (world space)
		bool m_HasPreviousViewProjection = false;
		uint64_t m_TemporalFrame = 0;					// Picks the frame's sub-pixel shift
		glm::vec2 m_TemporalShift { 0.0f };			// This frame's, in render pixels
		bool m_TemporalActive = false;					// TAA runs this frame
		// Where each draw was last frame and is now, keyed by its entity, mesh, submesh and how many
		// times that combination was drawn before it this frame; and skinned poses by entity and mesh.
		std::unordered_map<uint64_t, glm::mat4> m_MotionTransforms[2];
		std::unordered_map<uint64_t, std::vector<glm::mat4>> m_MotionPoses[2];
		std::unordered_map<uint64_t, uint32_t> m_MotionKeyCounts;
		uint32_t m_MotionCurrent = 0;					// Which of the pairs is this frame's
		std::optional<float> m_LastShaderTime;			// Custom shaders' TIME in the last frame drawn
		EnvironmentSettings m_Environment;
		Ref<Environment> m_BoundEnvironment;
		DirectionalLightData m_DirectionalLight;
		bool m_HasDirectionalLight = false;
		std::vector<PointLightData> m_PointLights;
		std::vector<SpotLightData> m_SpotLights;
		std::vector<AreaLightData> m_AreaLights;
		// One face of an area light's shadow: the map's layer it renders, and what it sees from the light
		// (relative to the camera, as the copies it draws are).
		struct AreaShadowFace
		{
			uint32_t Layer = 0;
			glm::mat4 ViewProjection { 1.0f };
			std::vector<DrawCommand> Casters;
			std::vector<DrawBatch> Batches;
		};
		std::vector<AreaShadowFace> m_AreaShadowFaces;
		std::vector<DrawCommand> m_OpaqueDraws;
		std::vector<DrawCommand> m_TransparentDraws;
		std::vector<DrawCommand> m_ShadowCasters;
		std::vector<DrawBatch> m_OpaqueBatches;		// Of m_OpaqueDraws, for the prepass and the opaque pass
		std::vector<DrawBatch> m_TransparentBatches;
		std::vector<std::vector<DrawCommand>> m_CascadeCasters;	// m_ShadowCasters inside each cascade
		std::vector<std::vector<DrawBatch>> m_CascadeBatches;
		std::vector<ShaderInterop::InstanceData> m_Instances;	// Every static batch's copies this frame
		std::vector<glm::mat4> m_JointMatrices;		// World space, of every skinned draw this frame
		bool m_WarnedJointLimit = false;
		std::vector<LineVertex> m_LineVertices;
		std::vector<TextVertex> m_TextVertices;
		std::vector<TextDraw> m_TextDraws;
		std::vector<SpriteVertex> m_SpriteVertices;
		std::vector<SpriteDraw> m_SpriteDraws;
		std::vector<SpriteVertex> m_SortedSpriteVertices;	// RenderSprites' upload, in drawing order
		std::vector<SpriteShaderDraw> m_SpriteShaderDraws;
		std::unordered_map<uint64_t, SpriteShaderPipelines> m_SpriteShaderPipelines;	// By shader ID
		std::unordered_map<std::string, SpriteShaderSet> m_SpriteShaderSets;			// By the set's contents
		nvrhi::BindingLayoutHandle m_SpriteShaderLayout;	// Set 1: settings, textures and their sampler
		nvrhi::InputLayoutHandle m_SpriteShaderInputLayout;	// The sprite vertex with its Local point
		nvrhi::RenderState m_SpriteState;					// The built-in sprite colors' states, for custom shaders
		uint64_t m_SpriteFrame = 0;
		std::vector<ParticleVertex> m_ParticleVertices;
		std::vector<ParticleDraw> m_ParticleDraws;
		std::vector<glm::vec3> m_StripSides;		// SubmitStrip's working space, kept to avoid allocating each frame
		std::vector<uint8_t> m_StripSideKnown;
		std::vector<uint32_t> m_ParticleOrder;		// Scratch: an alpha emitter's quads far to near
		std::vector<CustomParticleVertex> m_CustomParticleVertices;
		std::vector<DecalDraw> m_Decals;
		ShaderInterop::DecalData m_DecalData {};
		std::vector<DecalLayer> m_DecalLayers;		// One per atlas layer, once the atlas exists
		uint64_t m_DecalFrame = 0;
		bool m_WarnedDecalLimit = false;
		bool m_WarnedDecalImageLimit = false;
		std::vector<UIVertex> m_UIVertices;
		std::vector<UIDraw> m_UIDraws;
		std::vector<uint32_t> m_SelectedEntities;
		std::vector<Ref<Mesh>> m_FrameMeshes;			// Keeps submitted meshes alive until the frame is recorded
		std::vector<Ref<TerrainRenderData>> m_FrameTerrains;	// And submitted terrains, with their binding sets
		std::vector<Ref<Material>> m_FrameMaterials;
		AABB m_SceneBounds;
		bool m_InScene = false;

		SceneRendererStatistics m_Statistics;
		ShaderInterop::FrameData m_FrameData {};

		nvrhi::CommandListHandle m_CommandList;
		Scope<GpuTimer> m_GpuTimer;
		nvrhi::InputLayoutHandle m_MeshInputLayout;
		nvrhi::InputLayoutHandle m_SkinnedMeshInputLayout;	// Vertex and SkinVertex streams
		nvrhi::InputLayoutHandle m_LineInputLayout;
		nvrhi::InputLayoutHandle m_TextInputLayout;
		nvrhi::InputLayoutHandle m_SpriteInputLayout;
		nvrhi::InputLayoutHandle m_UIInputLayout;
		nvrhi::InputLayoutHandle m_ParticleInputLayout;

		// Render targets
		nvrhi::TextureHandle m_DepthTexture;
		nvrhi::TextureHandle m_NormalTexture;
		nvrhi::TextureHandle m_EntityIDTexture;
		nvrhi::TextureHandle m_HDRTexture;
		// The scene is drawn at the render size; what's drawn over it, and bloom and tone mapping, at the
		// view's size. At a render scale of 1 these are the scene's own targets; below it, its HDR
		// picture brought up to size, and its depth and entity IDs copied up for the overlays and picking.
		uint32_t m_RenderWidth = 1280, m_RenderHeight = 720;
		nvrhi::TextureHandle m_DisplayHDRTexture, m_DisplayDepthTexture, m_DisplayEntityIDTexture;
		nvrhi::FramebufferHandle m_DisplayHDRFramebuffer, m_DisplayCopyFramebuffer;
		nvrhi::GraphicsPipelineHandle m_UpscalePipeline, m_DisplayCopyPipeline;
		nvrhi::BindingSetHandle m_UpscaleSet, m_DisplayCopySet;
		nvrhi::BufferHandle m_UpscaleConstants;
		bool m_Upscaling = false;	// The render size is smaller than the view
		nvrhi::TextureHandle m_MotionTexture;
		// Screen-space reflections: the environment reflection each opaque surface got and how much
		// reflected light it lets through (written by the surface passes), and the reflections found.
		nvrhi::TextureHandle m_EnvironmentReflectionTexture, m_ReflectionWeightTexture, m_ReflectionTexture;
		nvrhi::FramebufferHandle m_SurfaceFramebuffer, m_ReflectionFramebuffer;
		nvrhi::BufferHandle m_ReflectionConstants;
		nvrhi::BindingSetHandle m_ReflectionSet, m_ReflectionCompositeSet;
		nvrhi::GraphicsPipelineHandle m_ReflectionPipeline, m_ReflectionCompositePipeline;		// The prepass's motion vectors (TAA), in UV units
		nvrhi::TextureHandle m_TemporalHistory[2];	// TAA's blended frames: one read, the other written, in turn
		nvrhi::FramebufferHandle m_TemporalFramebuffers[2];
		nvrhi::BindingSetHandle m_TemporalSets[2];	// Set i writes history i, reading history 1 - i
		nvrhi::BufferHandle m_TemporalConstants;
		nvrhi::GraphicsPipelineHandle m_TemporalPipeline;
		uint32_t m_TemporalWrite = 0;
		bool m_TemporalHistoryValid = false;
		nvrhi::TextureHandle m_SceneCopyTexture;	// The HDR image just before the particles, for distortion to read
		nvrhi::BindingSetHandle m_SceneCopySet;
		nvrhi::TextureHandle m_SSAOTexture;
		nvrhi::TextureHandle m_ContactShadowTexture, m_ContactShadowBlurTexture;
		nvrhi::TextureHandle m_SSAOBlurTexture;
		HDR::DisplayOutput m_DisplayOutput;
		nvrhi::TextureHandle m_LDRTexture;
		nvrhi::TextureHandle m_FinalTexture;
		// The SDR copy (SetKeepSDRImage), made the first time it's needed; m_DrawSDRCopy says whether the
		// frame being drawn, or the last one, has it.
		bool m_KeepSDRImage = false;
		bool m_DrawSDRCopy = false;
		nvrhi::TextureHandle m_SDRTexture;
		nvrhi::FramebufferHandle m_SDRFramebuffer;
		nvrhi::FramebufferHandle m_SDRDepthFramebuffer;
		std::vector<nvrhi::TextureHandle> m_BloomMips;
		nvrhi::TextureHandle m_ShadowMap;
		uint32_t m_SSAOWidth = 0, m_SSAOHeight = 0;

		nvrhi::FramebufferHandle m_PrepassFramebuffer;
		nvrhi::FramebufferHandle m_HDRDepthFramebuffer;		// HDR color + read-only depth
		nvrhi::FramebufferHandle m_HDRFramebuffer;
		nvrhi::FramebufferHandle m_SSAOFramebuffer;
		nvrhi::FramebufferHandle m_ContactShadowFramebuffer, m_ContactShadowBlurFramebuffer;
		nvrhi::FramebufferHandle m_SSAOBlurFramebuffer;
		nvrhi::FramebufferHandle m_LDRFramebuffer;
		nvrhi::FramebufferHandle m_FinalFramebuffer;
		nvrhi::FramebufferHandle m_FinalDepthFramebuffer;
		nvrhi::FramebufferHandle m_EntityIDDepthFramebuffer;	// Entity IDs + read-only depth (text picking)
		nvrhi::FramebufferHandle m_EntityIDFramebuffer;		// Entity IDs alone (UI picking)
		std::vector<nvrhi::FramebufferHandle> m_BloomFramebuffers;
		std::vector<nvrhi::FramebufferHandle> m_ShadowFramebuffers;
		nvrhi::TextureHandle m_AreaShadowMap;	// Made the first time an area light casts shadows
		std::vector<nvrhi::FramebufferHandle> m_AreaShadowFramebuffers;
		nvrhi::BufferHandle m_AreaShadowBuffer;

		// GI Volumes: this frame's, and the probe textures (every grid stacked along z) made for them.
		struct GIVolumeSubmission
		{
			Ref<LightProbeData> Probes;
			const LightProbeGrid* Grid = nullptr;
			float Intensity = 1.0f;
			float Fade = 0.5f;
		};
		bool UpdateGIProbeTextures();
		void UploadGIVolumes(nvrhi::ICommandList* commandList);
		std::vector<GIVolumeSubmission> m_GIVolumes;
		std::vector<const LightProbeGrid*> m_GIAtlasGrids;
		std::vector<uint32_t> m_GIAtlasSlices;
		std::vector<Ref<LightProbeData>> m_GIAtlasOwners;
		nvrhi::TextureHandle m_GIProbeTextures[4];
		nvrhi::BufferHandle m_GIVolumeBuffer;
		size_t m_GIVolumesOverLimit = 0;	// Volumes submitted past the limit, last frame

		// Reflection Probes: this frame's, and the cube array (one prefiltered cube each) made for them.
		struct ReflectionProbeSubmission
		{
			Ref<LightProbeData> Probes;
			const ReflectionProbeCapture* Capture = nullptr;
			float Intensity = 1.0f;
			float Fade = 0.5f;
			bool BoxProjection = true;
		};
		bool UpdateReflectionProbeCubes();
		void UploadReflectionProbes(nvrhi::ICommandList* commandList);
		std::vector<ReflectionProbeSubmission> m_ReflectionProbes;
		std::vector<const ReflectionProbeCapture*> m_ReflectionCubeCaptures;	// What each cube holds
		std::vector<Ref<LightProbeData>> m_ReflectionCubeOwners;
		nvrhi::TextureHandle m_ReflectionCubes;
		nvrhi::BufferHandle m_ReflectionProbeBuffer;
		size_t m_ReflectionProbesOverLimit = 0;
		bool m_CaptureMode = false;

		// Pipelines
		nvrhi::GraphicsPipelineHandle m_ShadowPipeline;
		nvrhi::GraphicsPipelineHandle m_ShadowSkinnedPipeline;
		MeshPassPipelines m_PrepassPipelines, m_OpaquePipelines, m_TransparentPipelines;
		// What the mesh passes draw into and how, kept to make a custom shader's pipelines the same way.
		nvrhi::FramebufferInfo m_PrepassInfo, m_SurfaceInfo;
		nvrhi::RenderState m_PrepassState, m_OpaqueState, m_TransparentState, m_ShadowState;
		// Each custom shader's pipelines, made the first time a material with it is drawn, by shader ID.
		// One whose shader is gone is let go (PruneCustomPipelines); one that couldn't be made stays empty.
		std::unordered_map<uint64_t, CustomPipelines> m_CustomPipelines;
		nvrhi::GraphicsPipelineHandle m_TerrainPipelines[2];	// The lighting pass of terrain chunks: [mirrored]
		nvrhi::GraphicsPipelineHandle m_SkyboxPipeline;
		nvrhi::GraphicsPipelineHandle m_SSAOPipeline, m_SSAOBlurPipeline;
		nvrhi::GraphicsPipelineHandle m_ContactShadowPipeline;
		nvrhi::GraphicsPipelineHandle m_BloomDownsamplePipeline, m_BloomUpsamplePipeline;
		nvrhi::GraphicsPipelineHandle m_TonemapPipeline, m_FXAAPipeline;
		nvrhi::GraphicsPipelineHandle m_GridPipeline, m_LinePipeline, m_OutlinePipeline;
		// The color-blind filter reads a copy of the finished frame (made the first time, at its size) and
		// draws the corrected frame back over it.
		glm::mat3 m_ColorFilter { 1.0f };
		nvrhi::GraphicsPipelineHandle m_ColorFilterPipeline;
		nvrhi::BufferHandle m_ColorFilterConstants;
		nvrhi::TextureHandle m_ColorFilterSource;
		nvrhi::BindingSetHandle m_ColorFilterSet;
		// What a screen effect or particle_draw shader binds as set 1: the frame's data, then its settings,
		// textures and sampler, made again when they change.
		struct CustomShaderSet
		{
			ShaderSettingsBuffer Settings;
			nvrhi::BindingSetHandle Set;
			nvrhi::IBuffer* BoundBuffer = nullptr;
			uint64_t BindingsVersion = 0;
			uint64_t ShaderID = 0;
			bool Used = false;		// Particles: drawn this frame (the others' sets go)
		};
		nvrhi::IBindingSet* PrepareCustomShaderSet(nvrhi::ICommandList* commandList, CustomShaderSet& set, const ShaderParameters& parameters,
			const char* name);
		// Screen effects: what each one binds, kept by its place in the list; the pipelines by shader ID;
		// and the copy each one reads the image so far from.
		std::vector<ShaderParameters> m_ScreenEffects;
		std::vector<CustomShaderSet> m_ScreenEffectStates;
		std::unordered_map<uint64_t, nvrhi::GraphicsPipelineHandle> m_ScreenEffectPipelines;
		nvrhi::BufferHandle m_ScreenEffectConstants;
		nvrhi::TextureHandle m_ScreenEffectSource;
		nvrhi::ITexture* m_ScreenEffectDepth = nullptr;
		nvrhi::BindingSetHandle m_ScreenEffectSet;
		nvrhi::GraphicsPipelineHandle m_TextPipeline, m_TextIDPipeline;
		nvrhi::GraphicsPipelineHandle m_SpritePipeline, m_SpriteIDPipeline, m_SpriteDepthPipeline;
		nvrhi::GraphicsPipelineHandle m_UIPipeline, m_UIIDPipeline;
		nvrhi::GraphicsPipelineHandle m_ParticleAdditivePipeline, m_ParticleAlphaPipeline, m_ParticleDistortPipeline;
		nvrhi::GraphicsPipelineHandle m_GpuParticleAdditivePipeline, m_GpuParticleAlphaPipeline;
		// particle_draw shaders: pipelines by shader ID (CPU additive, CPU alpha, GPU additive, GPU alpha), kept
		// while the shader lives under that ID (a reload gives it a new one), and each emitter's set 1 by what
		// its parameters belong to.
		struct ParticleShaderPipelines
		{
			std::weak_ptr<CustomShader> Shader;
			std::array<nvrhi::GraphicsPipelineHandle, 4> Pipelines;
			std::array<bool, 4> Tried {};
		};
		std::unordered_map<uint64_t, ParticleShaderPipelines> m_ParticleShaderPipelines;
		std::unordered_map<const void*, CustomShaderSet> m_ParticleShaderSets;
		nvrhi::InputLayoutHandle m_CustomParticleInputLayout;
		nvrhi::BufferHandle m_CustomParticleVertexBuffer;
		size_t m_CustomParticleVertexCapacity = 0;
		nvrhi::GraphicsPipelineHandle m_DecalCopyPipeline;

		// Constant buffers
		nvrhi::BufferHandle m_FrameBuffer;
		nvrhi::BufferHandle m_LightBuffer;
		nvrhi::BufferHandle m_DecalBuffer;
		nvrhi::BufferHandle m_DecalCopyConstants;
		nvrhi::TextureHandle m_DecalAtlas;			// Made when the first decal image is drawn
		std::vector<nvrhi::FramebufferHandle> m_DecalAtlasFramebuffers;	// [layer * mips + mip]
		nvrhi::BufferHandle m_SSAOConstants, m_SSAOBlurConstantsH, m_SSAOBlurConstantsV;
		nvrhi::BufferHandle m_ContactShadowConstants, m_ContactShadowBlurConstantsH, m_ContactShadowBlurConstantsV;
		nvrhi::BufferHandle m_SkyConstants;
		std::vector<nvrhi::BufferHandle> m_BloomConstants;
		nvrhi::BufferHandle m_TonemapConstants, m_FXAAConstants;
		nvrhi::BufferHandle m_GridConstants, m_OutlineConstants;
		nvrhi::BufferHandle m_LineVertexBuffer;
		size_t m_LineVertexCapacity = 0;
		nvrhi::BufferHandle m_TextVertexBuffer;
		size_t m_TextVertexCapacity = 0;
		nvrhi::BufferHandle m_SpriteVertexBuffer;
		size_t m_SpriteVertexCapacity = 0;
		nvrhi::BufferHandle m_UIVertexBuffer;
		size_t m_UIVertexCapacity = 0;
		nvrhi::BufferHandle m_ParticleVertexBuffer;
		size_t m_ParticleVertexCapacity = 0;

		// Binding sets
		nvrhi::BindingSetHandle m_SceneSet;
		nvrhi::BindingSetHandle m_ShadowSet;
		nvrhi::BufferHandle m_JointBuffer;			// m_JointMatrices on the GPU; grows as needed
		nvrhi::BufferHandle m_InstanceBuffer;		// m_Instances on the GPU, the instance stream; grows as needed
		nvrhi::BindingSetHandle m_SkinSet;
		nvrhi::BindingSetHandle m_LineSet;
		nvrhi::BindingSetHandle m_SSAOSet, m_SSAOBlurSetH, m_SSAOBlurSetV;
		nvrhi::BindingSetHandle m_FrameSet;	// The frame's data in set 1 (particles)
		nvrhi::BindingSetHandle m_ContactShadowSet, m_ContactShadowBlurSetH, m_ContactShadowBlurSetV;
		nvrhi::BindingSetHandle m_SkySet;
		std::vector<nvrhi::BindingSetHandle> m_BloomDownsampleSets, m_BloomUpsampleSets;
		nvrhi::BindingSetHandle m_TonemapSet, m_FXAASet;
		nvrhi::BindingSetHandle m_GridSet, m_OutlineSet;
		// One per texture (font atlases and UI images). The set holds the GPU texture, so no other texture
		// can take its address while the entry is here. The owner is only watched: once the game and the
		// asset cache let an image go, the entry (and its GPU texture) goes at this renderer's next BeginScene.
		struct TextureBinding
		{
			std::weak_ptr<const void> Owner;
			nvrhi::BindingSetHandle Set;
		};
		std::unordered_map<nvrhi::ITexture*, TextureBinding> m_TextureSets;
		std::unordered_map<nvrhi::ITexture*, TextureBinding> m_RepeatTextureSets;	// The same, with a wrapping sampler
		std::unordered_map<nvrhi::ITexture*, TextureBinding> m_PointTextureSets;	// The same, with a nearest-pixel sampler
	};

}
