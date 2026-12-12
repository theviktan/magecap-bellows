#version 460
#extension GL_GOOGLE_include_directive : require
// Contact shadows for the sun: a short march from each pixel toward the sun through the depth buffer,
// catching the small shadows the shadow map is too coarse for (where a foot meets the floor, under a
// cup, along a wall's foot). 1 is lit, 0 shadowed.

#include "PostProcess.glsl"

layout(set = 0, binding = 0, std140) uniform ContactShadowBlock
{
	mat4 Projection;
	mat4 InverseProjection;
	vec4 LightDirection;	// xyz = toward the sun in view space, w = length of the march (view units)
	vec4 Params;			// x = thickness (view units), y = steps, z = strength (0 to 1)
	vec4 TargetSize;		// xy = size, zw = 1 / size
} u_Contact;

layout(set = 0, binding = 1) uniform texture2D u_Depth;
layout(set = 0, binding = 2) uniform texture2D u_Normals;

layout(location = 0) in vec2 v_UV;
layout(location = 0) out float o_Lit;

void main()
{
	float depth = textureLod(sampler2D(u_Depth, s_PointClamp), v_UV, 0.0).r;
	if (depth >= 1.0)
	{
		o_Lit = 1.0;
		return;
	}

	vec3 P = ViewPositionFromDepth(v_UV, depth, u_Contact.InverseProjection);
	vec3 N = normalize(textureLod(sampler2D(u_Normals, s_PointClamp), v_UV, 0.0).xyz * 2.0 - 1.0);
	vec3 L = u_Contact.LightDirection.xyz;
	// Facing away from the sun: the shadow map and the lighting already darken it.
	if (dot(N, L) <= 0.0)
	{
		o_Lit = 1.0;
		return;
	}

	float rayLength = u_Contact.LightDirection.w;
	float thickness = u_Contact.Params.x;
	int steps = int(u_Contact.Params.y);
	float stepLength = rayLength / float(steps);
	// Off the surface a little (further away, as depth precision falls), and each pixel starting at
	// a different point along its first step so the steps don't show as bands.
	float distance = -P.z;
	vec3 start = P + N * (0.002 + distance * 0.0015);
	float jitter = InterleavedGradientNoise(gl_FragCoord.xy);

	float occlusion = 0.0;
	for (int i = 0; i < steps; i++)
	{
		float t = (float(i) + jitter) * stepLength;
		vec3 Q = start + L * t;
		if (Q.z >= -1e-3)
			break;		// Behind the camera
		vec4 clip = u_Contact.Projection * vec4(Q, 1.0);
		vec2 uv = NDCToUV(clip.xy / clip.w);
		if (any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0))))
			break;
		float sceneDepth = textureLod(sampler2D(u_Depth, s_PointClamp), uv, 0.0).r;
		if (sceneDepth >= 1.0)
			continue;
		float sceneZ = ViewPositionFromDepth(uv, sceneDepth, u_Contact.InverseProjection).z;
		// A surface in front of the ray's point, but not so far in front that the ray passes behind it.
		float inFront = sceneZ - Q.z;
		if (inFront > 0.0 && inFront < thickness)
		{
			// Softer toward the end of the march and the edges of the screen, so it doesn't cut off.
			vec2 edge = min(uv, 1.0 - uv) * 20.0;
			occlusion = (1.0 - float(i) / float(steps)) * clamp(min(edge.x, edge.y), 0.0, 1.0);
			break;
		}
	}
	o_Lit = 1.0 - occlusion * u_Contact.Params.z;
}
