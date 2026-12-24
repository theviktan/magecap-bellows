#version 460
#extension GL_GOOGLE_include_directive : require
// A sprite's color: its image times its tint, both sRGB like the finished frame, so the image's
// colors come out exactly as they are. Straight alpha, blended over the frame.

layout(set = 0, binding = 0) uniform texture2D u_Image;
layout(set = 0, binding = 1) uniform sampler s_Image;

layout(location = 0) in vec2 v_TexCoord;
layout(location = 1) in vec4 v_Color;
layout(location = 2) flat in uint v_EntityID;

layout(location = 0) out vec4 o_Color;

#ifdef BELLOWS_CUSTOM
// A custom shader: its fragment() changes the color (see Sprite.vert).
layout(location = 3) in vec2 v_Local;
layout(location = 4) flat in vec4 v_CustomParams;
#define BellowsSpriteTexture u_Image
#define BellowsSpriteSampler s_Image
#include "BellowsCustom.glsl"
#endif

void main()
{
	vec4 color = texture(sampler2D(u_Image, s_Image), v_TexCoord) * v_Color;
#ifdef BELLOWS_CUSTOM
	VERTEX = v_Local;
	UV = v_TexCoord;
	COLOR = color;
	TIME = v_CustomParams.x;
	TEXTURE_PIXEL_SIZE = v_CustomParams.yz;
	BellowsCustomFragment();
	color = COLOR;
#endif
	if (color.a <= 0.0)
		discard;
	o_Color = color;
}
