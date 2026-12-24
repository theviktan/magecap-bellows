// GPU particles: the emitter's settings (ShaderInterop::GpuParticleData), its particles and lists,
// and the random numbers, swirls, curves and gradients the CPU emitters use (ParticleSystem.cpp).

#define MAX_GPU_PARTICLE_KEYS 8

struct GpuParticle
{
	vec4 PositionAge;		// xyz: position (world, or the emitter's own space); w: seconds since born
	vec4 VelocityLifetime;	// xyz: m/s; w: seconds it lives
	vec4 Turning;			// x: rotation (radians), y: spin (radians per second), z: its own 0-1 random, w: size scale
	vec4 Tint;				// Times its color over life (a particles shader's COLOR; white otherwise)
	vec4 Custom;			// A particles shader's CUSTOM, kept between steps
};

layout(set = 0, binding = GPU_PARTICLE_DATA_BINDING, std140) uniform GpuParticleData
{
	mat4 EmitterToWorld;
	vec4 Pull;
	vec4 Noise;
	uvec4 Counts;
	vec4 Step;
	vec4 Shape;
	vec4 Spawn;
	vec4 Life;
	vec4 Turning;
	vec4 Size;
	vec4 SizeKeys[MAX_GPU_PARTICLE_KEYS];
	vec4 ColorKeys[MAX_GPU_PARTICLE_KEYS];
	vec4 ColorTimes[MAX_GPU_PARTICLE_KEYS / 4];
	vec4 StartColor;
	vec4 EndColor;
	vec4 Look;
	vec4 Flipbook;
	vec4 FlatNormal;
} u_Emitter;

const float c_TwoPi = 6.28318530718;

// A hash of a number (PCG), the same on every GPU.
uint HashRandom(uint value)
{
	uint state = value * 747796405u + 2891336453u;
	uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
	return (word >> 22u) ^ word;
}

// 0 to 1, stepping the state.
float Random01(inout uint state)
{
	state = HashRandom(state);
	return float(state >> 8) * (1.0 / 16777216.0);
}

float RandomSigned(inout uint state)
{
	return Random01(state) * 2.0 - 1.0;
}

vec3 RandomUnitVector(inout uint state)
{
	float z = RandomSigned(state);
	float angle = Random01(state) * c_TwoPi;
	float r = sqrt(max(0.0, 1.0 - z * z));
	return vec3(r * cos(angle), r * sin(angle), z);
}

// A smooth, swirling push that changes over time, as ParticleSystem.cpp's Swirl.
vec3 Swirl(vec3 p, float time, float phase)
{
	vec3 a = p + vec3(phase, phase * 1.7, phase * 2.3);
	return vec3(
		sin(a.y * 1.31 + time * 1.10) + sin(a.z * 1.73 - time * 0.70 + 1.7),
		sin(a.z * 1.19 + time * 0.90 + 2.9) + sin(a.x * 1.57 - time * 1.30 + 0.4),
		sin(a.x * 1.43 + time * 0.80 + 4.1) + sin(a.y * 1.91 - time * 1.20 + 3.3)) * 0.5;
}

float LifeFraction(GpuParticle particle)
{
	return particle.VelocityLifetime.w > 0.0 ? clamp(particle.PositionAge.w / particle.VelocityLifetime.w, 0.0, 1.0) : 1.0;
}

// The size curve at t, straight between keys and level past the ends.
float EvaluateSizeCurve(float t)
{
	int count = int(u_Emitter.Size.z);
	if (t <= u_Emitter.SizeKeys[0].x)
		return u_Emitter.SizeKeys[0].y;
	for (int i = 1; i < count; i++)
	{
		vec2 previous = u_Emitter.SizeKeys[i - 1].xy;
		vec2 next = u_Emitter.SizeKeys[i].xy;
		if (t <= next.x)
		{
			float span = next.x - previous.x;
			return mix(previous.y, next.y, span > 1e-6 ? (t - previous.x) / span : 1.0);
		}
	}
	return u_Emitter.SizeKeys[count - 1].y;
}

float ColorTime(int i)
{
	return u_Emitter.ColorTimes[i / 4][i % 4];
}

vec4 EvaluateColorGradient(float t)
{
	int count = int(u_Emitter.Size.w);
	if (t <= ColorTime(0))
		return u_Emitter.ColorKeys[0];
	for (int i = 1; i < count; i++)
	{
		if (t <= ColorTime(i))
		{
			float span = ColorTime(i) - ColorTime(i - 1);
			return mix(u_Emitter.ColorKeys[i - 1], u_Emitter.ColorKeys[i], span > 1e-6 ? (t - ColorTime(i - 1)) / span : 1.0);
		}
	}
	return u_Emitter.ColorKeys[count - 1];
}

float ParticleSize(GpuParticle particle)
{
	float t = LifeFraction(particle);
	if (u_Emitter.Size.z > 0.5)
		return u_Emitter.Size.x * EvaluateSizeCurve(t) * particle.Turning.w;
	return mix(u_Emitter.Size.x, u_Emitter.Size.y, t) * particle.Turning.w;
}

vec4 ParticleColor(GpuParticle particle)
{
	float t = LifeFraction(particle);
	vec4 color = u_Emitter.Size.w > 0.5 ? EvaluateColorGradient(t) : mix(u_Emitter.StartColor, u_Emitter.EndColor, t);
	color.rgb *= u_Emitter.Look.x;
	return color * particle.Tint;
}

// The part of the texture a particle shows now (its flipbook frame): u0, v0, u1, v1.
vec4 ParticleFrameRect(GpuParticle particle)
{
	uint columns = max(uint(u_Emitter.Flipbook.x), 1u);
	uint rows = max(uint(u_Emitter.Flipbook.y), 1u);
	uint frames = columns * rows;
	if (frames == 1u)
		return vec4(0.0, 0.0, 1.0, 1.0);
	uint start = u_Emitter.Flipbook.z > 0.5 ? min(uint(particle.Turning.z * float(frames)), frames - 1u) : 0u;
	uint frame;
	if (u_Emitter.Look.w > 0.0)
		frame = (uint(max(particle.PositionAge.w, 0.0) * u_Emitter.Look.w) + start) % frames;
	else
		frame = (min(uint(LifeFraction(particle) * float(frames)), frames - 1u) + start) % frames;
	float width = 1.0 / float(columns);
	float height = 1.0 / float(rows);
	float u = float(frame % columns) * width;
	float v = float(frame / columns) * height;
	return vec4(u, v, u + width, v + height);
}
