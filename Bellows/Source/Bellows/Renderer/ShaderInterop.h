#pragma once

// C++ mirrors of the GLSL uniform blocks (std140). Field order and sizes must match
// Bellows/Shaders/Include/Common.glsl and SceneBindings.glsl exactly; static_asserts guard the layout.

#include <glm/glm.hpp>

#include <cstdint>

namespace Bellows::ShaderInterop {

	constexpr uint32_t MaxCascades = 4;
	constexpr uint32_t MaxPointLights = 64;
	constexpr uint32_t MaxSpotLights = 32;
	constexpr uint32_t MaxDecals = 64;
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

	struct LightData
	{
		PointLight PointLights[MaxPointLights];
		SpotLight SpotLights[MaxSpotLights];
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
		uint32_t Padding[2];
	};

	// One copy of a static mesh in an instanced draw: the per-instance vertex stream (buffer 1) of
	// Mesh.vert and Shadow.vert.
	struct InstanceData
	{
		glm::mat4 Model;
		glm::uvec4 Params;		// x = entity ID (render ID, 0 = none)
	};

	// The shadow pass's push constants, for static and skinned casters alike.
	struct ShadowData
	{
		glm::mat4 LightViewProjection;
		glm::uvec4 Skin;		// Skinned casters: x = the first of the draw's joint matrices
	};

	struct MaterialData
	{
		glm::vec4 AlbedoColor;
		glm::vec4 EmissiveColor;
		glm::vec4 Params;		// metallic, roughness, normal strength, alpha cutoff
		glm::vec4 UVTransform;	// tiling xy, offset zw
		glm::uvec4 Flags;		// alpha mode, texture bits, unlit (1) or lit (0), unused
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

	// Push constants of the text passes (Text.vert, Text.frag, TextID.frag).
	struct TextData
	{
		glm::mat4 ViewProjection;
		glm::vec4 Params;		// Text: distance range in atlas pixels. Particles: see Particle.frag
		glm::vec4 Params2;		// Particles only (effect surfaces), as are the next two
		glm::vec4 Params3;
		glm::vec4 Params4;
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
	static_assert(sizeof(FrameData) == 6 * 64 + 3 * 16 + 2 * 16 + 4 * 64 + 4 * 16 + 3 * 16 + 3 * 16, "FrameData layout mismatch");
	static_assert(sizeof(LightData) == MaxPointLights * 32 + MaxSpotLights * 64, "LightData layout mismatch");
	static_assert(sizeof(Decal) == 112, "Decal layout mismatch");
	static_assert(sizeof(DecalData) == 16 + MaxDecals * 112, "DecalData layout mismatch");
	static_assert(sizeof(ObjectData) == 16, "ObjectData layout mismatch");
	static_assert(sizeof(InstanceData) == 80, "InstanceData layout mismatch");
	static_assert(sizeof(ShadowData) == 80, "ShadowData layout mismatch");
	static_assert(sizeof(MaterialData) == 80, "MaterialData layout mismatch");
	static_assert(sizeof(TerrainShaderData) == 288, "TerrainShaderData layout mismatch");
	static_assert(sizeof(TextData) == 128, "TextData layout mismatch");	// The most push constants every GPU takes

}
