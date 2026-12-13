#version 460
#extension GL_GOOGLE_include_directive : require
// A terrain's lighting pass: up to eight texture layers blended by the weights painted on it, then lit
// like every other surface (Lighting.glsl). The depth, shadow and ID passes draw terrains as plain meshes.

#define BELLOWS_TERRAIN_MATERIAL
#include "SceneBindings.glsl"
#include "Decals.glsl"
#include "PBR.glsl"
#include "Shadows.glsl"
#include "Lighting.glsl"

#define MAX_TERRAIN_LAYERS 8

struct TerrainLayer
{
	vec4 TintRepeats;	// rgb = tint, w = repeats across the terrain
	vec4 Params;		// x = roughness, y = metallic, z = normal strength
};

layout(set = 1, binding = 0, std140) uniform TerrainBlock
{
	TerrainLayer Layers[MAX_TERRAIN_LAYERS];
	uvec4 Info;			// x = layer count, y = albedo texture bits, z = normal map bits
	vec4 WeightUV;		// xy = scale, zw = offset onto the weight maps' texel centers
} u_Terrain;
layout(set = 1, binding = 1) uniform texture2D u_Weights0;		// Layers 0-3
layout(set = 1, binding = 2) uniform texture2D u_Weights1;		// Layers 4-7
layout(set = 1, binding = 3) uniform texture2DArray u_LayerAlbedo;
layout(set = 1, binding = 4) uniform texture2DArray u_LayerNormal;
layout(set = 1, binding = 5) uniform sampler s_Layers;
layout(set = 1, binding = 6) uniform sampler s_Weights;

layout(location = 0) in vec3 v_WorldPosition;
layout(location = 1) in vec3 v_Normal;
layout(location = 2) in vec4 v_Tangent;
layout(location = 3) in vec2 v_TexCoord;
layout(location = 4) in float v_ViewDepth;

layout(location = 0) out vec4 o_Color;
layout(location = 1) out vec4 o_EnvironmentReflection;	// For screen-space reflections
layout(location = 2) out vec4 o_ReflectionWeight;

void main()
{
	vec2 weightUV = v_TexCoord * u_Terrain.WeightUV.xy + u_Terrain.WeightUV.zw;
	vec4 w0 = texture(sampler2D(u_Weights0, s_Weights), weightUV);
	vec4 w1 = texture(sampler2D(u_Weights1, s_Weights), weightUV);
	float weights[MAX_TERRAIN_LAYERS] = float[](w0.x, w0.y, w0.z, w0.w, w1.x, w1.y, w1.z, w1.w);
	uint layerCount = min(u_Terrain.Info.x, uint(MAX_TERRAIN_LAYERS));
	float total = 0.0;
	for (uint i = 0u; i < layerCount; i++)
		total += weights[i];
	if (total < 1e-4)
	{
		weights[0] = 1.0;
		total = 1.0;
	}

	vec3 geometricNormal = normalize(v_Normal) * (gl_FrontFacing ? 1.0 : -1.0);
	// The layers' textures run along the terrain's own 0-1 coordinates, so one frame from screen-space
	// derivatives serves every layer.
	vec3 dp1 = dFdx(v_WorldPosition);
	vec3 dp2 = dFdy(v_WorldPosition);
	vec2 duv1 = dFdx(v_TexCoord);
	vec2 duv2 = dFdy(v_TexCoord);
	vec3 dp2perp = cross(dp2, geometricNormal);
	vec3 dp1perp = cross(geometricNormal, dp1);
	vec3 T = dp2perp * duv1.x + dp1perp * duv2.x;
	vec3 B = dp2perp * duv1.y + dp1perp * duv2.y;
	float invMax = inversesqrt(max(dot(T, T), dot(B, B)) + 1e-20);
	mat3 frame = mat3(T * invMax, B * invMax, geometricNormal);

	vec3 albedo = vec3(0.0);
	vec3 tangentNormal = vec3(0.0);
	float roughness = 0.0;
	float metallic = 0.0;
	for (uint i = 0u; i < layerCount; i++)
	{
		float weight = weights[i] / total;
		if (weight < 0.002)
			continue;
		TerrainLayer layer = u_Terrain.Layers[i];
		vec3 uvw = vec3(v_TexCoord * layer.TintRepeats.w, float(i));
		vec3 layerAlbedo = layer.TintRepeats.rgb;
		if ((u_Terrain.Info.y & (1u << i)) != 0u)
			layerAlbedo *= texture(sampler2DArray(u_LayerAlbedo, s_Layers), uvw, u_Frame.TemporalParams.y).rgb;
		vec3 layerNormal = vec3(0.0, 0.0, 1.0);
		if ((u_Terrain.Info.z & (1u << i)) != 0u)
		{
			layerNormal = texture(sampler2DArray(u_LayerNormal, s_Layers), uvw, u_Frame.TemporalParams.y).xyz * 2.0 - 1.0;
			layerNormal.xy *= layer.Params.z;
		}
		albedo += layerAlbedo * weight;
		tangentNormal += layerNormal * weight;
		roughness += layer.Params.x * weight;
		metallic += layer.Params.y * weight;
	}

	vec3 N = normalize(frame * tangentNormal);
	roughness = clamp(roughness, 0.045, 1.0);
	metallic = clamp(metallic, 0.0, 1.0);
	vec3 color = ShadeSurface(v_WorldPosition, v_ViewDepth, albedo, N, geometricNormal, metallic, roughness, 1.0, true, true);
	o_Color = vec4(ApplySceneFog(color, v_WorldPosition), 1.0);
	ReflectionTargets(v_WorldPosition, o_EnvironmentReflection, o_ReflectionWeight);
}
