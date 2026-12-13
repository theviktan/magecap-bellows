// Area lights: rectangles, disks, spheres and tubes, shaded as polygons with linearly transformed
// cosines (Heitz, Dupuy, Hill and Neubelt 2016), and their soft shadows. The same math as
// Renderer/AreaLights.cpp, which the unit tests check against brute-force sums; keep the two alike.

#ifndef BELLOWS_AREA_LIGHTS_GLSL
#define BELLOWS_AREA_LIGHTS_GLSL

#include "SceneBindings.glsl"
#include "PBR.glsl"

#define AREA_LIGHT_TABLE_SIZE 64.0
#define AREA_LIGHT_MAX_POINTS 16
#define AREA_LIGHT_DISK_POINTS 16
#define AREA_LIGHT_MIN_ROUGHNESS 0.032

// Where a value from 0 to 1 lands among the tables' texels (their centers at (i + 0.5) / 64).
float AreaTableCoordinate(float value)
{
	return (clamp(value, 0.0, 1.0) * (AREA_LIGHT_TABLE_SIZE - 1.0) + 0.5) / AREA_LIGHT_TABLE_SIZE;
}

// The matrix table, filtered by hand: 32-bit float textures can't be filtered on every GPU.
vec4 AreaLightMatrix(vec2 uv)
{
	vec2 texel = uv * AREA_LIGHT_TABLE_SIZE - 0.5;
	vec2 base = floor(texel);
	vec2 fraction = texel - base;
	ivec2 a = clamp(ivec2(base), ivec2(0), ivec2(int(AREA_LIGHT_TABLE_SIZE) - 1));
	ivec2 b = clamp(ivec2(base) + 1, ivec2(0), ivec2(int(AREA_LIGHT_TABLE_SIZE) - 1));
	vec4 m00 = texelFetch(sampler2D(u_LTCMatrix, s_PointClamp), a, 0);
	vec4 m10 = texelFetch(sampler2D(u_LTCMatrix, s_PointClamp), ivec2(b.x, a.y), 0);
	vec4 m01 = texelFetch(sampler2D(u_LTCMatrix, s_PointClamp), ivec2(a.x, b.y), 0);
	vec4 m11 = texelFetch(sampler2D(u_LTCMatrix, s_PointClamp), b, 0);
	return mix(mix(m00, m10, fraction.x), mix(m01, m11, fraction.x), fraction.y);
}

// The cosine-weighted share of the hemisphere above +Z a polygon covers ('points' relative to the shaded
// point), its part below the horizon left out by a sphere cap with the same vector form factor.
float AreaPolygonFormFactor(vec3 points[AREA_LIGHT_MAX_POINTS], int count)
{
	vec3 vector = vec3(0.0), toward = vec3(0.0);
	vec3 a = normalize(points[0]);
	vec3 first = a;
	for (int i = 0; i < count; i++)
	{
		vec3 b = i + 1 < count ? normalize(points[i + 1]) : first;
		float cosine = clamp(dot(a, b), -1.0, 1.0);
		float sine = sqrt(max(1.0 - cosine * cosine, 1e-12));
		vector += cross(a, b) * (acos(cosine) / sine);
		toward += a;
		a = b;
	}
	vector /= 2.0 * PI;
	if (dot(vector, toward) < 0.0)
		vector = -vector;
	float vectorLength = length(vector);
	if (vectorLength <= 1e-8)
		return 0.0;
	vec2 capUV = vec2(AreaTableCoordinate(vector.z / vectorLength * 0.5 + 0.5), AreaTableCoordinate(vectorLength));
	return vectorLength * textureLod(sampler2D(u_LTCAmplitude, s_LinearClamp), capUV, 0.0).b;
}

void AreaFrame(vec3 normal, vec3 toward, out vec3 tangent, out vec3 bitangent)
{
	tangent = toward - normal * dot(normal, toward);
	if (dot(tangent, tangent) < 1e-10)
	{
		vec3 other = abs(normal.z) < 0.9 ? vec3(0.0, 0.0, 1.0) : vec3(1.0, 0.0, 0.0);
		tangent = other - normal * dot(normal, other);
	}
	tangent = normalize(tangent);
	bitangent = cross(normal, tangent);
}

