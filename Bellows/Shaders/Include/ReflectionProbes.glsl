// The reflections Reflection Probes give a surface, in place of the sky's. Needs SceneBindings.glsl.

#ifndef REFLECTION_PROBES_GLSL
#define REFLECTION_PROBES_GLSL

// How much of the reflection at 'position' (camera-relative) the probes give, from 0 outside every probe
// to 1 inside one, and that reflection in 'reflection': what's seen along 'R' (unit), blurred for
// 'roughness' as the sky's prefiltered map is.
float SampleReflectionProbes(vec3 position, vec3 R, float roughness, out vec3 reflection)
{
	reflection = vec3(0.0);
	float covered = 0.0;
	for (uint p = 0u; p < min(u_ReflectionProbeCount.x, uint(MAX_REFLECTION_PROBES)); p++)
	{
		ReflectionProbe probe = u_ReflectionProbes[p];
		vec3 local = (probe.BoxFromWorld * vec4(position, 1.0)).xyz;

		// Everything in the box gets all of it; outside, it fades out over the fade distance.
		vec3 outside = max(abs(local) - 0.5, vec3(0.0)) * probe.Extent.xyz;
		float distance = length(outside);
		float weight = distance <= 0.0 ? 1.0 : (probe.Params.y > 0.0 ? clamp(1.0 - distance / probe.Params.y, 0.0, 1.0) : 0.0);
		if (weight <= 0.0)
			continue;

		// Box projection: where the reflected ray leaves the box, seen from where the probe looked, so a
		// room's reflections line up with its walls wherever the surface is (Lagarde and Zanuttini 2012).
		vec3 direction = R;
		if (probe.Params.z > 0.5 && distance <= 0.0)
		{
			vec3 localR = mat3(probe.BoxFromWorld) * R;
			vec3 toFar = (sign(localR) * 0.5 - local) / localR;
			vec3 safe = mix(toFar, vec3(1e30), lessThan(abs(localR), vec3(1e-6)));
			float leave = min(min(safe.x, safe.y), safe.z);
			direction = position + R * leave - probe.Position.xyz;
		}

		vec3 seen = textureLod(samplerCubeArray(u_ReflectionProbeCubes, s_LinearClamp), vec4(direction, probe.Position.w),
			roughness * probe.Extent.w).rgb * probe.Params.x;

		// Later probes (smaller ones) are laid over earlier ones, kept premultiplied by how much they cover.
		reflection = reflection * (1.0 - weight) + seen * weight;
		covered = covered + (1.0 - covered) * weight;
	}
	// As the reflection where covered, for the caller to blend with the sky's by 'covered'.
	if (covered > 0.0)
		reflection /= covered;
	return covered;
}

#endif
