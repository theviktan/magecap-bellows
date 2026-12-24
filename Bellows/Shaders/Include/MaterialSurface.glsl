// What a material's settings and textures make of a point on a surface, before lighting. PBR.frag lights
// it; a custom shader's surface() (BellowsCustom.glsl, made by Bellows from a .bshader) starts from it, in
// the prepass and lighting passes alike, so a point it discards is discarded in both.
// Needs SceneBindings.glsl (set 1, the material) in a fragment shader.

#ifndef BELLOWS_MATERIAL_SURFACE_GLSL
#define BELLOWS_MATERIAL_SURFACE_GLSL

// The surface normal at a point: the interpolated normal, turned to face the viewer on a back face, bent by
// the material's normal map when it has one. 'tangent' is the vertex tangent (w = bitangent sign, 0 for
// none).
vec3 ComputeSurfaceNormal(vec2 uv, vec3 vertexNormal, vec4 tangent, vec3 position)
{
	vec3 N = normalize(vertexNormal);
	if (!gl_FrontFacing)
		N = -N;

	if ((u_Material.Flags.y & TEXTURE_NORMAL) == 0u)
		return N;

	// Only x and y are read: imported normal maps are BC5, which keeps two channels. z is what makes the
	// normal a unit vector, which a normal map's z is anyway.
	vec2 normalXY = texture(sampler2D(u_NormalMap, s_Material), uv, u_Frame.TemporalParams.y).xy * 2.0 - 1.0;
	vec3 tangentNormal = vec3(normalXY, sqrt(max(1.0 - dot(normalXY, normalXY), 0.0)));
	tangentNormal.xy *= u_Material.Params.z;

	vec3 T;
	vec3 B;
	if (abs(tangent.w) > 0.5)
	{
		T = normalize(tangent.xyz - N * dot(N, tangent.xyz));
		B = cross(N, T) * tangent.w;
	}
	else
	{
		// No tangents in the mesh: derive a frame from screen-space derivatives.
		vec3 dp1 = dFdx(position);
		vec3 dp2 = dFdy(position);
		vec2 duv1 = dFdx(uv);
		vec2 duv2 = dFdy(uv);
		vec3 dp2perp = cross(dp2, N);
		vec3 dp1perp = cross(N, dp1);
		T = dp2perp * duv1.x + dp1perp * duv2.x;
		B = dp2perp * duv1.y + dp1perp * duv2.y;
		float invMax = inversesqrt(max(dot(T, T), dot(B, B)) + 1e-12);
		T *= invMax;
		B *= invMax;
	}
	return normalize(mat3(T, B, N) * tangentNormal);
}

#ifdef BELLOWS_CUSTOM

struct MaterialSurface
{
	vec3 Albedo;
	float Alpha;		// The material's alpha whatever its mode; Mask tests it against the cutoff, Blend blends by it
	vec3 Normal;		// World direction (camera-relative space), facing the viewer
	float Metallic;
	float Roughness;
	float Occlusion;
	vec3 Emission;
};

// The material's surface at a point, every texture read: albedoSample is SampleAlbedo times the point color.
MaterialSurface LoadMaterialSurface(vec4 albedoSample, vec2 texCoord, vec4 uvMaps[4], vec3 vertexNormal, vec4 tangent, vec3 position)
{
	MaterialSurface surface;
	surface.Albedo = albedoSample.rgb;
	surface.Alpha = albedoSample.a;

	float metallic = u_Material.Params.x;
	float roughness = u_Material.Params.y;
	if ((u_Material.Flags.y & TEXTURE_METAL_ROUGH) != 0u)
	{
		vec4 metalRough = texture(sampler2D(u_MetallicRoughnessMap, s_Material), MaterialTextureUV(UV_METAL_ROUGH, texCoord, uvMaps), u_Frame.TemporalParams.y);
		roughness *= metalRough.g;
		metallic *= metalRough.b;
	}
	if ((u_Material.Flags.y & TEXTURE_ROUGHNESS) != 0u)
		roughness *= texture(sampler2D(u_RoughnessMap, s_Material), MaterialTextureUV(UV_ROUGHNESS, texCoord, uvMaps), u_Frame.TemporalParams.y).r;
	if ((u_Material.Flags.y & TEXTURE_METALLIC) != 0u)
		metallic *= texture(sampler2D(u_MetallicMap, s_Material), MaterialTextureUV(UV_METALLIC, texCoord, uvMaps), u_Frame.TemporalParams.y).r;
	surface.Metallic = metallic;
	surface.Roughness = roughness;

	surface.Occlusion = 1.0;
	if ((u_Material.Flags.y & TEXTURE_OCCLUSION) != 0u)
		surface.Occlusion = texture(sampler2D(u_OcclusionMap, s_Material), MaterialTextureUV(UV_OCCLUSION, texCoord, uvMaps), u_Frame.TemporalParams.y).r;

	surface.Normal = ComputeSurfaceNormal(MaterialTextureUV(UV_NORMAL, texCoord, uvMaps), vertexNormal, tangent, position);

	surface.Emission = u_Material.EmissiveColor.rgb;
	if ((u_Material.Flags.y & TEXTURE_EMISSIVE) != 0u)
		surface.Emission *= texture(sampler2D(u_EmissiveMap, s_Material), MaterialTextureUV(UV_EMISSIVE, texCoord, uvMaps), u_Frame.TemporalParams.y).rgb;
	return surface;
}

// Runs the custom shader's surface() on a material's surface: its inputs set from the point, its outputs
// starting at what the material gives, read back after. 'position' is camera-relative, as the passes draw.
MaterialSurface RunCustomSurface(MaterialSurface surface, vec2 texCoord, vec4 uvMaps[4], vec4 color, vec3 position, bool frontFacing)
{
	ALBEDO = surface.Albedo;
	ALPHA = surface.Alpha;
	NORMAL = surface.Normal;
	METALLIC = surface.Metallic;
	ROUGHNESS = surface.Roughness;
	OCCLUSION = surface.Occlusion;
	EMISSION = surface.Emission;
	UV = texCoord;
	UV2 = uvMaps[0].xy;
	COLOR = color;
	WORLD_POSITION = position + u_Frame.CustomShaderParams.xyz;
	VIEW_DIR = normalize(-position);
	FRONT_FACING = frontFacing;
	TIME = u_Frame.CustomShaderParams.w;
	// The sun: toward it (straight up when the scene has none), and its color times its intensity.
	vec3 sunTravel = u_Frame.DirectionalLightDirection.xyz;
	LIGHT_DIRECTION = dot(sunTravel, sunTravel) > 0.0 ? normalize(-sunTravel) : vec3(0.0, 1.0, 0.0);
	LIGHT_COLOR = u_Frame.DirectionalLightColor.rgb * u_Frame.DirectionalLightDirection.w;

	BellowsCustomSurface();

	surface.Albedo = ALBEDO;
	surface.Alpha = ALPHA;
	surface.Normal = normalize(NORMAL);
	surface.Metallic = METALLIC;
	surface.Roughness = ROUGHNESS;
	surface.Occlusion = OCCLUSION;
	surface.Emission = EMISSION;
	return surface;
}

#endif

#endif
