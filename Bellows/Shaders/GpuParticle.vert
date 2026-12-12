#version 460
#extension GL_GOOGLE_include_directive : require
// A GPU emitter's particles, drawn straight from its storage: six vertices a particle, its quad built
// here as SceneRenderer::SubmitParticles builds CPU particles' quads. Particle.frag colors them.

#define GPU_PARTICLE_DATA_BINDING 4
#include "Include/GpuParticles.glsl"

layout(set = 0, binding = 2, std430) readonly buffer Particles { GpuParticle b_Particles[]; };
layout(set = 0, binding = 3, std430) readonly buffer DrawList { uint b_DrawList[]; };	// Live, or sorted far to near

layout(push_constant) uniform ParticleBlock
{
	mat4 ViewProjection;	// Relative to the camera
	vec4 Params;			// As Particle.frag reads it
	vec4 Params2;			// xyz: the camera's world position (what positions are relative to)
	vec4 Params3;			// xyz: the camera's right (world)
	vec4 Params4;			// xyz: the camera's up (world)
} u_Particle;

layout(location = 0) out vec2 v_TexCoord;
layout(location = 1) out vec4 v_Color;
layout(location = 2) out vec3 v_Relative;	// Camera-relative position, for the fog

void main()
{
	uint slot = uint(gl_VertexIndex) / 6u;
	uint corner = uint(gl_VertexIndex) % 6u;
	GpuParticle particle = b_Particles[b_DrawList[slot]];

	bool worldSpace = u_Emitter.Life.z > 0.5;
	vec3 position = worldSpace ? particle.PositionAge.xyz : (u_Emitter.EmitterToWorld * vec4(particle.PositionAge.xyz, 1.0)).xyz;
	vec3 relative = position - u_Particle.Params2.xyz;
	float halfSize = ParticleSize(particle) * 0.5;
	vec3 right = u_Particle.Params3.xyz;
	vec3 up = u_Particle.Params4.xyz;
	int facing = int(u_Emitter.Look.y);

	vec3 x;
	vec3 y;
	if (facing == 1)
	{
		// Long along the way it moves (as the camera sees it), wide across it; the texture's top leads.
		vec3 velocity = worldSpace ? particle.VelocityLifetime.xyz : mat3(u_Emitter.EmitterToWorld) * particle.VelocityLifetime.xyz;
		vec3 across = cross(velocity, -relative);
		float acrossLength = length(across);
		float speed = length(velocity);
		if (acrossLength > 1e-6 && speed > 1e-6)
		{
			x = across / acrossLength * halfSize;
			y = velocity / speed * (halfSize + speed * u_Emitter.Look.z * 0.5);
		}
		else
		{
			x = right * halfSize;
			y = up * halfSize;
		}
	}
	else
	{
		vec3 baseX = right;
		vec3 baseY = up;
		if (facing == 2)
		{
			float normalLength = length(u_Emitter.FlatNormal.xyz);
			vec3 normal = normalLength > 1e-6 ? u_Emitter.FlatNormal.xyz / normalLength : vec3(0.0, 1.0, 0.0);
			vec3 helper = abs(normal.z) < 0.9 ? vec3(0.0, 0.0, 1.0) : vec3(1.0, 0.0, 0.0);
			baseX = normalize(cross(helper, normal));
			baseY = cross(normal, baseX);
		}
		float c = cos(particle.Turning.x);
		float s = sin(particle.Turning.x);
		x = (baseX * c + baseY * s) * halfSize;
		y = (baseY * c - baseX * s) * halfSize;
	}

	// The two triangles of SubmitParticles' quads; UV (0, 0) is the image's top-left.
	const vec2 corners[6] = vec2[6](vec2(-1.0, -1.0), vec2(1.0, -1.0), vec2(1.0, 1.0), vec2(-1.0, -1.0), vec2(1.0, 1.0), vec2(-1.0, 1.0));
	vec2 c2 = corners[corner];
	vec4 rect = ParticleFrameRect(particle);
	v_TexCoord = vec2(c2.x < 0.0 ? rect.x : rect.z, c2.y < 0.0 ? rect.w : rect.y);
	v_Color = ParticleColor(particle);
	v_Relative = relative + x * c2.x + y * c2.y;
	gl_Position = u_Particle.ViewProjection * vec4(v_Relative, 1.0);
}
