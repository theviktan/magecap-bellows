#pragma once

// C++ mirrors of the GLSL uniform blocks (std140). Field order and sizes must match
// Bellows/Shaders/Include/Common.glsl and SceneBindings.glsl exactly; static_asserts guard the layout.

#include <glm/glm.hpp>

#include <cstdint>

namespace Bellows::ShaderInterop {

	constexpr uint32_t MaxCascades = 4;
	constexpr uint32_t MaxPointLights = 64;
	constexpr uint32_t MaxSpotLights = 32;
	constexpr uint32_t MaxAreaLights = 16;
	constexpr uint32_t MaxShadowedAreaLights = 4;	// Each takes six faces of the area light shadow map
	constexpr uint32_t MaxDecals = 64;
	constexpr uint32_t MaxGIVolumes = 8;
	constexpr uint32_t MaxReflectionProbes = 8;	// In view at once, each a cube of the reflection probe array
	constexpr uint32_t MaxDecalTextures = 16;	// Layers of the decal atlas

	struct FrameData
	{
		glm::mat4 View;
		glm::mat4 Projection;
		glm::mat4 ViewProjection;
		glm::mat4 InverseView;
		glm::mat4 InverseProjection;
		glm::mat4 InverseViewProjection;
		glm::vec4 CameraPosition;
		glm::vec4 ViewportSize;
		glm::vec4 CameraParams;

		glm::vec4 DirectionalLightDirection;
		glm::vec4 DirectionalLightColor;
		glm::mat4 CascadeViewProjection[MaxCascades];
		glm::vec4 CascadeInfo[MaxCascades];
		glm::vec4 CascadeSplits;
		glm::vec4 ShadowParams;
		glm::vec4 ShadowParams2;

		glm::vec4 EnvironmentParams;
		glm::vec4 AmbientColor;
		glm::vec4 FeatureFlags;

		glm::vec4 FogColor;
		glm::vec4 FogParams;
		glm::vec4 FogParams2;

		glm::mat4 UnjitteredViewProjection;
		glm::mat4 PreviousViewProjection;
		glm::vec4 TemporalParams;

		glm::vec4 AreaLightParams;
		glm::vec4 CustomShaderParams;	// Custom shaders: xyz = the render origin (positions are relative to it), w = TIME
		glm::vec4 CustomShaderPrevious;	// Custom shaders: x = last frame's TIME (TAA's motion vectors)
	};

	struct PointLight
	{
		glm::vec4 PositionRange;
		glm::vec4 ColorIntensity;
	};

	struct SpotLight
	{
		glm::vec4 PositionRange;
		glm::vec4 DirectionCosOuter;
		glm::vec4 ColorIntensity;
		glm::vec4 Params;
	};

	struct AreaLight
	{
		glm::vec4 PositionRange;
		glm::vec4 RightShape;
		glm::vec4 UpTwoSided;
		glm::vec4 ColorRadiance;
		glm::vec4 Size;
		glm::vec4 Shadow;
	};

	struct LightData
	{
		PointLight PointLights[MaxPointLights];
		SpotLight SpotLights[MaxSpotLights];
		AreaLight AreaLights[MaxAreaLights];
	};

	struct AreaShadowData
	{
		glm::mat4 FaceViewProjection[MaxShadowedAreaLights * 6];
	};

	// A GI Volume's probes in the probe textures (GIProbes.glsl).
	struct GIVolume
	{
		glm::mat4 GridFromWorld;	// Camera-relative position into probe coordinates (0 to Counts - 1)
		glm::vec4 Counts;			// xyz = probes along each axis, w = the first z slice in the probe textures
		glm::vec4 Spacing;			// xyz = meters between probes along each axis, w = how far a surface's point moves out along its normal
		glm::vec4 Params;			// x = intensity, y = fade distance outside the box (meters)
	};

	struct GIVolumeData
	{
		glm::uvec4 Count;			// x = volumes in use, in order: later ones (smaller) are laid over earlier ones
		GIVolume Volumes[MaxGIVolumes];
	};

