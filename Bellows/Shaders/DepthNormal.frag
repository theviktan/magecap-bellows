#version 460
#extension GL_GOOGLE_include_directive : require
// Depth prepass: writes view-space normals (for SSAO), entity IDs (for editor picking) and, with TAA,
// motion vectors: how far each pixel's surface moved on screen since last frame, in UV units.

#include "SceneBindings.glsl"

layout(location = 0) in vec3 v_WorldPosition;
layout(location = 1) in vec3 v_Normal;
layout(location = 2) in vec4 v_Tangent;
layout(location = 3) in vec2 v_TexCoord;
layout(location = 4) in float v_ViewDepth;
layout(location = 5) flat in uint v_EntityID;
layout(location = 6) in vec4 v_UVMaps[4];
layout(location = 10) in vec4 v_CurrentClip;
layout(location = 11) in vec4 v_PreviousClip;
layout(location = 12) in vec4 v_Color;

layout(location = 0) out vec4 o_Normal;
layout(location = 1) out uint o_EntityID;
layout(location = 2) out vec2 o_Motion;

void main()
{
	if (u_Material.Flags.x == 1u && SampleAlbedo(MaterialTextureUV(UV_ALBEDO, v_TexCoord, v_UVMaps)).a * v_Color.a < u_Material.Params.w)
		discard;

	vec3 N = normalize(v_Normal);
	if (!gl_FrontFacing)
		N = -N;
	vec3 viewNormal = normalize(mat3(u_Frame.View) * N);

	o_Normal = vec4(viewNormal * 0.5 + 0.5, 1.0);
	o_EntityID = v_EntityID;
	o_Motion = u_Frame.TemporalParams.x > 0.5 ? NDCToUV(v_CurrentClip.xy / v_CurrentClip.w) - NDCToUV(v_PreviousClip.xy / v_PreviousClip.w) : vec2(0.0);
}
