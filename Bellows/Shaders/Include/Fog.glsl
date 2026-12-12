// Distance and height fog (SceneRendererSettings::Fog*), worked out along the view ray in closed form:
// the fog is FogColor.a thick (per meter) up to height FogParams.y and thins by FogParams.z per meter
// above it. Positions are in the mesh passes' camera-relative space.

#ifndef BELLOWS_FOG_GLSL
#define BELLOWS_FOG_GLSL

// How much fog lies along 'rayLength' meters from the camera in 'direction' (one long): optical depth,
// or a very large number for an endless ray that never leaves thick fog.
float FogOpticalDepth(vec3 direction, float rayLength, vec4 fogColor, vec4 fogParams)
{
	float density = fogColor.a;
	float start = fogParams.x;
	if (density <= 0.0 || rayLength <= start)
		return 0.0;
	float base = fogParams.y;
	float falloff = fogParams.z;
	float v = direction.y;
	// The fog begins 'start' meters out.
	float h0 = fogParams.w + v * start;
	float span = rayLength - start;
	if (falloff <= 0.0)
		return density * span;

	// Thick up to 'base', thinning above: split the ray where it crosses 'base'.
	float below = 0.0;
	float aboveFrom = 0.0;
	float aboveTo = span;
	if (abs(v) < 1e-5)
	{
		if (h0 <= base)
			return density * span;
		if (isinf(span))
			return 1e9;	// Level forever through thin fog still adds up
		return density * span * exp(-falloff * (h0 - base));
	}
	float crossing = (base - h0) / v;	// Where the ray is at 'base'
	if (v > 0.0)
	{
		// Rising: below 'base' until it crosses, thinning after.
		below = clamp(crossing, 0.0, span);
		aboveFrom = below;
	}
	else
	{
		// Falling: thinning until it crosses, thick after (forever, for an endless ray).
		float until = clamp(crossing, 0.0, span);
		below = span - until;
		aboveTo = until;
		if (isinf(below))
			return 1e9;
	}
	float od = density * below;
	if (aboveTo > aboveFrom)
	{
		float a = exp(-falloff * max(h0 + v * aboveFrom - base, 0.0));
		float b = isinf(aboveTo) ? 0.0 : exp(-falloff * max(h0 + v * aboveTo - base, 0.0));
		od += density * (a - b) / (falloff * v);
	}
	return od;
}

// How much of what's at 'relativePosition' the fog hides (0 none to FogParams2.y).
float FogAmount(vec3 relativePosition, vec4 fogColor, vec4 fogParams, vec4 fogParams2)
{
	float dist = length(relativePosition);
	if (fogColor.a <= 0.0 || dist <= 1e-4)
		return 0.0;
	float od = FogOpticalDepth(relativePosition / dist, dist, fogColor, fogParams);
	return min(1.0 - exp(-od), fogParams2.y);
}

// The fog's color looking along 'direction': its own color, brighter toward the sun by the sun scatter.
vec3 FogInscatter(vec3 direction, vec4 fogColor, vec4 fogParams2, vec4 sunDirection, vec4 sunColor)
{
	vec3 color = fogColor.rgb;
	if (fogParams2.x > 0.0 && sunDirection.w > 0.0)
	{
		float toward = max(dot(direction, -sunDirection.xyz), 0.0);
		color += sunColor.rgb * sunDirection.w * fogParams2.x * pow(toward, 8.0);
	}
	return color;
}

#endif
