// A mesh's UV maps after its first (Mesh::GetExtraUVMaps) and its point colors (Mesh::GetColors), set 3 of
// every mesh pass. The vertex shaders hand all eight maps on, two to a vec4; a map the mesh doesn't have
// repeats the first, so a texture set to it reads the first map, as glTF asks.

#ifndef BELLOWS_MESH_UV_MAPS_GLSL
#define BELLOWS_MESH_UV_MAPS_GLSL

// The maps a vertex shader passes on after the first: UV maps 1 to 7 and one spare, two per vec4.
#define UV_MAP_VECTORS 4

layout(set = 3, binding = 0, std430) readonly buffer MeshUVMapsBuffer
{
	uvec2 Header;	// x = maps after the first; y = 1 + where the colors start in UV, or 0 for none
	vec2 UV[];		// vertex by vertex: UV[vertex * x + map - 1]; then each color as two: rg, ba
} u_MeshUVMaps;

// gl_VertexIndex counts from the start of the mesh's vertex buffer: submesh draws pass their base vertex
// as the vertex offset, which Vulkan adds in.
void LoadUVMaps(vec2 firstUV, out vec4 maps[UV_MAP_VECTORS])
{
	uint count = u_MeshUVMaps.Header.x;
	uint first = uint(gl_VertexIndex) * count;
	vec2 uv[UV_MAP_VECTORS * 2];
	for (uint i = 0u; i < UV_MAP_VECTORS * 2u; i++)
		uv[i] = i < count ? u_MeshUVMaps.UV[first + i] : firstUV;
	for (uint i = 0u; i < UV_MAP_VECTORS; i++)
		maps[i] = vec4(uv[i * 2u], uv[i * 2u + 1u]);
}

// The vertex's point color (linear RGBA), which multiplies the material's color; white without colors.
vec4 LoadColor()
{
	uint start = u_MeshUVMaps.Header.y;
	if (start == 0u)
		return vec4(1.0);
	uint index = start - 1u + uint(gl_VertexIndex) * 2u;
	return vec4(u_MeshUVMaps.UV[index], u_MeshUVMaps.UV[index + 1u]);
}

#endif
