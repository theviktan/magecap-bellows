#version 460
#extension GL_GOOGLE_include_directive : require
// A screen effect (Screen Effects component): a custom screen shader's fragment() over the image a camera
// has drawn so far, tone-mapped (values 0 to 1, sRGB-encoded as they'll be shown; HDR highlights may go
// past 1), before the editor's overlays and the game's UI. The build also compiles it without a custom shader
// (the image passes through unchanged), which checks the engine's part at build time; that copy is never drawn.

#include "PostProcess.glsl"

layout(set = 0, binding = 0, std140) uniform ScreenEffectBlock
{
	mat4 InverseProjection;	// The camera's, unjittered: depth back to view space
	vec4 Screen;			// xy: one pixel in UV; z: near plane; w: far plane (meters)
	vec4 Time;				// x: the shaders' TIME
} u_Effect;

layout(set = 0, binding = 1) uniform texture2D BellowsScreenTexture;
layout(set = 0, binding = 2) uniform texture2D BellowsDepthTexture;
#define BellowsScreenSampler s_LinearClamp
// Depth is read point by point: a depth format isn't sure to filter, and blending depths across an edge
// would make distances that are nowhere in the scene.
#define BellowsDepthSampler s_PointClamp

// Meters from the camera to what's drawn at 'uv', along its view axis; the far plane where nothing is (sky).
float BellowsLinearDepth(vec2 uv)
{
	float depth = textureLod(sampler2D(BellowsDepthTexture, BellowsDepthSampler), uv, 0.0).r;
	if (depth >= 1.0)
		return u_Effect.Screen.w;
	vec4 view = u_Effect.InverseProjection * vec4(UVToNDC(uv), depth, 1.0);
	return clamp(-view.z / view.w, 0.0, u_Effect.Screen.w);
}

#ifdef BELLOWS_CUSTOM
#include "BellowsCustom.glsl"
#endif

layout(location = 0) in vec2 v_UV;
layout(location = 0) out vec4 o_Color;

void main()
{
	vec4 color = texelFetch(sampler2D(BellowsScreenTexture, s_PointClamp), ivec2(gl_FragCoord.xy), 0);
#ifdef BELLOWS_CUSTOM
	COLOR = color;
	SCREEN_UV = v_UV;
	SCREEN_PIXEL_SIZE = u_Effect.Screen.xy;
	CAMERA_NEAR = u_Effect.Screen.z;
	CAMERA_FAR = u_Effect.Screen.w;
	TIME = u_Effect.Time.x;
	BellowsCustomFragment();
	color = COLOR;
#endif
	o_Color = color;
}
