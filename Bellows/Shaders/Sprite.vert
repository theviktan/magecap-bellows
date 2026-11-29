#version 460
// 2D sprites: textured quads in world space, drawn over the finished (tone-mapped) frame.

layout(location = 0) in vec3 a_Position;
layout(location = 1) in vec2 a_TexCoord;
layout(location = 2) in vec4 a_Color;
layout(location = 3) in uint a_EntityID;

layout(push_constant) uniform SpriteBlock
{
	mat4 ViewProjection;
	vec4 Params;	// Unused (the push constants are laid out like the text pass's)
	vec4 Params2;
	vec4 Params3;
	vec4 Params4;
} u_Sprite;

layout(location = 0) out vec2 v_TexCoord;
layout(location = 1) out vec4 v_Color;
layout(location = 2) flat out uint v_EntityID;

void main()
{
	v_TexCoord = a_TexCoord;
	v_Color = a_Color;
	v_EntityID = a_EntityID;
	gl_Position = u_Sprite.ViewProjection * vec4(a_Position, 1.0);
}
