#pragma once

#include "Bellows/Renderer/Mesh.h"
#include "Bellows/Scene/Components.h"
#include "Bellows/Scene/PathCurve.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace Bellows {

	// The geometry of a Path Mesh, in the path entity's own space, before it becomes a Mesh. Empty with
	// Error saying why when there's nothing to build.
	struct PathMeshData
	{
		std::vector<Vertex> Vertices;
		std::vector<uint32_t> Indices;
		std::vector<Submesh> Submeshes;		// Bend: one per submesh of the model; Extrude: one
		std::string Error;
	};

	// Where a cross-section sits along a path: forward along the curve, right across it, and up toward
	// the path entity's up (+Y), tilting only as much as the curve climbs.
	struct PathFrame
	{
		glm::vec3 Position { 0.0f };
		glm::vec3 Forward { 0.0f, 0.0f, -1.0f };
		glm::vec3 Right { 1.0f, 0.0f, 0.0f };
		glm::vec3 Up { 0.0f, 1.0f, 0.0f };
	};

	// One point of a cross-section: across (x) and up (y) from the path, the way its surface faces, and
	// how far around the cross-section it is (0 to 1, the texture's U).
	struct PathProfileVertex
	{
		glm::vec2 Position { 0.0f };
		glm::vec2 Normal { 0.0f, 1.0f };
		float U = 0.0f;
	};

	// A cross-section: its points and the pieces between them (a smooth tube shares points between
	// pieces; hard edges give each piece its own two).
	struct PathProfile
	{
		std::vector<PathProfileVertex> Vertices;
		std::vector<std::pair<uint32_t, uint32_t>> Segments;
	};

	// Builds what a Path Mesh draws. Pure geometry with no scene or GPU, so the tests check it directly.
	namespace PathMeshBuilder {

		PathFrame FrameAt(const PathCurve& curve, float distance);
		// Distances along the path for the cross-sections: at most 'spacing' apart, and at every point,
		// so a Bezier corner stays sharp.
		std::vector<float> SampleDistances(const PathCurve& curve, float spacing);
		PathProfile MakeProfile(const PathMeshSettings& settings);

		PathMeshData Extrude(const PathCurve& curve, const PathMeshSettings& settings);
		// The model repeated end to end along the path, a whole number of times (stretched a little to fit),
		// its forward (-Z) along the path, X across and Y up.
		PathMeshData Bend(const PathCurve& curve, const PathMeshSettings& settings, const Mesh& model);

		// What the settings build: Extrude, or Bend with 'model' (an error without one).
		PathMeshData Build(const PathCurve& curve, const PathMeshSettings& settings, const Mesh* model);

	}

}
