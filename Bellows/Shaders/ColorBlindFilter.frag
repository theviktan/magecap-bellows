#version 460
#extension GL_GOOGLE_include_directive : require
// The color-blind screen filter over the finished frame, UI included: one correction matrix in linear RGB,
// worked out on the CPU (Renderer/ColorBlindFilter.cpp, which also holds this math for the tests).

#include "PostProcess.glsl"

layout(set = 0, binding = 0, std140) uniform ColorFilterBlock
{
	vec4 Columns[3];	// The correction matrix's columns (xyz)
} u_Filter;

layout(set = 0, binding = 1) uniform texture2D u_Source;

layout(location = 0) in vec2 v_UV;
layout(location = 0) out vec4 o_Color;

// The sRGB curve, carried on past 1 for HDR highlights and mirrored below 0.
vec3 Decode(vec3 value)
{
	vec3 magnitude = abs(value);
	vec3 low = magnitude / 12.92;
	vec3 high = pow((magnitude + 0.055) / 1.055, vec3(2.4));
	return sign(value) * mix(low, high, step(vec3(0.04045), magnitude));
}

vec3 Encode(vec3 value)
{
	vec3 magnitude = abs(value);
	vec3 low = magnitude * 12.92;
	vec3 high = 1.055 * pow(magnitude, vec3(1.0 / 2.4)) - 0.055;
	return sign(value) * mix(low, high, step(vec3(0.0031308), magnitude));
}

void main()
{
	vec4 source = texelFetch(sampler2D(u_Source, s_PointClamp), ivec2(gl_FragCoord.xy), 0);
	mat3 correction = mat3(u_Filter.Columns[0].xyz, u_Filter.Columns[1].xyz, u_Filter.Columns[2].xyz);
	vec3 corrected = max(correction * Decode(source.rgb), vec3(0.0));
	o_Color = vec4(Encode(corrected), source.a);
}
