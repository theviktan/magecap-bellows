#version 460
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_samplerless_texture_functions : require
// Screen-space reflections: from each smooth surface, a ray along its reflection through the depth
// buffer; where it meets a surface, that surface's color (as drawn this frame) is what it reflects.
// Writes the reflected color and how sure the hit is (0 to 1); SSRComposite.frag puts it in place of
// the environment's reflection.

#include "PostProcess.glsl"

layout(set = 0, binding = 0, std140) uniform ReflectionBlock
{
	mat4 Projection;
	mat4 InverseProjection;
	vec4 TargetSize;		// xy = size, zw = 1 / size
	vec4 Params;			// x = roughest surface that reflects, y = longest ray (view units), z = thickness, w = steps
	vec4 Params2;			// x = this frame's start offset (0 to 1, for TAA), y = strength
} u_Reflection;

layout(set = 0, binding = 1) uniform texture2D u_Color;
layout(set = 0, binding = 2) uniform texture2D u_Depth;
layout(set = 0, binding = 3) uniform texture2D u_Normals;
layout(set = 0, binding = 4) uniform texture2D u_Environment;	// a = roughness

layout(location = 0) in vec2 v_UV;
layout(location = 0) out vec4 o_Reflection;

vec3 ViewNormal(ivec2 pixel)
{
	return normalize(texelFetch(u_Normals, pixel, 0).xyz * 2.0 - 1.0);
}

float SceneZ(vec2 uv)
{
	float depth = textureLod(sampler2D(u_Depth, s_PointClamp), uv, 0.0).r;
	return ViewPositionFromDepth(uv, depth, u_Reflection.InverseProjection).z;
}

// How wide (in view units) the surface at 'uv' is on screen going 'direction' (pixels) from it, up to
// 32 pixels: how far a ray behind it can be taken to be inside the thing it belongs to.
float WidthBehind(vec2 uv, vec2 direction, float sceneZ)
{
	vec2 pixel = uv * u_Reflection.TargetSize.xy;
	float lastZ = sceneZ;
	float width = 0.0;
	for (int k = 1; k <= 8; k++)
	{
		vec2 next = pixel + direction * (4.0 * float(k));
		if (any(lessThan(next, vec2(0.0))) || any(greaterThan(next, u_Reflection.TargetSize.xy)))
			break;
		float z = SceneZ(next * u_Reflection.TargetSize.zw);
		if (abs(z - lastZ) > 0.1 + -lastZ * 0.05)	// Off its edge
			break;
		width = 4.0 * float(k);
		lastZ = z;
	}
	// One pixel's size at that depth (at any depth with an orthographic camera).
	float perspective = u_Reflection.Projection[3][3] == 0.0 ? -sceneZ : 1.0;
	return width * perspective * 2.0 / (u_Reflection.Projection[1][1] * u_Reflection.TargetSize.y);
}

