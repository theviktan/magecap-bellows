// The lighting every lit surface shares (PBR.frag, Terrain.frag): the sun with its soft shadows,
// point, spot and area lights, image-based or flat ambient light with SSAO, and decals. Positions are in the
// mesh passes' camera-relative space. Returns the lit color without emissive. 'useSSAO' also takes the
// sun's contact shadows: both come from the depth prepass, which transparent surfaces aren't in.

#ifndef LIGHTING_GLSL
#define LIGHTING_GLSL

#include "AreaLights.glsl"
#include "GIProbes.glsl"
#include "ReflectionProbes.glsl"
#include "Fog.glsl"

// What ShadeSurface's environment reflection added (before the fog), how much of the reflected light
// it let through, and the surface's final roughness: the opaque pass writes them so screen-space
// reflections can put what's on screen in its place.
vec3 g_EnvironmentSpecular = vec3(0.0);
vec3 g_SpecularWeight = vec3(0.0);
float g_ShadedRoughness = 1.0;

vec3 ShadeSurface(vec3 worldPosition, float viewDepth, vec3 albedo, vec3 N, vec3 geometricNormal, float metallic,
	float roughness, float occlusion, bool useSSAO, bool applyDecals)
{
	g_ShadedRoughness = roughness;
	vec2 screenUV = gl_FragCoord.xy * u_Frame.ViewportSize.zw;
	if (u_Frame.FeatureFlags.x > 0.5 && useSSAO)
	{
		float ssao = textureLod(sampler2D(u_SSAO, s_LinearClamp), screenUV, 0.0).r;
		occlusion *= mix(1.0, ssao, u_Frame.FeatureFlags.y);
	}

	vec3 V = normalize(u_Frame.CameraPosition.xyz - worldPosition);
	float NdotV = max(dot(N, V), 1e-4);
	vec3 dpdx = dFdx(worldPosition);
	vec3 dpdy = dFdy(worldPosition);
	if (applyDecals)
		albedo = ApplyDecals(albedo, worldPosition, geometricNormal, dpdx, dpdy);
	vec3 F0 = mix(vec3(0.04), albedo, metallic);

	vec3 color = vec3(0.0);

	// Directional light
	float sunIntensity = u_Frame.DirectionalLightDirection.w;
	if (sunIntensity > 0.0)
	{
		vec3 L = normalize(-u_Frame.DirectionalLightDirection.xyz);
		float shadow = ComputeDirectionalShadow(worldPosition, geometricNormal, viewDepth, gl_FragCoord.xy);
		if (u_Frame.CameraParams.w > 0.5 && useSSAO)
			shadow *= textureLod(sampler2D(u_ContactShadows, s_PointClamp), screenUV, 0.0).r;
		vec3 radiance = u_Frame.DirectionalLightColor.rgb * sunIntensity * shadow;
		color += EvaluateLight(N, V, L, radiance, albedo, metallic, roughness, F0);
	}

	// Point lights
	int pointCount = int(u_Frame.FeatureFlags.z);
	for (int i = 0; i < pointCount; i++)
	{
		vec3 toLight = u_PointLights[i].PositionRange.xyz - worldPosition;
		float distanceSquared = dot(toLight, toLight);
		float range = u_PointLights[i].PositionRange.w;
		if (distanceSquared > range * range)
			continue;
		vec3 L = toLight * inversesqrt(max(distanceSquared, 1e-8));
		vec3 radiance = u_PointLights[i].ColorIntensity.rgb * u_PointLights[i].ColorIntensity.a * DistanceAttenuation(distanceSquared, range);
		color += EvaluateLight(N, V, L, radiance, albedo, metallic, roughness, F0);
	}

	// Spot lights
	int spotCount = int(u_Frame.FeatureFlags.w);
	for (int i = 0; i < spotCount; i++)
	{
		vec3 toLight = u_SpotLights[i].PositionRange.xyz - worldPosition;
		float distanceSquared = dot(toLight, toLight);
		float range = u_SpotLights[i].PositionRange.w;
		if (distanceSquared > range * range)
			continue;
		vec3 L = toLight * inversesqrt(max(distanceSquared, 1e-8));
		float cosAngle = dot(-L, normalize(u_SpotLights[i].DirectionCosOuter.xyz));
		float cosOuter = u_SpotLights[i].DirectionCosOuter.w;
		float cosInner = u_SpotLights[i].Params.x;
		float cone = clamp((cosAngle - cosOuter) / max(cosInner - cosOuter, 1e-4), 0.0, 1.0);
		cone *= cone;
		if (cone <= 0.0)
			continue;
		vec3 radiance = u_SpotLights[i].ColorIntensity.rgb * u_SpotLights[i].ColorIntensity.a * DistanceAttenuation(distanceSquared, range) * cone;
		color += EvaluateLight(N, V, L, radiance, albedo, metallic, roughness, F0);
	}

	// Area lights
	float areaAngle = InterleavedGradientNoise(gl_FragCoord.xy) * 2.0 * PI;
	color += ShadeAreaLights(worldPosition, N, V, albedo, metallic, roughness, F0, vec2(cos(areaAngle), sin(areaAngle)));

	// Image-based lighting, and inside GI Volumes their baked bounced light in place of the sky's, and
	// inside Reflection Probes their baked view in place of the sky's reflection.
	vec3 probeIrradiance;
	float probes = SampleGIVolumes(worldPosition, N, probeIrradiance);
	vec3 R = reflect(-V, N);
	vec3 probeReflection;
	float reflectionProbes = SampleReflectionProbes(worldPosition, R, roughness, probeReflection);
	vec3 ambient;
	if (u_Frame.EnvironmentParams.w > 0.5)
	{
		float envIntensity = u_Frame.EnvironmentParams.x;
		float envRotation = u_Frame.EnvironmentParams.y;
		float maxMip = max(u_Frame.EnvironmentParams.z - 1.0, 0.0);

		vec3 F = FresnelSchlickRoughness(NdotV, F0, roughness);
		vec3 kD = (1.0 - F) * (1.0 - metallic);

		vec3 irradiance = texture(samplerCube(u_IrradianceMap, s_LinearClamp), RotateY(N, envRotation)).rgb * envIntensity;
		// Where the probes say less light gets in than the sky would give (indoors), the sky's reflection
		// dims as much, so a room doesn't mirror the bright sky it can't see.
		const vec3 luminance = vec3(0.2126, 0.7152, 0.0722);
		float skyReach = clamp(dot(probeIrradiance, luminance) / max(dot(irradiance, luminance), 1e-4), 0.0, 1.0);
		float reflectionScale = mix(1.0, skyReach, probes);
		vec3 diffuse = mix(irradiance, probeIrradiance, probes) * albedo;

		vec3 prefiltered = textureLod(samplerCube(u_PrefilteredMap, s_LinearClamp), RotateY(R, envRotation), roughness * maxMip).rgb;
		vec2 brdf = textureLod(sampler2D(u_BRDFLut, s_LinearClamp), vec2(NdotV, roughness), 0.0).rg;

		// Specular occlusion approximation (Lagarde 2014).
		float specularOcclusion = clamp(pow(NdotV + occlusion, exp2(-16.0 * roughness - 1.0)) - 1.0 + occlusion, 0.0, 1.0);
		// The sky's reflection, or inside a Reflection Probe what it saw (already as bright as it should be).
		vec3 skyWeight = (F * brdf.x + brdf.y) * specularOcclusion * envIntensity * reflectionScale;
		vec3 probeWeight = (F * brdf.x + brdf.y) * specularOcclusion;
		g_SpecularWeight = mix(skyWeight, probeWeight, reflectionProbes);
		g_EnvironmentSpecular = mix(prefiltered * skyWeight, probeReflection * probeWeight, reflectionProbes);
		ambient = kD * diffuse * occlusion + g_EnvironmentSpecular;
	}
	else
	{
		ambient = mix(u_Frame.AmbientColor.rgb, probeIrradiance, probes) * albedo * occlusion;
		// No environment to reflect, but a Reflection Probe's view does, and screen-space reflections
		// still show what's on screen.
		vec3 F = FresnelSchlickRoughness(NdotV, F0, roughness);
		vec2 brdf = textureLod(sampler2D(u_BRDFLut, s_LinearClamp), vec2(NdotV, roughness), 0.0).rg;
		g_SpecularWeight = (F * brdf.x + brdf.y) * occlusion;
		g_EnvironmentSpecular = probeReflection * g_SpecularWeight * reflectionProbes;
		ambient += g_EnvironmentSpecular;
	}
	color += ambient;
	return color;

}

// 'color' seen through the scene's fog, at 'relativePosition' (camera-relative).
vec3 ApplySceneFog(vec3 color, vec3 relativePosition)
{
	float fog = FogAmount(relativePosition, u_Frame.FogColor, u_Frame.FogParams, u_Frame.FogParams2);
	if (fog <= 0.0)
		return color;
	vec3 direction = normalize(relativePosition);
	vec3 inscatter = FogInscatter(direction, u_Frame.FogColor, u_Frame.FogParams2, u_Frame.DirectionalLightDirection, u_Frame.DirectionalLightColor);
	return mix(color, inscatter, fog);
}

// The opaque pass's reflection targets: the environment reflection the surface got and how much
// reflected light it lets through, both as the fog leaves them, and its roughness.
void ReflectionTargets(vec3 relativePosition, out vec4 environment, out vec4 weight)
{
	float keep = 1.0 - FogAmount(relativePosition, u_Frame.FogColor, u_Frame.FogParams, u_Frame.FogParams2);
	environment = vec4(g_EnvironmentSpecular * keep, g_ShadedRoughness);
	weight = vec4(g_SpecularWeight * keep, 1.0);
}

#endif
