#version 460
// Shadow map depth pass (one draw per cascade layer), instanced: each copy's transform comes from the
// instance stream.

layout(location = 0) in vec3 a_Position;
layout(location = 1) in vec3 a_Normal;
layout(location = 2) in vec4 a_Tangent;
layout(location = 3) in vec2 a_TexCoord;
layout(location = 4) in mat4 a_Model;		// Per instance (locations 4 to 7)
layout(location = 8) in uint a_EntityID;	// Per instance; not needed here

layout(push_constant) uniform ShadowBlock
{
	mat4 LightViewProjection;
	uvec4 Skin;		// Skinned casters only
} u_Shadow;

layout(location = 0) out vec2 v_TexCoord;

void main()
{
	v_TexCoord = a_TexCoord;
	gl_Position = u_Shadow.LightViewProjection * (a_Model * vec4(a_Position, 1.0));
}
