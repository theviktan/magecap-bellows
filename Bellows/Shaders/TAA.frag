#version 460
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_samplerless_texture_functions : require
// Temporal anti-aliasing: this frame, shifted by a fraction of a pixel, blended with the history (the
// frames before it, moved by the motion vectors to where things are now). The history is kept to the
// colors around the pixel this frame, so what's moved or was hidden doesn't leave a ghost.

#include "PostProcess.glsl"

layout(set = 0, binding = 0, std140) uniform TemporalBlock
{
	mat4 InverseViewProjection;		// This frame's, unshifted, camera-relative
	mat4 PreviousViewProjection;	// Last frame's (unshifted), taking this frame's camera-relative positions
	vec4 TargetSize;				// xy = size, zw = 1 / size
	vec4 Params;					// x = 1 when there's a history, y = how much of this frame goes in (0 to 1)
} u_Temporal;

layout(set = 0, binding = 1) uniform texture2D u_Current;
layout(set = 0, binding = 2) uniform texture2D u_History;
layout(set = 0, binding = 3) uniform texture2D u_Motion;
layout(set = 0, binding = 4) uniform texture2D u_Depth;

layout(location = 0) in vec2 v_UV;
layout(location = 0) out vec4 o_Color;

// HDR colors pressed into 0..1 by their brightest channel, so one very bright pixel doesn't outweigh
// the rest when blending, and back.
vec3 Compress(vec3 color) { return color / (1.0 + max(max(color.r, color.g), color.b)); }
vec3 Expand(vec3 color) { return color / max(1.0 - max(max(color.r, color.g), color.b), 1e-4); }

vec3 ToYCoCg(vec3 c) { return vec3(0.25 * c.r + 0.5 * c.g + 0.25 * c.b, 0.5 * c.r - 0.5 * c.b, -0.25 * c.r + 0.5 * c.g - 0.25 * c.b); }
vec3 FromYCoCg(vec3 c) { return vec3(c.x + c.y - c.z, c.x + c.z, c.x - c.y - c.z); }

// The history at 'uv' with a Catmull-Rom filter (five bilinear taps), which keeps it sharp as it's
// moved by fractions of a pixel frame after frame.
vec3 SampleHistory(vec2 uv)
{
	vec2 position = uv * u_Temporal.TargetSize.xy;
	vec2 center = floor(position - 0.5) + 0.5;
	vec2 f = position - center;
	vec2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f));
	vec2 w1 = 1.0 + f * f * (-2.5 + 1.5 * f);
	vec2 w2 = f * (0.5 + f * (2.0 - 1.5 * f));
	vec2 w3 = f * f * (-0.5 + 0.5 * f);
	vec2 w12 = w1 + w2;
	vec2 texel = u_Temporal.TargetSize.zw;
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
		sum += textureLod(sampler2D(u_History, s_LinearClamp), tapUV, 0.0).rgb * w;
		weight += w;
	}
	return max(sum / max(weight, 1e-4), vec3(0.0));
}

void main()
{
	ivec2 pixel = ivec2(gl_FragCoord.xy);
	ivec2 size = ivec2(u_Temporal.TargetSize.xy);

	// This frame's color, as shifted: the shifts are what add up to smooth edges over the frames.
	vec3 current = Compress(max(texelFetch(u_Current, pixel, 0).rgb, vec3(0.0)));

	// The colors around the pixel this frame (their mean and spread), and the nearest surface among
	// them, whose motion the pixel takes: an edge moves with what's in front of it.
	vec3 mean = vec3(0.0);
	vec3 meanSquared = vec3(0.0);
	float nearestDepth = 2.0;
	ivec2 nearest = pixel;
	for (int y = -1; y <= 1; y++)
	{
		for (int x = -1; x <= 1; x++)
		{
			ivec2 p = clamp(pixel + ivec2(x, y), ivec2(0), size - 1);
			vec3 c = ToYCoCg(Compress(max(texelFetch(u_Current, p, 0).rgb, vec3(0.0))));
			mean += c;
			meanSquared += c * c;
			float depth = texelFetch(u_Depth, p, 0).r;
			if (depth < nearestDepth)
			{
				nearestDepth = depth;
				nearest = p;
			}
		}
	}
	mean /= 9.0;
	vec3 sigma = sqrt(max(meanSquared / 9.0 - mean * mean, vec3(0.0)));

	if (u_Temporal.Params.x < 0.5)
	{
		o_Color = vec4(Expand(current), 1.0);
		return;
	}

	// Where this pixel was last frame: the prepass's motion vector, or for the sky (and anything not in
	// the prepass) where the camera's own movement puts it.
	vec2 motion = texelFetch(u_Motion, nearest, 0).xy;
	if (motion.x > 50.0)
	{
		vec2 nearestUV = (vec2(nearest) + 0.5) * u_Temporal.TargetSize.zw;
		vec4 relative = u_Temporal.InverseViewProjection * vec4(UVToNDC(nearestUV), nearestDepth, 1.0);
		vec4 previousClip = u_Temporal.PreviousViewProjection * vec4(relative.xyz / relative.w, 1.0);
		motion = previousClip.w > 1e-6 ? nearestUV - NDCToUV(previousClip.xy / previousClip.w) : vec2(0.0);
	}
	vec2 previousUV = v_UV - motion;
	if (any(lessThan(previousUV, vec2(0.0))) || any(greaterThan(previousUV, vec2(1.0))))
	{
		o_Color = vec4(Expand(current), 1.0);
		return;
	}

	// The history, pulled inside the box of this frame's nearby colors toward their mean.
	vec3 history = ToYCoCg(Compress(SampleHistory(previousUV)));
	vec3 boxMin = mean - 1.25 * sigma;
	vec3 boxMax = mean + 1.25 * sigma;
	vec3 center = 0.5 * (boxMax + boxMin);
	vec3 extent = 0.5 * (boxMax - boxMin) + 1e-5;
	vec3 offset = history - center;
	vec3 units = abs(offset / extent);
	float outside = max(units.x, max(units.y, units.z));
	if (outside > 1.0)
		history = center + offset / outside;
	history = FromYCoCg(history);

	// Blend, each weighed down by its brightness so a flickering highlight settles.
	float alpha = u_Temporal.Params.y;
	float newWeight = alpha / (1.0 + current.r * 0.25 + current.g * 0.5 + current.b * 0.25);
	float oldWeight = (1.0 - alpha) / (1.0 + history.r * 0.25 + history.g * 0.5 + history.b * 0.25);
	vec3 result = (current * newWeight + history * oldWeight) / (newWeight + oldWeight);
	o_Color = vec4(Expand(clamp(result, vec3(0.0), vec3(0.999))), 1.0);
}