// The polygon light 'index' shows 'position': its corners relative to it. Returns how many.
int AreaLightPolygon(int index, vec3 position, out vec3 corners[AREA_LIGHT_MAX_POINTS])
{
	vec3 center = u_AreaLights[index].PositionRange.xyz;
	vec3 right = u_AreaLights[index].RightShape.xyz;
	vec3 up = u_AreaLights[index].UpTwoSided.xyz;
	int shape = int(u_AreaLights[index].RightShape.w + 0.5);
	vec4 size = u_AreaLights[index].Size;
	vec3 offset = position - center;
	vec3 base = center - position;
	if (shape <= 1)
	{
		if (u_AreaLights[index].UpTwoSided.w < 0.5 && dot(offset, cross(up, right)) <= 0.0)
			return 0;
		if (shape == 0)
		{
			vec3 x = right * (0.5 * size.x), y = up * (0.5 * size.y);
			corners[0] = base - x - y;
			corners[1] = base + x - y;
			corners[2] = base + x + y;
			corners[3] = base - x + y;
			return 4;
		}
		for (int i = 0; i < AREA_LIGHT_DISK_POINTS; i++)
		{
			float angle = 2.0 * PI * float(i) / float(AREA_LIGHT_DISK_POINTS);
			corners[i] = base + (right * cos(angle) + up * sin(angle)) * size.z;
		}
		return AREA_LIGHT_DISK_POINTS;
	}
	if (shape == 2)
	{
		// The disk through the center, facing the point, that covers the same cone as the sphere.
		float distanceToCenter = length(offset);
		vec3 toward = distanceToCenter > 1e-6 ? offset / distanceToCenter : up;
		float clamped = max(distanceToCenter, size.z * 1.02);
		float radius = size.z * clamped / sqrt(clamped * clamped - size.z * size.z);
		vec3 x, y;
		AreaFrame(toward, right, x, y);
		for (int i = 0; i < AREA_LIGHT_DISK_POINTS; i++)
		{
			float angle = 2.0 * PI * float(i) / float(AREA_LIGHT_DISK_POINTS);
			corners[i] = base + (x * cos(angle) + y * sin(angle)) * radius;
		}
		return AREA_LIGHT_DISK_POINTS;
	}
	// A tube: the capsule's outline from the point, a stadium in the plane through its axis facing it.
	vec3 across = offset - right * dot(offset, right);
	vec3 toward, side;
	if (dot(across, across) > 1e-12)
	{
		toward = normalize(across);
		side = cross(toward, right);
	}
	else
		AreaFrame(right, up, toward, side);
	vec3 end = right * (0.5 * size.w);
	const int capPoints = AREA_LIGHT_MAX_POINTS / 2 - 2;
	int count = 0;
	for (int cap = 0; cap < 2; cap++)
	{
		vec3 capCenter = cap == 0 ? base + end : base - end;
		for (int i = 0; i < capPoints; i++)
		{
			float angle = PI * (float(i) / float(capPoints - 1) - 0.5 + float(cap));
			corners[count++] = capCenter + (right * cos(angle) + side * sin(angle)) * size.z;
		}
	}
	return count;
}

// The radius of a disk with the light's area: how wide its shadows' soft edges grow.
float AreaLightSize(int index)
{
	vec4 size = u_AreaLights[index].Size;
	int shape = int(u_AreaLights[index].RightShape.w + 0.5);
	float area = shape == 0 ? size.x * size.y : shape == 3 ? 2.0 * size.z * size.w + PI * size.z * size.z : PI * size.z * size.z;
	return sqrt(area / PI);
}

// Sample 'i' of 'count' spread evenly over a unit disk (a golden-angle spiral, even by area, so a
// filter as wide as the light weighs every part of it alike), turned by 'rotation'.
vec2 AreaShadowSample(int i, int count, mat2 rotation)
{
	float radius = sqrt((float(i) + 0.5) / float(count));
	float angle = float(i) * 2.39996323;
	return rotation * (vec2(cos(angle), sin(angle)) * radius);
}

