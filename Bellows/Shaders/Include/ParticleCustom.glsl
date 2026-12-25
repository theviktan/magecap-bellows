// A particle_draw shader's part of the particle shaders (Particle.vert, GpuParticle.vert, Particle.frag),
// included only with BELLOWS_CUSTOM: the particle's texture as the shader's TEXTURE, the shader itself,
// what goes from the vertices to the pixels, and where a corner lands.
//
// The including shader defines BELLOWS_PARTICLE_VERTEX in a vertex shader. Particle.frag declares the
// texture itself; the vertex shaders have it here, so vertex() can read TEXTURE too.

#ifdef BELLOWS_PARTICLE_VERTEX
layout(set = 0, binding = 0) uniform texture2D u_Texture;
layout(set = 0, binding = 1) uniform sampler s_Texture;
#endif
#define BellowsParticleTexture u_Texture
#define BellowsParticleSampler s_Texture

#include "BellowsCustom.glsl"

// LIFE and AGE change along a strip, so they're blended between corners; RANDOM and INDEX are the
// particle's own (a strip's RANDOM is the trail's or beam's), so they're not.
#ifdef BELLOWS_PARTICLE_VERTEX
layout(location = 3) out vec4 v_Particle;		// LIFE, AGE, SIZE, ROTATION
layout(location = 4) flat out float v_Random;
layout(location = 5) flat out uint v_Index;
layout(location = 6) out vec4 v_Custom;

void WriteParticleCustomOutputs()
{
	v_Particle = vec4(LIFE, AGE, SIZE, ROTATION);
	v_Random = RANDOM;
	v_Index = INDEX;
	v_Custom = CUSTOM;
}

// A corner's camera-relative place: VERTEX (-0.5 to 0.5 across the quad) turned by ROTATION, times SIZE
// (plus the stretch along the quad's up), along the quad's two directions. At VERTEX's corners and with
// nothing changed, this is where the CPU puts the built-in particles' corners (SceneRenderer::SubmitParticles,
// SubmitStrip) and GpuParticle.vert puts GPU particles' corners.
vec3 PlaceParticleCorner(vec3 center, vec3 axisX, vec3 axisY, vec2 corner, float size, float rotation, float stretch)
{
	float c = cos(rotation);
	float s = sin(rotation);
	vec2 turned = vec2(c * corner.x - s * corner.y, s * corner.x + c * corner.y);
	return center + axisX * (size * turned.x) + axisY * ((size + stretch) * turned.y);
}
#else
layout(location = 3) in vec4 v_Particle;
layout(location = 4) flat in float v_Random;
layout(location = 5) flat in uint v_Index;
layout(location = 6) in vec4 v_Custom;

void ReadParticleCustomInputs()
{
	LIFE = v_Particle.x;
	AGE = v_Particle.y;
	SIZE = v_Particle.z;
	ROTATION = v_Particle.w;
	RANDOM = v_Random;
	INDEX = v_Index;
	CUSTOM = v_Custom;
}
#endif
