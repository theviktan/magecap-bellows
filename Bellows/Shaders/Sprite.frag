#version 460
// A sprite's color: its image times its tint, both sRGB like the finished frame, so the image's
// colors come out exactly as they are. Straight alpha, blended over the frame.

layout(set = 0, binding = 0) uniform texture2D u_Image;
layout(set = 0, binding = 1) uniform sampler s_Image;

layout(location = 0) in vec2 v_TexCoord;
layout(location = 1) in vec4 v_Color;
layout(location = 2) flat in uint v_EntityID;

layout(location = 0) out vec4 o_Color;

void main()
{
	vec4 color = texture(sampler2D(u_Image, s_Image), v_TexCoord) * v_Color;
	if (color.a <= 0.0)
		discard;
	o_Color = color;
}
