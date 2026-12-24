#version 460
#extension GL_GOOGLE_include_directive : require
// Particle quads, strips and effect surfaces, already placed in the world on the CPU
// (SceneRenderer::SubmitParticles, SubmitStrip, SubmitEffectMesh).
//
// With a particle_draw shader (BELLOWS_CUSTOM) the CPU sends each corner unplaced instead: its center and
// the quad's two directions, so the shader's vertex() can move the corner (VERTEX) and change SIZE and
// ROTATION before the corner is placed here, the same way the CPU places the built-in's.

layout(push_constant) uniform ParticleBlock
{
	mat4 ViewProjection;
	vec4 Params;	// See Particle.frag
	vec4 Params2;
	vec4 Params3;
	vec4 Params4;
} u_Particle;

layout(location = 0) out vec2 v_TexCoord;
layout(location = 1) out vec4 v_Color;
layout(location = 2) out vec3 v_Relative;	// Camera-relative position, for the fog

#ifdef BELLOWS_CUSTOM

#define BELLOWS_PARTICLE_VERTEX
#include "Common.glsl"
#include "ParticleCustom.glsl"

layout(set = 1, binding = 0, std140) uniform FrameBlock { FrameData u_Frame; };

layout(location = 0) in vec3 a_Center;			// Camera-relative
layout(location = 1) in vec2 a_Corner;			// VERTEX: -0.5 to 0.5 across the quad (a strip's sides are x = 0.5 and -0.5)
layout(location = 2) in vec3 a_AxisX;			// The quad's right at its rotation 0; a strip's side
layout(location = 3) in vec3 a_AxisY;			// Its up; zero on a strip
layout(location = 4) in vec3 a_Shape;			// x: SIZE, y: ROTATION, z: meters added along AxisY (stretched particles)
layout(location = 5) in vec2 a_TexCoord;
layout(location = 6) in vec4 a_Color;
layout(location = 7) in vec3 a_Life;			// LIFE, AGE, RANDOM
layout(location = 8) in uint a_Index;
layout(location = 9) in vec4 a_Custom;

void main()
{
	VERTEX = a_Corner;
	UV = a_TexCoord;
	COLOR = a_Color;
	SIZE = a_Shape.x;
	ROTATION = a_Shape.y;
	LIFE = a_Life.x;
	AGE = a_Life.y;
	RANDOM = a_Life.z;
	INDEX = a_Index;
	CUSTOM = a_Custom;
	TIME = u_Frame.CustomShaderParams.w;
#ifdef BELLOWS_CUSTOM_HAS_VERTEX
	BellowsCustomVertex();
#endif
	v_Relative = PlaceParticleCorner(a_Center, a_AxisX, a_AxisY, VERTEX, SIZE, ROTATION, a_Shape.z);
	v_TexCoord = UV;
	v_Color = COLOR;
	WriteParticleCustomOutputs();
	gl_Position = u_Particle.ViewProjection * vec4(v_Relative, 1.0);
}

#else

layout(location = 0) in vec3 a_Position;
layout(location = 1) in vec2 a_TexCoord;
layout(location = 2) in vec4 a_Color;

void main()
{
	v_TexCoord = a_TexCoord;
	v_Color = a_Color;
	v_Relative = a_Position;
	gl_Position = u_Particle.ViewProjection * vec4(a_Position, 1.0);
}

#endif
