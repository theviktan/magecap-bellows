// Descriptor layout shared by every mesh pass (set 0 = pass data, set 1 = material).

#ifndef BELLOWS_SCENE_BINDINGS_GLSL
#define BELLOWS_SCENE_BINDINGS_GLSL

#include "Common.glsl"

layout(set = 0, binding = 0, std140) uniform FrameBlock { FrameData u_Frame; };
layout(set = 0, binding = 1, std140) uniform LightBlock
{
	PointLight u_PointLights[MAX_POINT_LIGHTS];
	SpotLight u_SpotLights[MAX_SPOT_LIGHTS];
	AreaLight u_AreaLights[MAX_AREA_LIGHTS];
};
layout(set = 0, binding = 2) uniform texture2DArray u_ShadowMap;
layout(set = 0, binding = 3) uniform texture2D u_SSAO;
layout(set = 0, binding = 4) uniform textureCube u_IrradianceMap;
layout(set = 0, binding = 5) uniform textureCube u_PrefilteredMap;
layout(set = 0, binding = 6) uniform texture2D u_BRDFLut;
layout(set = 0, binding = 7) uniform sampler s_LinearClamp;
layout(set = 0, binding = 8) uniform samplerShadow s_ShadowCompare;
layout(set = 0, binding = 9) uniform sampler s_PointClamp;
layout(set = 0, binding = 10, std140) uniform DecalBlock
{
	uvec4 u_DecalCount;		// x = decals in use
	Decal u_Decals[MAX_DECALS];
};
layout(set = 0, binding = 11) uniform texture2DArray u_DecalAtlas;
layout(set = 0, binding = 12) uniform texture2D u_ContactShadows;	// The sun's, 1 lit; read when CameraParams.w is 1
// Area lights (AreaLights.glsl): the polygon tables (AreaLights.h), and their shadow maps, six faces each.
layout(set = 0, binding = 13) uniform texture2D u_LTCMatrix;		// Fetched texel by texel (32-bit floats)
layout(set = 0, binding = 14) uniform texture2D u_LTCAmplitude;
layout(set = 0, binding = 15) uniform texture2DArray u_AreaShadowMap;
layout(set = 0, binding = 16, std140) uniform AreaShadowBlock { mat4 u_AreaShadowFaces[MAX_SHADOWED_AREA_LIGHTS * 6]; };
// GI Volumes' baked probes (GIProbes.glsl): four texels a probe, every volume stacked along z, and the volumes.
layout(set = 0, binding = 17) uniform texture3D u_GIProbes0;	// rgb = the light's average (C0), a = 1 for a valid probe
layout(set = 0, binding = 18) uniform texture3D u_GIProbesR;	// xyz = red's lean along x, y and z
layout(set = 0, binding = 19) uniform texture3D u_GIProbesG;
layout(set = 0, binding = 20) uniform texture3D u_GIProbesB;
layout(set = 0, binding = 21, std140) uniform GIVolumeBlock
{
	uvec4 u_GIVolumeCount;		// x = volumes in use
	GIVolume u_GIVolumes[MAX_GI_VOLUMES];
};
// Reflection Probes' baked views (ReflectionProbes.glsl), prefiltered by roughness like the sky's, and the probes.
layout(set = 0, binding = 22) uniform textureCubeArray u_ReflectionProbeCubes;
layout(set = 0, binding = 23, std140) uniform ReflectionProbeBlock
{
	uvec4 u_ReflectionProbeCount;	// x = probes in use
	ReflectionProbe u_ReflectionProbes[MAX_REFLECTION_PROBES];
};

// A skinned draw's push constants. Static meshes are instanced: Mesh.vert reads each copy's transform and
// entity ID from its instance stream instead.
layout(push_constant) uniform ObjectBlock
{
	uint EntityID;
	uint JointOffset;		// The first of the draw's joint matrices in u_Joints
	uint PreviousJointOffset;	// Its matrices last frame (the same as JointOffset when it had none)
	uint Padding;
} u_Object;

struct MaterialData
{
	vec4 AlbedoColor;
	vec4 EmissiveColor;		// rgb = color * intensity
	vec4 Params;			// x = metallic, y = roughness, z = normal strength, w = alpha cutoff
	vec4 UVTransform;		// xy = tiling, zw = offset
	uvec4 Flags;			// x = alpha mode (0 opaque, 1 mask, 2 blend), y = texture presence bits
};

#define TEXTURE_ALBEDO		1u
#define TEXTURE_NORMAL		2u
#define TEXTURE_METAL_ROUGH	4u
#define TEXTURE_OCCLUSION	8u
#define TEXTURE_EMISSIVE	16u
#define TEXTURE_ROUGHNESS	32u
#define TEXTURE_METALLIC	64u

// Each texture's place in Flags.w, which holds the UV map it reads (3 bits apiece, MaterialTexture order).
#define UV_ALBEDO		0u
#define UV_NORMAL		1u
#define UV_METAL_ROUGH	2u
#define UV_OCCLUSION	3u
#define UV_EMISSIVE		4u
#define UV_ROUGHNESS	5u
#define UV_METALLIC		6u

// The UV map 'map' (0 to 7) from a vertex's first map and the rest, two to a vec4 (MeshUVMaps.glsl).
vec2 PickUVMap(uint map, vec2 firstUV, vec4 maps[4])
{
	if (map == 0u)
		return firstUV;
	vec4 pair = maps[(map - 1u) >> 1u];
	return ((map - 1u) & 1u) == 0u ? pair.xy : pair.zw;
}

// Terrain.frag binds its own set 1 (layer textures) and defines BELLOWS_TERRAIN_MATERIAL to leave this out.
#ifndef BELLOWS_TERRAIN_MATERIAL
layout(set = 1, binding = 0, std140) uniform MaterialBlock { MaterialData u_Material; };
layout(set = 1, binding = 1) uniform texture2D u_AlbedoMap;
layout(set = 1, binding = 2) uniform texture2D u_NormalMap;
layout(set = 1, binding = 3) uniform texture2D u_MetallicRoughnessMap;
layout(set = 1, binding = 4) uniform texture2D u_OcclusionMap;
layout(set = 1, binding = 5) uniform texture2D u_EmissiveMap;
layout(set = 1, binding = 6) uniform sampler s_Material;
layout(set = 1, binding = 7) uniform texture2D u_RoughnessMap;	// Grayscale (red channel)
layout(set = 1, binding = 8) uniform texture2D u_MetallicMap;	// Grayscale (red channel)

vec2 MaterialUV(vec2 uv)
{
	return uv * u_Material.UVTransform.xy + u_Material.UVTransform.zw;
}

// The tiled and offset UV that texture 'texture' (UV_ALBEDO and so on) reads, from the map it is set to.
vec2 MaterialTextureUV(uint texture, vec2 firstUV, vec4 maps[4])
{
	return MaterialUV(PickUVMap((u_Material.Flags.w >> (texture * 3u)) & 7u, firstUV, maps));
}

// Fragment shaders only (a mip bias, for upscaling, has no meaning in a vertex shader): vertex
// shaders that include this file define BELLOWS_VERTEX_SHADER first.
#ifndef BELLOWS_VERTEX_SHADER
vec4 SampleAlbedo(vec2 uv)
{
	vec4 albedo = u_Material.AlbedoColor;
	if ((u_Material.Flags.y & TEXTURE_ALBEDO) != 0u)
		albedo *= texture(sampler2D(u_AlbedoMap, s_Material), uv, u_Frame.TemporalParams.y);
	return albedo;
}
#endif

#endif

#endif