	// A Reflection Probe's cube in the reflection probe array (ReflectionProbes.glsl).
	struct ReflectionProbe
	{
		glm::mat4 BoxFromWorld;		// Camera-relative position into the box (-0.5 to 0.5 on each axis)
		glm::vec4 Position;			// xyz = where its view was seen from (camera-relative), w = its cube in the array
		glm::vec4 Extent;			// xyz = the box's size in meters along its axes, w = the cube's last mip
		glm::vec4 Params;			// x = intensity, y = fade distance outside the box (meters), z = 1 for box projection
	};

	struct ReflectionProbeData
	{
		glm::uvec4 Count;			// x = probes in use, in order: later ones (smaller) are laid over earlier ones
		ReflectionProbe Probes[MaxReflectionProbes];
	};

	struct Decal
	{
		glm::mat4 WorldToDecal;		// Into the decal's unit box (-0.5 to 0.5 on each axis)
		glm::vec4 Color;			// Tint and opacity
		glm::vec4 Up;				// xyz = the direction it projects from (world), w = cos(its max angle)
		glm::vec4 Params;			// x = atlas layer (-1 = no image)
	};

	struct DecalData
	{
		glm::uvec4 Count;			// x = decals in use
		Decal Decals[MaxDecals];
	};

	// A skinned draw's push constants in the mesh passes. Static meshes take theirs from InstanceData.
	struct ObjectData
	{
		uint32_t EntityID;
		uint32_t JointOffset;	// The first of the draw's joint matrices
		uint32_t PreviousJointOffset;	// The first of its matrices last frame (the same as JointOffset when there were none)
		uint32_t Padding;
	};

	// One copy of a static mesh in an instanced draw: the per-instance vertex stream (buffer 1) of
	// Mesh.vert and Shadow.vert.
	struct InstanceData
	{
		glm::mat4 Model;
		glm::uvec4 Params;		// x = entity ID (render ID, 0 = none)
		glm::mat4 PreviousModel;	// Where it was last frame, relative to this frame's camera (for motion vectors)
	};

	// The shadow pass's push constants, for static and skinned casters alike.
	struct ShadowData
	{
		glm::mat4 LightViewProjection;
		glm::uvec4 Skin;		// Skinned casters: x = the first of the draw's joint matrices
		glm::vec4 CustomShaderParams;	// As FrameData's, for custom shaders' shadows
	};

	struct MaterialData
	{
		glm::vec4 AlbedoColor;
		glm::vec4 EmissiveColor;
		glm::vec4 Params;		// metallic, roughness, normal strength, alpha cutoff
		glm::vec4 UVTransform;	// tiling xy, offset zw
		glm::uvec4 Flags;		// alpha mode, texture bits, unlit (1) or lit (0), each texture's UV map (3 bits each, texture-bit order)
	};

	// A terrain's lighting pass (Terrain.frag, set 1): its layers and how its weight maps line up with it.
	struct TerrainLayerData
	{
		glm::vec4 TintRepeats;	// rgb = tint, w = how many times the layer's texture repeats across the terrain
		glm::vec4 Params;		// x = roughness, y = metallic, z = normal strength
	};

	struct TerrainShaderData
	{
		TerrainLayerData Layers[8];
		glm::uvec4 Info;		// x = layer count, y = layers with an albedo texture (bits), z = with a normal map (bits)
		glm::vec4 WeightUV;		// xy = scale, zw = offset from the terrain's 0-1 coordinates to its weight maps' texel centers
	};

	// A screen effect's pass (ScreenEffect.frag's ScreenEffectBlock).
	struct ScreenEffectData
	{
		glm::mat4 InverseProjection;	// The camera's, unjittered
		glm::vec4 Screen;				// xy: one pixel in UV; z: near plane; w: far plane
		glm::vec4 Time;					// x: the shaders' TIME
	};

	// Push constants of the text passes (Text.vert, Text.frag, TextID.frag).
	struct TextData
	{
		glm::mat4 ViewProjection;
		glm::vec4 Params;		// Text: distance range in atlas pixels. Particles: see Particle.frag
		glm::vec4 Params2;		// Particles only (effect surfaces), as are the next two
		glm::vec4 Params3;
		glm::vec4 Params4;
	};

	// One GPU particle emitter's settings for its compute passes and its draw (Include/GpuParticles.glsl).
	constexpr uint32_t MaxGpuParticleKeys = 8;

