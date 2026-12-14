// The diffuse light GI Volumes' baked probes give a surface (LightProbes.h; SH::Irradiance does the same
// math for one probe). Needs SceneBindings.glsl.

#ifndef GI_PROBES_GLSL
#define GI_PROBES_GLSL

// How much of the light at 'position' (camera-relative) the volumes give, from 0 outside every volume to 1
// well inside one, and that light in 'irradiance' (divided by pi, as an irradiance map's).
float SampleGIVolumes(vec3 position, vec3 N, out vec3 irradiance)
{
	irradiance = vec3(0.0);
	float covered = 0.0;
	for (uint v = 0u; v < min(u_GIVolumeCount.x, uint(MAX_GI_VOLUMES)); v++)
	{
		GIVolume volume = u_GIVolumes[v];
		vec3 last = volume.Counts.xyz - 1.0;

		// Everything in the box gets all of it; outside, it fades out over the fade distance, so floors
		// and walls at the box's faces are lit by the probes as fully as the middle.
		vec3 raw = (volume.GridFromWorld * vec4(position, 1.0)).xyz;
		vec3 outside = max(max(-raw, raw - last), vec3(0.0)) * volume.Spacing.xyz;
		float distance = length(outside);
		float weight = distance <= 0.0 ? 1.0 : (volume.Params.y > 0.0 ? clamp(1.0 - distance / volume.Params.y, 0.0, 1.0) : 0.0);
		if (weight <= 0.0)
			continue;

		// Moved out along the normal, so a surface takes its light from the probes on its own side.
		vec3 grid = clamp((volume.GridFromWorld * vec4(position + N * volume.Spacing.w, 1.0)).xyz, vec3(0.0), last);
		vec3 base = min(floor(grid), last - 1.0);
		vec3 f = grid - base;
		// The normal along the box's axes (the grid's are the box's, scaled by 1 / spacing).
		vec3 boxNormal = normalize(mat3(volume.GridFromWorld) * N * volume.Spacing.xyz);

		// The eight probes around, each by how near it is, left out when it's inside a wall, and less
		// when it's behind the surface (where its light can't reach); with none left, just by nearness.
		vec3 c0 = vec3(0.0), red = vec3(0.0), green = vec3(0.0), blue = vec3(0.0);
		vec3 plainC0 = vec3(0.0), plainRed = vec3(0.0), plainGreen = vec3(0.0), plainBlue = vec3(0.0);
		float total = 0.0;
		for (int i = 0; i < 8; i++)
		{
			vec3 corner = vec3(float(i & 1), float((i >> 1) & 1), float((i >> 2) & 1));
			ivec3 texel = ivec3(base + corner) + ivec3(0, 0, int(volume.Counts.w));
			vec4 probe0 = texelFetch(sampler3D(u_GIProbes0, s_PointClamp), texel, 0);
			vec3 probeRed = texelFetch(sampler3D(u_GIProbesR, s_PointClamp), texel, 0).xyz;
			vec3 probeGreen = texelFetch(sampler3D(u_GIProbesG, s_PointClamp), texel, 0).xyz;
			vec3 probeBlue = texelFetch(sampler3D(u_GIProbesB, s_PointClamp), texel, 0).xyz;

			vec3 nearness = mix(1.0 - f, f, corner);
			float trilinear = nearness.x * nearness.y * nearness.z;
			plainC0 += probe0.rgb * trilinear;
			plainRed += probeRed * trilinear;
			plainGreen += probeGreen * trilinear;
			plainBlue += probeBlue * trilinear;

			vec3 toProbe = (base + corner - grid) * volume.Spacing.xyz;
			float facing = length(toProbe) > 1e-4 ? dot(normalize(toProbe), boxNormal) * 0.5 + 0.5 : 1.0;
			float w = trilinear * probe0.a * (facing * facing + 0.05);
			c0 += probe0.rgb * w;
			red += probeRed * w;
			green += probeGreen * w;
			blue += probeBlue * w;
			total += w;
		}
		if (total > 1e-5)
		{
			c0 /= total;
			red /= total;
			green /= total;
			blue /= total;
		}
		else
		{
			c0 = plainC0;
			red = plainRed;
			green = plainGreen;
			blue = plainBlue;
		}

		// L1 harmonics through the cosine lobe, divided by pi: band 0 by 1, band 1 by 2/3.
		const float y0 = 0.282095;
		const float band1 = 0.488603 * 2.0 / 3.0;
		vec3 light = max(c0 * y0 + vec3(dot(red, N), dot(green, N), dot(blue, N)) * band1, vec3(0.0)) * volume.Params.x;

		// Later volumes (smaller ones) are laid over earlier ones, kept premultiplied by how much they cover.
		irradiance = irradiance * (1.0 - weight) + light * weight;
		covered = covered + (1.0 - covered) * weight;
	}
	// As the light where covered, for the caller to blend with the sky's by 'covered'.
	if (covered > 0.0)
		irradiance /= covered;
	return covered;
}

#endif
