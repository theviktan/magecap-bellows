#version 460
#extension GL_GOOGLE_include_directive : require
// Shadow.vert for skinned meshes (one draw per cascade layer).

#include "Skinning.glsl"
#include "MeshUVMaps.glsl"

layout(location = 0) in vec3 a_Position;
layout(location = 1) in vec3 a_Normal;
layout(location = 2) in vec4 a_Tangent;
layout(location = 3) in vec2 a_TexCoord;
layout(location = 4) in uvec4 a_Joints;
layout(location = 5) in vec4 a_Weights;

layout(push_constant) uniform ShadowBlock
{
	mat4 LightViewProjection;
	uvec4 Skin;		// x = the first of the draw's joint matrices
	vec4 CustomShaderParams;	// Custom shaders: xyz = the render origin, w = TIME
} u_Shadow;

layout(location = 0) out vec2 v_TexCoord;
layout(location = 1) out vec4 v_UVMaps[UV_MAP_VECTORS];

#ifdef BELLOWS_CUSTOM
// A custom shader (Bellows compiles this file again with the .bshader's code; the built-in build has none).
// Its surface() may read where the point is and which way it faces, so they go on to Shadow.frag too.
layout(location = 5) out vec3 v_WorldPosition;
layout(location = 6) out vec3 v_Normal;
layout(location = 7) out vec4 v_Color;
#include "BellowsCustom.glsl"
#endif

void main()
{
	vec3 position = a_Position;
	vec3 objectNormal = a_Normal;
	vec2 texCoord = a_TexCoord;
#ifdef BELLOWS_CUSTOM
	VERTEX = position;
	NORMAL = objectNormal;
	UV = texCoord;
	COLOR = LoadColor();
	TIME = u_Shadow.CustomShaderParams.w;
	BellowsCustomVertex();
	position = VERTEX;
	objectNormal = NORMAL;
	texCoord = UV;
#endif
	v_TexCoord = texCoord;
	LoadUVMaps(a_TexCoord, v_UVMaps);
	mat4 skin = SkinMatrix(u_Shadow.Skin.x, a_Joints, a_Weights);
	vec4 worldPosition = skin * vec4(position, 1.0);
#ifdef BELLOWS_CUSTOM
	v_WorldPosition = worldPosition.xyz;
	v_Normal = normalize(SkinNormalMatrix(skin) * objectNormal);
	v_Color = COLOR;
#endif
	gl_Position = u_Shadow.LightViewProjection * worldPosition;
}
