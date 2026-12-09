#pragma once

#include "Bellows/Renderer/Mesh.h"

#include <cstdint>
#include <vector>

// Levels of detail: simpler versions of a model's parts, made once at import with meshoptimizer, drawn
// in place of the full detail when the difference is too small to see from where the camera is.
namespace Bellows::MeshLods {

	constexpr uint32_t c_MinTriangles = 256;	// Parts with fewer triangles are drawn as they are
	constexpr uint32_t c_MaxLevels = 4;
	constexpr float c_MaxPixelError = 1.0f;		// A level is drawn when it strays less than this many pixels

	// Adds simpler index lists for every static submesh with at least c_MinTriangles triangles: each
	// level about half the last one's triangles, until simplifying stops paying. They're appended to
	// 'indices' (relative to the submesh's BaseVertex, as its own) and recorded in its Lods.
	void Generate(const std::vector<Vertex>& vertices, std::vector<uint32_t>& indices, std::vector<Submesh>& submeshes);

	// The level to draw: 0 for full detail, otherwise 1 + the index in submesh.Lods of the simplest level
	// whose error, times 'scale' (the draw's transform), covers at most c_MaxPixelError pixels at
	// 'distance' meters, where a meter one meter away covers 'pixelsPerMeter' pixels (an orthographic view
	// passes distance 1 and its own pixels per meter).
	uint32_t Select(const Submesh& submesh, float scale, float distance, float pixelsPerMeter);

}
