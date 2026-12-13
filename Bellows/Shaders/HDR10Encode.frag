#version 460
#extension GL_GOOGLE_include_directive : require
// The last pass with an HDR screen: the frame (sRGB-encoded, 1.0 = UI white, highlights above) to the
// HDR10 signal: light in nits, Rec. 2020 colors and the PQ curve (SMPTE ST 2084). HDR::EncodeHDR10 in
// HDROutput.cpp does the same for one pixel.

#include "PostProcess.glsl"

layout(set = 0, binding = 0, std140) uniform EncodeBlock
{
	vec4 Params;	// x = UI brightness in nits, y = peak brightness in nits
} u_Encode;

layout(set = 0, binding = 1) uniform texture2D u_Source;

layout(location = 0) in vec2 v_UV;
layout(location = 0) out vec4 o_Color;

vec3 EncodePQ(vec3 nits)
{
	const float m1 = 2610.0 / 16384.0;
	const float m2 = 2523.0 / 4096.0 * 128.0;
	const float c1 = 3424.0 / 4096.0;
	const float c2 = 2413.0 / 4096.0 * 32.0;
	const float c3 = 2392.0 / 4096.0 * 32.0;
	vec3 y = pow(clamp(nits / 10000.0, 0.0, 1.0), vec3(m1));
	return pow((c1 + c2 * y) / (1.0 + c3 * y), vec3(m2));
}

void main()
{
	vec3 encoded = textureLod(sampler2D(u_Source, s_PointClamp), v_UV, 0.0).rgb;
	vec3 linear = SRGBToLinear(max(encoded, vec3(0.0)));
	// ITU-R BT.2087: Rec. 709 primaries to Rec. 2020 (column-major).
	const mat3 toRec2020 = mat3(
		0.6274040, 0.0690970, 0.0163916,
		0.3292820, 0.9195400, 0.0880132,
		0.0433136, 0.0113612, 0.8955950);
	vec3 nits = clamp(toRec2020 * linear * u_Encode.Params.x, vec3(0.0), vec3(u_Encode.Params.y));
	o_Color = vec4(EncodePQ(nits), 1.0);
}