	struct GpuParticleData
	{
		glm::mat4 EmitterToWorld;
		glm::vec4 Pull;			// xyz: gravity's pull (m/s², in the particles' space); w: speed kept over the step (drag)
		glm::vec4 Noise;		// x: strength, y: frequency, z: clock, w: phase
		glm::uvec4 Counts;		// x: particles to send, y: capacity, z: serial of the first, w: seed
		glm::vec4 Step;			// x: seconds; y: TIME, for a particles shader; zw unused
		glm::vec4 Shape;		// xyz: shape size; w: shape (0 point, 1 sphere, 2 box, 3 ring, 4 line)
		glm::vec4 Spawn;		// x: speed, y: speed variation, z: cosine of the spread angle, w: 1 = outward
		glm::vec4 Life;			// x: lifetime, y: lifetime variation, z: 1 = world space, w: minimum lifetime
		glm::vec4 Turning;		// Radians: x start rotation, y its variation; per second: z spin, w its variation
		glm::vec4 Size;			// x: start size, y: end size, z: size curve keys, w: color gradient keys
		glm::vec4 SizeKeys[MaxGpuParticleKeys];	// x: time, y: value
		glm::vec4 ColorKeys[MaxGpuParticleKeys];
		glm::vec4 ColorTimes[MaxGpuParticleKeys / 4];
		glm::vec4 StartColor;
		glm::vec4 EndColor;
		glm::vec4 Look;			// x: intensity, y: facing (0 camera, 1 stretched, 2 flat), z: stretch seconds, w: flipbook fps
		glm::vec4 Flipbook;		// x: columns, y: rows, z: 1 = random start frame
		glm::vec4 FlatNormal;	// xyz: the plane flat particles lie in (the emitter's +Y, world)
	};

	enum MaterialTextureBits : uint32_t
	{
		TextureAlbedo = 1u << 0,
		TextureNormal = 1u << 1,
		TextureMetallicRoughness = 1u << 2,
		TextureOcclusion = 1u << 3,
		TextureEmissive = 1u << 4,
		TextureRoughness = 1u << 5,
		TextureMetallic = 1u << 6,
	};

	static_assert(sizeof(FrameData) % 16 == 0, "FrameData must be 16-byte aligned for std140");
	static_assert(sizeof(FrameData) == 6 * 64 + 3 * 16 + 2 * 16 + 4 * 64 + 4 * 16 + 3 * 16 + 3 * 16 + 3 * 16 + 2 * 64 + 16 + 16 + 16 + 16, "FrameData layout mismatch");
	static_assert(sizeof(LightData) == MaxPointLights * 32 + MaxSpotLights * 64 + MaxAreaLights * 96, "LightData layout mismatch");
	static_assert(sizeof(AreaShadowData) == MaxShadowedAreaLights * 6 * 64, "AreaShadowData layout mismatch");
	static_assert(sizeof(Decal) == 112, "Decal layout mismatch");
	static_assert(sizeof(GIVolume) == 112, "GIVolume layout mismatch");
	static_assert(sizeof(GIVolumeData) == 16 + MaxGIVolumes * 112, "GIVolumeData layout mismatch");
	static_assert(sizeof(ReflectionProbe) == 112, "ReflectionProbe layout mismatch");
	static_assert(sizeof(ReflectionProbeData) == 16 + MaxReflectionProbes * 112, "ReflectionProbeData layout mismatch");
	static_assert(sizeof(DecalData) == 16 + MaxDecals * 112, "DecalData layout mismatch");
	static_assert(sizeof(ObjectData) == 16, "ObjectData layout mismatch");
	static_assert(sizeof(InstanceData) == 144, "InstanceData layout mismatch");
	static_assert(sizeof(ShadowData) == 96, "ShadowData layout mismatch");
	static_assert(sizeof(MaterialData) == 80, "MaterialData layout mismatch");
	static_assert(sizeof(TerrainShaderData) == 288, "TerrainShaderData layout mismatch");
	static_assert(sizeof(GpuParticleData) == 64 + 16 * 14 + 16 * 2 * MaxGpuParticleKeys + 16 * (MaxGpuParticleKeys / 4), "GpuParticleData layout mismatch");
	static_assert(sizeof(ScreenEffectData) == 96, "ScreenEffectData layout mismatch");
	static_assert(sizeof(TextData) == 128, "TextData layout mismatch");	// The most push constants every GPU takes

}
