#version 460
#extension GL_GOOGLE_include_directive : require
// HDR resolve: sharpening, exposure, bloom composite, tonemapping, vignette and display encoding (sRGB).
// With an HDR screen the highlights carry on above 1.0 (UI white) up to the peak (HDROutput.h).

#include "PostProcess.glsl"

layout(set = 0, binding = 0, std140) uniform TonemapBlock
{
	vec4 Params;	// x = exposure, y = bloom intensity, z = tonemapper (0 ACES, 1 AgX, 2 Reinhard, 3 none), w = vignette strength
	vec4 Params2;	// x = 1 if bloom is enabled, y = sharpening (0 to 1)
	vec4 Highlights;	// HDR only: x = knee, y = the scene brightness at the knee, z = slope there, w = peak (0 in SDR)
} u_Tonemap;

layout(set = 0, binding = 1) uniform texture2D u_HDR;
layout(set = 0, binding = 2) uniform texture2D u_Bloom;

layout(location = 0) in vec2 v_UV;
layout(location = 0) out vec4 o_Color;

// ACES filmic curve fit by Stephen Hill (BakingLab), including the sRGB->ACEScg conversions.
vec3 TonemapACES(vec3 color)
{
	const mat3 inputMatrix = mat3(
		0.59719, 0.07600, 0.02840,
		0.35458, 0.90834, 0.13383,
		0.04823, 0.01566, 0.83777);
	const mat3 outputMatrix = mat3(
		1.60475, -0.10208, -0.00327,
		-0.53108, 1.10813, -0.07276,
		-0.07367, -0.00605, 1.07602);
	color = inputMatrix * color;
	vec3 a = color * (color + 0.0245786) - 0.000090537;
	vec3 b = color * (0.983729 * color + 0.4329510) + 0.238081;
	color = outputMatrix * (a / b);
	return clamp(color, 0.0, 1.0);
}

// AgX base curve (Troy Sobotka) with the default "base" look, polynomial fit by Benjamin Wrensch.
vec3 AgXContrast(vec3 x)
{
	vec3 x2 = x * x;
	vec3 x4 = x2 * x2;
	return 15.5 * x4 * x2 - 40.14 * x4 * x + 31.96 * x4 - 6.868 * x2 * x + 0.4298 * x2 + 0.1191 * x - 0.00232;
}

vec3 TonemapAgX(vec3 color)
{
	const mat3 agxMatrix = mat3(
		0.842479062253094, 0.0423282422610123, 0.0423756549057051,
		0.0784335999999992, 0.878468636469772, 0.0784336,
		0.0792237451477643, 0.0791661274605434, 0.879142973793104);
	const mat3 agxInverse = mat3(
		1.19687900512017, -0.0528968517574562, -0.0529716355144438,
		-0.0980208811401368, 1.15190312990417, -0.0980434501171241,
		-0.0990297440797205, -0.0989611768448433, 1.15107367264116);
	const float minEv = -12.47393;
	const float maxEv = 4.026069;

	color = agxMatrix * max(color, vec3(1e-10));
	color = clamp(log2(color), minEv, maxEv);
	color = (color - minEv) / (maxEv - minEv);
	color = AgXContrast(color);
	color = agxInverse * color;
	// The AgX curve outputs display-encoded values; convert back to linear for uniform handling.
	return SRGBToLinear(clamp(color, 0.0, 1.0));
}

vec3 Tonemap(int tonemapper, vec3 hdr)
{
	if (tonemapper == 0)
		return TonemapACES(hdr);
	if (tonemapper == 1)
		return TonemapAgX(hdr);
	if (tonemapper == 2)
		return hdr / (1.0 + hdr);
	return clamp(hdr, 0.0, 1.0);
}

// HDR colors pressed into 0..1 by their brightest channel, so a very bright pixel doesn't swamp its
// neighbors when sharpening, and back.
vec3 Compress(vec3 color) { return color / (1.0 + max(max(color.r, color.g), color.b)); }
vec3 Expand(vec3 color) { return color / max(1.0 - max(max(color.r, color.g), color.b), 1e-4); }

// The pixel pushed away from the average of the four beside it (an unsharp mask), but never past the
// darkest and brightest of the nine around it, so edges get crisper without light or dark rims.
vec3 Sharpen(ivec2 pixel, float amount)
{
	ivec2 last = textureSize(sampler2D(u_HDR, s_PointClamp), 0) - 1;
	vec3 center = Compress(max(texelFetch(sampler2D(u_HDR, s_PointClamp), pixel, 0).rgb, vec3(0.0)));
	vec3 low = center, high = center, sides = vec3(0.0);
	for (int y = -1; y <= 1; y++)
	{
		for (int x = -1; x <= 1; x++)
		{
			if (x == 0 && y == 0)
				continue;
			vec3 c = Compress(max(texelFetch(sampler2D(u_HDR, s_PointClamp), clamp(pixel + ivec2(x, y), ivec2(0), last), 0).rgb, vec3(0.0)));
			low = min(low, c);
			high = max(high, c);
			if (x == 0 || y == 0)
				sides += c;
		}
	}
	vec3 sharpened = center + (center - sides * 0.25) * (amount * 2.0);
	return Expand(clamp(sharpened, low, high));
}

void main()
{
	vec3 hdr = u_Tonemap.Params2.y > 0.0 ? Sharpen(ivec2(gl_FragCoord.xy), u_Tonemap.Params2.y)
		: textureLod(sampler2D(u_HDR, s_PointClamp), v_UV, 0.0).rgb;
	if (u_Tonemap.Params2.x > 0.5)
	{
		vec3 bloom = textureLod(sampler2D(u_Bloom, s_LinearClamp), v_UV, 0.0).rgb;
		hdr = mix(hdr, bloom, clamp(u_Tonemap.Params.y, 0.0, 1.0));
	}
	hdr *= u_Tonemap.Params.x;

	int tonemapper = int(u_Tonemap.Params.z);
	vec3 color = Tonemap(tonemapper, hdr);

	// HDR: past the knee, the pixel is lifted as much as a gray of its brightness would be, from the
	// tonemapper's value toward the peak (HDR::ApplyHighlightCurve does the same for a gray).
	float peak = u_Tonemap.Highlights.w;
	if (peak > 0.0)
	{
		float brightness = dot(max(hdr, vec3(0.0)), vec3(0.2126, 0.7152, 0.0722));
		float kneeInput = u_Tonemap.Highlights.y;
		float knee = u_Tonemap.Highlights.x;
		if (brightness > kneeInput && peak > knee)
		{
			float gray = Tonemap(tonemapper, vec3(brightness)).g;
			float room = peak - knee;
			float lifted = knee + room * (1.0 - exp(-(brightness - kneeInput) * u_Tonemap.Highlights.z / room));
			color *= lifted / max(gray, 1e-6);
			float brightest = max(max(color.r, color.g), color.b);
			if (brightest > peak)
				color *= peak / brightest;
		}
	}

	// Subtle vignette
	vec2 centered = v_UV - 0.5;
	float vignette = 1.0 - dot(centered, centered) * u_Tonemap.Params.w;
	color *= clamp(vignette, 0.0, 1.0);

	vec3 encoded = LinearToSRGB(color);
	// Triangular dither removes banding in dark gradients.
	float noise = InterleavedGradientNoise(gl_FragCoord.xy) + InterleavedGradientNoise(gl_FragCoord.yx + 17.0) - 1.0;
	encoded += noise / 255.0;
	float top = peak > 0.0 ? LinearToSRGB(vec3(peak)).r : 1.0;
	o_Color = vec4(clamp(encoded, 0.0, top), 1.0);
}
