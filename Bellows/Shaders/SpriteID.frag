#version 460
// A sprite in the entity ID image where it's at least half covered, so clicking it in the editor
// selects it and the selection outline follows its shape.

layout(set = 0, binding = 0) uniform texture2D u_Image;
layout(set = 0, binding = 1) uniform sampler s_Image;

layout(location = 0) in vec2 v_TexCoord;
layout(location = 1) in vec4 v_Color;
layout(location = 2) flat in uint v_EntityID;

layout(location = 0) out uint o_EntityID;

void main()
{
	if (texture(sampler2D(u_Image, s_Image), v_TexCoord).a * v_Color.a < 0.5)
		discard;
	o_EntityID = v_EntityID;
}
