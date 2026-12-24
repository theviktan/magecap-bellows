#version 460
#extension GL_GOOGLE_include_directive : require
// 2D sprites: textured quads in world space, drawn over the finished (tone-mapped) frame.

layout(location = 0) in vec3 a_Position;
layout(location = 1) in vec2 a_TexCoord;
layout(location = 2) in vec4 a_Color;
layout(location = 3) in uint a_EntityID;

// Laid out like the text pass's push constants. The built-in sprites use only the matrix; a sprite with
// a custom shader gets TIME and TEXTURE_PIXEL_SIZE in Params (x, then y and z) and, when its shader has
// vertex(), its own matrix in Params2 to Params4 (the rows of a 3x4 matrix, camera-relative).
layout(push_constant) uniform SpriteBlock
{
	mat4 ViewProjection;
	vec4 Params;
	vec4 Params2;
	vec4 Params3;
	vec4 Params4;
} u_Sprite;

layout(location = 0) out vec2 v_TexCoord;
layout(location = 1) out vec4 v_Color;
layout(location = 2) flat out uint v_EntityID;

#ifdef BELLOWS_CUSTOM
// A custom shader (Bellows compiles this file again with the .bshader's code; the built-in build has none).
layout(location = 4) in vec2 a_Local;	// The point in the sprite's own units, before its matrix
layout(location = 3) out vec2 v_Local;
layout(location = 4) flat out vec4 v_CustomParams;
#include "BellowsCustom.glsl"
#endif

void main()
{
	vec3 position = a_Position;
	v_TexCoord = a_TexCoord;
	v_Color = a_Color;
#ifdef BELLOWS_CUSTOM
	// The custom shader's vertex() moves the point in the sprite's own units, and changes its UV and color.
	VERTEX = a_Local;
	UV = a_TexCoord;
	COLOR = a_Color;
	TIME = u_Sprite.Params.x;
	TEXTURE_PIXEL_SIZE = u_Sprite.Params.yz;
	BellowsCustomVertex();
#ifdef BELLOWS_CUSTOM_HAS_VERTEX
	const vec4 local = vec4(VERTEX, 0.0, 1.0);
	position = vec3(dot(u_Sprite.Params2, local), dot(u_Sprite.Params3, local), dot(u_Sprite.Params4, local));
#endif
	v_TexCoord = UV;
	v_Color = COLOR;
	v_Local = VERTEX;
	v_CustomParams = u_Sprite.Params;
#endif
	v_EntityID = a_EntityID;
	gl_Position = u_Sprite.ViewProjection * vec4(position, 1.0);
}
