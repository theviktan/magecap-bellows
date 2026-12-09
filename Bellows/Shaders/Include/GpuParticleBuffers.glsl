// The buffers a GPU emitter's compute passes share (GpuParticles.cpp's compute binding layout).

#define GPU_PARTICLE_DATA_BINDING 0
#include "GpuParticles.glsl"

layout(set = 0, binding = 1, std430) buffer Particles { GpuParticle b_Particles[]; };
layout(set = 0, binding = 2, std430) buffer AliveList { uint b_Alive[]; };			// This frame's live particles
layout(set = 0, binding = 3, std430) buffer NextAliveList { uint b_NextAlive[]; };	// The next frame's
layout(set = 0, binding = 4, std430) buffer DeadList { uint b_Dead[]; };				// Free slots
// 0: live particles, 1: free slots, 2: kept so far this step, 3: being sent this step
layout(set = 0, binding = 5, std430) buffer Counters { uint b_Counters[4]; };
// 0-3: the draw's arguments (vertices, instances, first vertex, first instance); 4-6: the next step's dispatch
layout(set = 0, binding = 6, std430) buffer Arguments { uint b_Arguments[8]; };
layout(set = 0, binding = 7, std430) buffer SortKeys { float b_SortKeys[]; };
layout(set = 0, binding = 8, std430) buffer SortIndices { uint b_SortIndices[]; };

layout(push_constant) uniform GpuParticlePass
{
	uvec4 Params;	// Sorting: x: the bitonic step's j, y: its k, z: entries; reset: x 1 = every slot free
	vec4 Camera;	// Sorting: xyz the camera's position in the particles' space
} u_Pass;
