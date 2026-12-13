#version 460
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_samplerless_texture_functions : require
// When the scene is drawn smaller than the view: its depth and entity IDs copied up to the view's
// size (each view pixel takes the scene pixel it lies in), for what's drawn over the finished picture
// (sprites, text, the editor's overlays) to test against, and for picking.

#include "PostProcess.glsl"

layout(set = 0, binding = 0, std140) uniform UpscaleBlock
{
	vec4 SourceSize;	// xy = the scene's size, zw = 1 / size
} u_Upscale;

layout(set = 0, binding = 1) uniform texture2D u_Depth;
layout(set = 0, binding = 2) uniform utexture2D u_EntityIDs;

layout(location = 0) in vec2 v_UV;
layout(location = 0) out uint o_EntityID;

void main()
{
	ivec2 pixel = clamp(ivec2(v_UV * u_Upscale.SourceSize.xy), ivec2(0), ivec2(u_Upscale.SourceSize.xy) - 1);
	o_EntityID = texelFetch(u_EntityIDs, pixel, 0).r;
	gl_FragDepth = texelFetch(u_Depth, pixel, 0).r;
}
