#version 460
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_samplerless_texture_functions : require
// Adds screen-space reflections into the scene: where a reflection was found, its color takes the place
// of the environment's, by how sure the hit is. Blended additively (the result can be negative, taking
// the environment's reflection away).

#include "PostProcess.glsl"

layout(set = 0, binding = 1) uniform texture2D u_Reflection;	// rgb = reflected color, a = how sure
layout(set = 0, binding = 2) uniform texture2D u_Environment;	// rgb = the environment reflection the surface got
layout(set = 0, binding = 3) uniform texture2D u_Weight;		// rgb = how much reflected light it lets through

layout(location = 0) in vec2 v_UV;
layout(location = 0) out vec4 o_Color;

void main()
{
	ivec2 pixel = ivec2(gl_FragCoord.xy);
	vec4 reflection = texelFetch(u_Reflection, pixel, 0);
	if (reflection.a <= 0.0)
		discard;
	vec3 environment = texelFetch(u_Environment, pixel, 0).rgb;
	vec3 weight = texelFetch(u_Weight, pixel, 0).rgb;
	o_Color = vec4((reflection.rgb * weight - environment) * reflection.a, 0.0);
}
