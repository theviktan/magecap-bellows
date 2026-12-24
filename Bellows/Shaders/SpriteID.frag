#version 460
#extension GL_GOOGLE_include_directive : require
// A sprite in the entity ID image where it's at least half covered, so clicking it in the editor
// selects it and the selection outline follows its shape.

layout(set = 0, binding = 0) uniform texture2D u_Image;
layout(set = 0, binding = 1) uniform sampler s_Image;

layout(location = 0) in vec2 v_TexCoord;
layout(location = 1) in vec4 v_Color;
layout(location = 2) flat in uint v_EntityID;

layout(location = 0) out uint o_EntityID;

#ifdef BELLOWS_CUSTOM
// A custom shader: the cut follows the alpha its fragment() gives (see Sprite.frag).
layout(location = 3) in vec2 v_Local;
layout(location = 4) flat in vec4 v_CustomParams;
#define BellowsSpriteTexture u_Image
#define BellowsSpriteSampler s_Image
#include "BellowsCustom.glsl"
#endif

void main()
{
	float alpha = texture(sampler2D(u_Image, s_Image), v_TexCoord).a * v_Color.a;
#ifdef BELLOWS_CUSTOM
	VERTEX = v_Local;
	UV = v_TexCoord;
	COLOR = texture(sampler2D(u_Image, s_Image), v_TexCoord) * v_Color;
	TIME = v_CustomParams.x;
	TEXTURE_PIXEL_SIZE = v_CustomParams.yz;
	BellowsCustomFragment();
	alpha = COLOR.a;
#endif
	if (alpha < 0.5)
		discard;
	o_EntityID = v_EntityID;
}
