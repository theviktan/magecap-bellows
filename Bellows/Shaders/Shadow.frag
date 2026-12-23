#version 460
#extension GL_GOOGLE_include_directive : require
// Alpha-tested shadow casters. Opaque materials skip all work and only write depth.

struct MaterialData
{
	vec4 AlbedoColor;
	vec4 EmissiveColor;
	vec4 Params;
	vec4 UVTransform;
	uvec4 Flags;
};

layout(set = 1, binding = 0, std140) uniform MaterialBlock { MaterialData u_Material; };
layout(set = 1, binding = 1) uniform texture2D u_AlbedoMap;
layout(set = 1, binding = 6) uniform sampler s_Material;

layout(location = 0) in vec2 v_TexCoord;
layout(location = 1) in vec4 v_UVMaps[4];

#ifdef BELLOWS_CUSTOM
// A custom shader (Bellows compiles this file again with the .bshader's code; the built-in build has none):
// its surface() runs for every caster, so a point it discards (a dissolve) leaves a hole in the shadow too.
// The shadow pass has no camera: VIEW_DIR and LIGHT_DIRECTION are the surface's normal, LIGHT_COLOR is white,
// and only albedo and alpha come from the material, the rest at their plain values.
layout(location = 5) in vec3 v_WorldPosition;
layout(location = 6) in vec3 v_Normal;
layout(location = 7) in vec4 v_Color;

layout(push_constant) uniform ShadowBlock
{
	mat4 LightViewProjection;
	uvec4 Skin;
	vec4 CustomShaderParams;	// xyz = the render origin, w = TIME
} u_Shadow;

#include "BellowsCustom.glsl"

void main()
{
	uint map = u_Material.Flags.w & 7u;
	vec2 albedoUV = v_TexCoord;
	if (map != 0u)
	{
		vec4 pair = v_UVMaps[(map - 1u) >> 1u];
		albedoUV = ((map - 1u) & 1u) == 0u ? pair.xy : pair.zw;
	}
	vec4 albedo = u_Material.AlbedoColor * v_Color;
	if ((u_Material.Flags.y & 1u) != 0u)
		albedo *= texture(sampler2D(u_AlbedoMap, s_Material), albedoUV * u_Material.UVTransform.xy + u_Material.UVTransform.zw);

	vec3 normal = normalize(v_Normal) * (gl_FrontFacing ? 1.0 : -1.0);
	ALBEDO = albedo.rgb;
	ALPHA = albedo.a;
	NORMAL = normal;
	METALLIC = u_Material.Params.x;
	ROUGHNESS = u_Material.Params.y;
	OCCLUSION = 1.0;
	EMISSION = u_Material.EmissiveColor.rgb;
	UV = v_TexCoord;
	UV2 = v_UVMaps[0].xy;
	COLOR = v_Color;
	WORLD_POSITION = v_WorldPosition + u_Shadow.CustomShaderParams.xyz;
	VIEW_DIR = normal;
	FRONT_FACING = gl_FrontFacing;
	TIME = u_Shadow.CustomShaderParams.w;
	LIGHT_DIRECTION = normal;
	LIGHT_COLOR = vec3(1.0);
	BellowsCustomSurface();

	if (u_Material.Flags.x == 1u && ALPHA < u_Material.Params.w)
		discard;
}
#else
void main()
{
	if (u_Material.Flags.x != 1u)
		return;

	// The albedo's UV map: Flags.w's lowest three bits (SceneBindings.glsl's PickUVMap).
	uint map = u_Material.Flags.w & 7u;
	vec2 albedoUV = v_TexCoord;
	if (map != 0u)
	{
		vec4 pair = v_UVMaps[(map - 1u) >> 1u];
		albedoUV = ((map - 1u) & 1u) == 0u ? pair.xy : pair.zw;
	}
	vec2 uv = albedoUV * u_Material.UVTransform.xy + u_Material.UVTransform.zw;
	float alpha = u_Material.AlbedoColor.a;
	if ((u_Material.Flags.y & 1u) != 0u)
		alpha *= texture(sampler2D(u_AlbedoMap, s_Material), uv).a;
	if (alpha < u_Material.Params.w)
		discard;
}
#endif
