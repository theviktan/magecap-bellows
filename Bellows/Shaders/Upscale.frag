#version 460
#extension GL_GOOGLE_include_directive : require
// Brings the scene up to the view's size when it's drawn smaller and TAA is off: a Catmull-Rom filter
// (five bilinear taps), which keeps edges sharper than plain bilinear filtering. Tone mapping's
// sharpening goes over it.

#include "PostProcess.glsl"

layout(set = 0, binding = 0, std140) uniform UpscaleBlock
{
	vec4 SourceSize;	// xy = the scene's size, zw = 1 / size
} u_Upscale;

layout(set = 0, binding = 1) uniform texture2D u_Source;

layout(location = 0) in vec2 v_UV;
layout(location = 0) out vec4 o_Color;

void main()
{
	vec2 position = v_UV * u_Upscale.SourceSize.xy;
	vec2 center = floor(position - 0.5) + 0.5;
	vec2 f = position - center;
	vec2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f));
	vec2 w1 = 1.0 + f * f * (-2.5 + 1.5 * f);
	vec2 w2 = f * (0.5 + f * (2.0 - 1.5 * f));
	vec2 w3 = f * f * (-0.5 + 0.5 * f);
	vec2 w12 = w1 + w2;
	vec2 texel = u_Upscale.SourceSize.zw;
	vec2 uv0 = (center - 1.0) * texel;
	vec2 uv3 = (center + 2.0) * texel;
	vec2 uv12 = (center + w2 / w12) * texel;

	vec3 sum = vec3(0.0);
	float weight = 0.0;
	const vec2 taps[5] = vec2[5](vec2(1, 0), vec2(0, 1), vec2(1, 1), vec2(2, 1), vec2(1, 2));
	for (int i = 0; i < 5; i++)
	{
		vec2 t = taps[i];
		vec2 tapUV = vec2(t.x == 0.0 ? uv0.x : t.x == 1.0 ? uv12.x : uv3.x, t.y == 0.0 ? uv0.y : t.y == 1.0 ? uv12.y : uv3.y);
		float w = (t.x == 0.0 ? w0.x : t.x == 1.0 ? w12.x : w3.x) * (t.y == 0.0 ? w0.y : t.y == 1.0 ? w12.y : w3.y);
		sum += textureLod(sampler2D(u_Source, s_LinearClamp), tapUV, 0.0).rgb * w;
		weight += w;
	}
	o_Color = vec4(max(sum / max(weight, 1e-4), vec3(0.0)), 1.0);
}