// How much of light 'index' reaches 'position' past what casts shadows (1 = all): percentage-closer soft
// shadows in the face of its shadow map the position lies toward.
float AreaLightShadow(int index, vec3 position, vec3 normal, vec2 noiseRotation)
{
	vec4 shadow = u_AreaLights[index].Shadow;
	if (shadow.x < 0.0)
		return 1.0;
	vec3 offset = position - u_AreaLights[index].PositionRange.xyz;
	vec3 magnitude = abs(offset);
	int face;
	float along;
	if (magnitude.x >= magnitude.y && magnitude.x >= magnitude.z)
	{
		face = offset.x > 0.0 ? 0 : 1;
		along = magnitude.x;
	}
	else if (magnitude.y >= magnitude.z)
	{
		face = offset.y > 0.0 ? 2 : 3;
		along = magnitude.y;
	}
	else
	{
		face = offset.z > 0.0 ? 4 : 5;
		along = magnitude.z;
	}

	float tanHalf = shadow.y;
	float texelSize = u_Frame.AreaLightParams.y;
	// One texel's width at the position's distance, to push it off its own surface.
	float texelWorld = 2.0 * along * tanHalf * texelSize;
	int layer = int(shadow.x + 0.5) + face;
	mat4 faceViewProjection = u_AreaShadowFaces[layer];
	vec3 biased = position + normal * texelWorld * 1.5;
	vec4 clip = faceViewProjection * vec4(biased, 1.0);
	vec3 ndc = clip.xyz / clip.w;
	vec2 uv = NDCToUV(ndc.xy);
	float receiver = ndc.z;
	if (receiver >= 1.0 || receiver <= 0.0)
		return 1.0;

	// How the surface's own depth changes across the map (receiver plane depth bias): two points on its
	// plane give its depth's slope in uv, so samples around the position compare against the surface
	// where they land and a surface seen at a slant doesn't shadow itself.
	vec3 across1, across2;
	AreaFrame(normal, offset, across1, across2);
	vec4 clip1 = faceViewProjection * vec4(biased + across1 * texelWorld * 4.0, 1.0);
	vec4 clip2 = faceViewProjection * vec4(biased + across2 * texelWorld * 4.0, 1.0);
	vec2 step1 = NDCToUV(clip1.xy / clip1.w) - uv, step2 = NDCToUV(clip2.xy / clip2.w) - uv;
	vec2 rise = vec2(clip1.z / clip1.w - receiver, clip2.z / clip2.w - receiver);
	mat2 steps = mat2(step1, step2);
	vec2 slope = abs(determinant(steps)) > 1e-12 ? inverse(transpose(steps)) * rise : vec2(0.0);
	const float compareBias = 0.00005;

	// Depth back to distance along the face's axis: d = A + B / distance, as its projection made it.
	float A = shadow.z, B = shadow.w;
	float receiverDistance = B / (receiver + A);
	float lightSize = AreaLightSize(index);
	mat2 rotation = mat2(noiseRotation.x, noiseRotation.y, -noiseRotation.y, noiseRotation.x);
	// Kept within the faces' margin (each is 1.6 times as wide as a cube's), so the samples stay on it.
	const float maxRadius = 0.18;

	// 1) Blockers: what lies between the light and the position, across about the light's size.
	float searchRadius = clamp(lightSize / (2.0 * tanHalf * receiverDistance), texelSize * 2.0, maxRadius);
	float blockerSum = 0.0;
	float blockerCount = 0.0;
	for (int i = 0; i < 16; i++)
	{
		vec2 sampleOffset = AreaShadowSample(i, 16, rotation) * searchRadius;
		float depth = textureLod(sampler2DArray(u_AreaShadowMap, s_PointClamp), vec3(uv + sampleOffset, float(layer)), 0.0).r;
		if (depth < receiver + dot(slope, sampleOffset) - compareBias)
		{
			blockerSum += B / (depth + A);
			blockerCount += 1.0;
		}
	}
	if (blockerCount < 1.0)
		return 1.0;

	// 2) The soft edge grows with the light's size and how far the position is behind the blockers.
	float blockerDistance = max(blockerSum / blockerCount, 1e-3);
	float penumbra = lightSize * max(receiverDistance - blockerDistance, 0.0) / blockerDistance;
	float filterRadius = clamp(penumbra / (2.0 * tanHalf * receiverDistance), texelSize * 1.5, maxRadius);

	// 3) Filtering with hardware comparison.
	int sampleCount = int(u_Frame.AreaLightParams.z);
	float lit = 0.0;
	for (int i = 0; i < sampleCount; i++)
	{
		vec2 sampleOffset = AreaShadowSample(i, sampleCount, rotation) * filterRadius;
		lit += texture(sampler2DArrayShadow(u_AreaShadowMap, s_ShadowCompare),
			vec4(uv + sampleOffset, float(layer), receiver + dot(slope, sampleOffset) - compareBias));
	}
	return lit / float(max(sampleCount, 1));
}

