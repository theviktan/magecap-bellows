#version 460
#extension GL_GOOGLE_include_directive : require
// Forward PBR lighting: directional light with soft shadows, point and spot lights,
// image-based lighting, SSAO and emissive. Writes linear HDR color.

#include "SceneBindings.glsl"
#include "Decals.glsl"
#include "PBR.glsl"
#include "Shadows.glsl"
#include "Lighting.glsl"

layout(location = 0) in vec3 v_WorldPosition;
layout(location = 1) in vec3 v_Normal;
layout(location = 2) in vec4 v_Tangent;
layout(location = 3) in vec2 v_TexCoord;
layout(location = 4) in float v_ViewDepth;
layout(location = 6) in vec4 v_UVMaps[4];
layout(location = 12) in vec4 v_Color;

layout(location = 0) out vec4 o_Color;
layout(location = 1) out vec4 o_EnvironmentReflection;	// For screen-space reflections (the opaque pass only)
layout(location = 2) out vec4 o_ReflectionWeight;

vec3 ComputeNormal(vec2 uv)
{
	vec3 N = normalize(v_Normal);
	if (!gl_FrontFacing)
		N = -N;

	if ((u_Material.Flags.y & TEXTURE_NORMAL) == 0u)
		return N;

	// Only x and y are read: imported normal maps are BC5, which keeps two channels. z is what makes the
	// normal a unit vector, which a normal map's z is anyway.
	vec2 normalXY = texture(sampler2D(u_NormalMap, s_Material), uv, u_Frame.TemporalParams.y).xy * 2.0 - 1.0;
	vec3 tangentNormal = vec3(normalXY, sqrt(max(1.0 - dot(normalXY, normalXY), 0.0)));
	tangentNormal.xy *= u_Material.Params.z;

	vec3 T;
	vec3 B;
	if (abs(v_Tangent.w) > 0.5)
	{
		T = normalize(v_Tangent.xyz - N * dot(N, v_Tangent.xyz));
		B = cross(N, T) * v_Tangent.w;
	}
	else
	{
		// No tangents in the mesh: derive a frame from screen-space derivatives.
		vec3 dp1 = dFdx(v_WorldPosition);
		vec3 dp2 = dFdy(v_WorldPosition);
		vec2 duv1 = dFdx(uv);
		vec2 duv2 = dFdy(uv);
		vec3 dp2perp = cross(dp2, N);
		vec3 dp1perp = cross(N, dp1);
		T = dp2perp * duv1.x + dp1perp * duv2.x;
		B = dp2perp * duv1.y + dp1perp * duv2.y;
		float invMax = inversesqrt(max(dot(T, T), dot(B, B)) + 1e-12);
		T *= invMax;
		B *= invMax;
	}
	return normalize(mat3(T, B, N) * tangentNormal);
}

// The UV texture 'texture' (UV_ALBEDO and so on) reads: each can be on any of the mesh's UV maps.
vec2 TextureUV(uint texture)
{
	return MaterialTextureUV(texture, v_TexCoord, v_UVMaps);
}

void main()
{
	vec4 albedoSample = SampleAlbedo(TextureUV(UV_ALBEDO)) * v_Color;
	uint alphaMode = u_Material.Flags.x;
	if (alphaMode == 1u && albedoSample.a < u_Material.Params.w)
		discard;

	vec3 albedo = albedoSample.rgb;
	float alpha = alphaMode == 2u ? albedoSample.a : 1.0;

	// Unlit (KHR_materials_unlit): the base color as it is, plus emissive; no lights, shade, ambient
	// occlusion or environment.
	if (u_Material.Flags.z == 1u)
	{
		vec3 unlitEmissive = u_Material.EmissiveColor.rgb;
		if ((u_Material.Flags.y & TEXTURE_EMISSIVE) != 0u)
			unlitEmissive *= texture(sampler2D(u_EmissiveMap, s_Material), TextureUV(UV_EMISSIVE), u_Frame.TemporalParams.y).rgb;
		o_Color = vec4(ApplySceneFog(albedo + unlitEmissive, v_WorldPosition), alpha);
		o_EnvironmentReflection = vec4(0.0, 0.0, 0.0, 1.0);
		o_ReflectionWeight = vec4(0.0);
		return;
	}

	float metallic = u_Material.Params.x;
	float roughness = u_Material.Params.y;
	if ((u_Material.Flags.y & TEXTURE_METAL_ROUGH) != 0u)
	{
		vec4 metalRough = texture(sampler2D(u_MetallicRoughnessMap, s_Material), TextureUV(UV_METAL_ROUGH), u_Frame.TemporalParams.y);
		roughness *= metalRough.g;
		metallic *= metalRough.b;
	}
	if ((u_Material.Flags.y & TEXTURE_ROUGHNESS) != 0u)
		roughness *= texture(sampler2D(u_RoughnessMap, s_Material), TextureUV(UV_ROUGHNESS), u_Frame.TemporalParams.y).r;
	if ((u_Material.Flags.y & TEXTURE_METALLIC) != 0u)
		metallic *= texture(sampler2D(u_MetallicMap, s_Material), TextureUV(UV_METALLIC), u_Frame.TemporalParams.y).r;
	roughness = clamp(roughness, 0.045, 1.0);
	metallic = clamp(metallic, 0.0, 1.0);

	float occlusion = 1.0;
	if ((u_Material.Flags.y & TEXTURE_OCCLUSION) != 0u)
		occlusion = texture(sampler2D(u_OcclusionMap, s_Material), TextureUV(UV_OCCLUSION), u_Frame.TemporalParams.y).r;

	vec3 N = ComputeNormal(TextureUV(UV_NORMAL));
	vec3 geometricNormal = normalize(v_Normal) * (gl_FrontFacing ? 1.0 : -1.0);
	// Transparent surfaces take no SSAO or decals (a decal would float over what's behind them).
	vec3 color = ShadeSurface(v_WorldPosition, v_ViewDepth, albedo, N, geometricNormal, metallic, roughness, occlusion,
		alphaMode != 2u, alphaMode != 2u);

	// Emissive
	vec3 emissive = u_Material.EmissiveColor.rgb;
	if ((u_Material.Flags.y & TEXTURE_EMISSIVE) != 0u)
		emissive *= texture(sampler2D(u_EmissiveMap, s_Material), TextureUV(UV_EMISSIVE), u_Frame.TemporalParams.y).rgb;
	color += emissive;

	o_Color = vec4(ApplySceneFog(color, v_WorldPosition), alpha);
	ReflectionTargets(v_WorldPosition, o_EnvironmentReflection, o_ReflectionWeight);
}
