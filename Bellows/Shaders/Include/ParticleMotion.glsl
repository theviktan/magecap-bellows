// A particles shader's part of GpuParticleEmit.comp and GpuParticleUpdate.comp, included only with
// BELLOWS_CUSTOM: the shader itself, and its names set from a particle and read back into it.
// POSITION and VELOCITY are in the particles' space (the world, or the emitter's own when it isn't World
// Space); COLOR and SIZE are a tint and a scale on the emitter's color and size over life, kept between
// steps, as CUSTOM is (docs/Shaders.md).

#include "BellowsCustom.glsl"

void LoadMotionGlobals(GpuParticle particle, uint index, float seconds)
{
	POSITION = particle.PositionAge.xyz;
	VELOCITY = particle.VelocityLifetime.xyz;
	COLOR = particle.Tint;
	SIZE = particle.Turning.w;
	ROTATION = particle.Turning.x;
	CUSTOM = particle.Custom;
	ACTIVE = true;
	AGE = particle.PositionAge.w;
	LIFETIME = particle.VelocityLifetime.w;
	LIFE = LifeFraction(particle);
	DELTA = seconds;
	INDEX = index;
	RANDOM = particle.Turning.z;
	EMITTER_TRANSFORM = u_Emitter.EmitterToWorld;
	TIME = u_Emitter.Step.y;
}

void StoreMotionGlobals(inout GpuParticle particle)
{
	particle.PositionAge.xyz = POSITION;
	particle.VelocityLifetime.xyz = VELOCITY;
	particle.Tint = COLOR;
	particle.Turning.w = max(SIZE, 0.0);
	particle.Turning.x = ROTATION;
	particle.Custom = CUSTOM;
}
