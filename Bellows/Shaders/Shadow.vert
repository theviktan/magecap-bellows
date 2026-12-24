#version 460
#extension GL_GOOGLE_include_directive : require
// Shadow map depth pass (one draw per cascade layer), instanced: each copy's transform comes from the
// instance stream.

layout(location = 0) in vec3 a_Position;
layout(location = 1) in vec3 a_Normal;
layout(location = 2) in vec4 a_Tangent;
layout(location = 3) in vec2 a_TexCoord;
#include "MeshUVMaps.glsl"

layout(location = 4) in mat4 a_Model;		// Per instance (locations 4 to 7)
layout(location = 8) in uint a_EntityID;	// Per instance; not needed here

layout(push_constant) uniform ShadowBlock
{
	mat4 LightViewProjection;
	uvec4 Skin;		// Skinned casters only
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
	vec4 worldPosition = a_Model * vec4(position, 1.0);
#ifdef BELLOWS_CUSTOM
	mat3 model = mat3(a_Model);
	mat3 normalMatrix = mat3(cross(model[1], model[2]), cross(model[2], model[0]), cross(model[0], model[1]));
	v_WorldPosition = worldPosition.xyz;
	v_Normal = normalize(normalMatrix * objectNormal) * (determinant(model) < 0.0 ? -1.0 : 1.0);
	v_Color = COLOR;
#endif
	gl_Position = u_Shadow.LightViewProjection * worldPosition;
}