void main()
{
	o_Reflection = vec4(0.0);
	ivec2 pixel = ivec2(gl_FragCoord.xy);
	float depth = texelFetch(u_Depth, pixel, 0).r;
	float roughness = texelFetch(u_Environment, pixel, 0).a;
	float maxRoughness = u_Reflection.Params.x;
	if (depth >= 1.0 || roughness > maxRoughness)
		return;

	vec3 P = ViewPositionFromDepth(v_UV, depth, u_Reflection.InverseProjection);
	vec3 N = ViewNormal(pixel);
	vec3 V = normalize(-P);
	vec3 R = reflect(-V, N);
	if (dot(R, N) <= 0.0)
		return;

	// Off the surface a little, as depth precision falls with distance.
	vec3 origin = P + N * (0.01 + -P.z * 0.002);
	float rayLength = u_Reflection.Params.y;
	// Toward the camera, stop short of the near plane (where depth is 0).
	if (R.z > 0.0)
	{
		float nearZ = -u_Reflection.Projection[3][2] / u_Reflection.Projection[2][2];
		rayLength = min(rayLength, (nearZ * 1.01 - origin.z) / R.z);
	}
	if (rayLength <= 0.0)
		return;

	// March in even steps across the screen (perspective-correct), not in even meters: a long ray
	// would otherwise spend its steps far away and step over things near the surface. The ray is cut
	// where it leaves the screen first.
	vec3 end = origin + R * rayLength;
	vec4 H0 = u_Reflection.Projection * vec4(origin, 1.0);
	vec4 H1 = u_Reflection.Projection * vec4(end, 1.0);
	float k0 = 1.0 / H0.w, k1 = 1.0 / H1.w;
	vec3 Q0 = origin * k0, Q1 = end * k1;
	vec2 P0 = NDCToUV(H0.xy * k0) * u_Reflection.TargetSize.xy;
	vec2 P1 = NDCToUV(H1.xy * k1) * u_Reflection.TargetSize.xy;
	vec2 delta = P1 - P0;
	float keep = 1.0;
	for (int axis = 0; axis < 2; axis++)
	{
		if (delta[axis] > 1e-4)
			keep = min(keep, (u_Reflection.TargetSize[axis] - 0.5 - P0[axis]) / delta[axis]);
		else if (delta[axis] < -1e-4)
			keep = min(keep, (0.5 - P0[axis]) / delta[axis]);
	}
	keep = clamp(keep, 0.0, 1.0);
	P1 = mix(P0, P1, keep);
	Q1 = mix(Q0, Q1, keep);
	k1 = mix(k0, k1, keep);
	if (distance(P0, P1) < 1.0)
		return;

	// Each pixel starts at a different point along the first step so the steps don't band.
	int steps = int(u_Reflection.Params.w);
	float thickness = u_Reflection.Params.z;
	float jitter = fract(InterleavedGradientNoise(gl_FragCoord.xy) + u_Reflection.Params2.x);
	float onePixel = 1.0 / distance(P0, P1);	// Of the ray, in the steps' 0 to 1
	float previous = 0.0;
	float hitS = -1.0;
	float hitFade = 1.0;
	for (int i = 1; i <= steps && hitS < 0.0; i++)
	{
		float s = (float(i) - 1.0 + jitter) / float(steps);
		float behind = SceneZ(mix(P0, P1, s) * u_Reflection.TargetSize.zw) - mix(Q0.z, Q1.z, s) / mix(k0, k1, s);
		// > 0: the ray is behind what the camera sees there, by no more than things are taken to be thick.
		if (behind > 0.0 && behind < thickness)
		{
			// Narrow it down between the last step in front and this one.
			float low = previous, high = s;
			for (int j = 0; j < 6; j++)
			{
				float mid = 0.5 * (low + high);
				if (SceneZ(mix(P0, P1, mid) * u_Reflection.TargetSize.zw) - mix(Q0.z, Q1.z, mid) / mix(k0, k1, mid) > 0.0)
					high = mid;
				else
					low = mid;
			}
			// A real crossing ends just behind the surface: no more than the surface and the ray move in
			// depth across a pixel. Ending further behind, the ray went behind the surface: inside the
			// thing, if the thing is that wide on screen; past a thin thing (a rail, a post) without
			// touching it, if not, and then it carries on.
			vec2 uv = mix(P0, P1, high) * u_Reflection.TargetSize.zw;
			vec2 nextUV = mix(P0, P1, min(high + onePixel, 1.0)) * u_Reflection.TargetSize.zw;
			float rayZ = mix(Q0.z, Q1.z, high) / mix(k0, k1, high);
			float nextRayZ = mix(Q0.z, Q1.z, min(high + onePixel, 1.0)) / mix(k0, k1, min(high + onePixel, 1.0));
			float sceneZ = SceneZ(uv);
			float slack = 1.5 * (abs(SceneZ(nextUV) - sceneZ) + abs(nextRayZ - rayZ)) + 0.01 + -rayZ * 0.002;
			ivec2 pixel = clamp(ivec2(uv * u_Reflection.TargetSize.xy), ivec2(0), ivec2(u_Reflection.TargetSize.xy) - 1);
			// A surface seen from behind (its back to the ray) isn't what a mirror would show either.
			float allowed = slack;
			if (sceneZ - rayZ >= slack)
				allowed += WidthBehind(uv, normalize(P1 - P0), sceneZ);
			// Fading out past what's allowed, not cutting off, so the reflection's edges don't come out jagged.
			float fade = 1.0 - smoothstep(allowed, 2.0 * allowed, sceneZ - rayZ);
			if (fade > 0.0 && texelFetch(u_Depth, pixel, 0).r < 1.0 && dot(ViewNormal(pixel), R) <= 0.2)
			{
				hitS = high;
				hitFade = fade;
			}
		}
		previous = s;
	}
	if (hitS < 0.0)
		return;

	vec3 hit = mix(Q0, Q1, hitS) / mix(k0, k1, hitS);
	float hitT = distance(hit, origin);
	vec2 hitUV = mix(P0, P1, hitS) * u_Reflection.TargetSize.zw;

	// Surer near the middle of the screen, along the start of the ray, and on smoother surfaces.
	vec2 edge = clamp(min(hitUV, 1.0 - hitUV) * 10.0, 0.0, 1.0);
	float confidence = edge.x * edge.y * hitFade;
	confidence *= 1.0 - smoothstep(0.6, 1.0, hitT / max(u_Reflection.Params.y, 1e-4));
	confidence *= 1.0 - smoothstep(maxRoughness * 0.6, maxRoughness, roughness);
	vec3 color = textureLod(sampler2D(u_Color, s_LinearClamp), hitUV, 0.0).rgb;
	o_Reflection = vec4(max(color, vec3(0.0)), confidence * u_Reflection.Params2.y);
}