// Every area light's light reflected toward V from a surface at 'position' (camera-relative).
vec3 ShadeAreaLights(vec3 position, vec3 N, vec3 V, vec3 albedo, float metallic, float roughness, vec3 F0, vec2 noiseRotation)
{
	int count = int(u_Frame.AreaLightParams.x);
	if (count == 0)
		return vec3(0.0);

	// The specular lobe's matrix and totals hang only on the surface, so they're looked up once.
	float NdotV = clamp(dot(N, V), 1e-4, 1.0);
	vec2 uv = vec2(AreaTableCoordinate(sqrt(1.0 - NdotV)), AreaTableCoordinate(max(roughness, AREA_LIGHT_MIN_ROUGHNESS)));
	vec4 m = AreaLightMatrix(uv);
	vec2 totals = textureLod(sampler2D(u_LTCAmplitude, s_LinearClamp), uv, 0.0).rg;
	vec3 specularScale = F0 * totals.x + totals.y;
	vec3 kD = (vec3(1.0) - FresnelSchlick(NdotV, F0)) * (1.0 - metallic);
	vec3 tangent, bitangent;
	AreaFrame(N, V, tangent, bitangent);

	vec3 color = vec3(0.0);
	for (int i = 0; i < count; i++)
	{
		float radiance = u_AreaLights[i].ColorRadiance.a;
		vec3 toCenter = u_AreaLights[i].PositionRange.xyz - position;
		float range = u_AreaLights[i].PositionRange.w;
		float distanceSquared = dot(toCenter, toCenter);
		if (radiance <= 0.0 || distanceSquared > range * range)
			continue;
		vec3 corners[AREA_LIGHT_MAX_POINTS];
		int cornerCount = AreaLightPolygon(i, position, corners);
		if (cornerCount == 0)
			continue;

		vec3 local[AREA_LIGHT_MAX_POINTS];
		vec3 transformed[AREA_LIGHT_MAX_POINTS];
		for (int j = 0; j < cornerCount; j++)
		{
			vec3 corner = corners[j];
			local[j] = vec3(dot(tangent, corner), dot(bitangent, corner), dot(N, corner));
			transformed[j] = vec3(m.x * local[j].x + m.y * local[j].z, local[j].y, m.z * local[j].x + m.w * local[j].z);
		}
		float diffuse = AreaPolygonFormFactor(local, cornerCount);
		float specular = AreaPolygonFormFactor(transformed, cornerCount);
		if (diffuse <= 0.0 && specular <= 0.0)
			continue;

		// Fades to nothing at its range, without the inverse square a point light has (the polygon has it).
		float fade = distanceSquared / (range * range);
		fade = clamp(1.0 - fade * fade, 0.0, 1.0);
		float shadow = AreaLightShadow(i, position, N, noiseRotation);
		vec3 light = u_AreaLights[i].ColorRadiance.rgb * radiance * fade * fade * shadow;
		color += light * (kD * albedo * diffuse + specularScale * specular);
	}
	return color;
}

#endif
