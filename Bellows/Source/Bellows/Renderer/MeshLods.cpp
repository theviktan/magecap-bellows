#include "bwpch.h"
#include "Bellows/Renderer/MeshLods.h"

#include <meshoptimizer.h>

#include <algorithm>
#include <cmath>

namespace Bellows::MeshLods {

	namespace {

		// How much a change of normal (shading) and of texture coordinates (the image sliding over the
		// surface) weighs against a change of position, all relative to the part's size.
		constexpr float c_AttributeWeights[5] = { 0.5f, 0.5f, 0.5f, 0.5f, 0.5f };
		constexpr size_t c_AttributeCount = 5;

	}

	void Generate(const std::vector<Vertex>& vertices, std::vector<uint32_t>& indices, std::vector<Submesh>& submeshes)
	{
		for (Submesh& submesh : submeshes)
		{
			submesh.Lods.clear();
			if (submesh.Skinned || submesh.IndexCount / 3 < c_MinTriangles || submesh.BaseVertex + submesh.VertexCount > vertices.size()
				|| static_cast<size_t>(submesh.BaseIndex) + submesh.IndexCount > indices.size())
				continue;

			const float* positions = &vertices[submesh.BaseVertex].Position.x;
			// Normal and texture coordinates side by side, as the simplifier reads them.
			std::vector<float> attributes;
			attributes.reserve(static_cast<size_t>(submesh.VertexCount) * c_AttributeCount);
			for (uint32_t i = 0; i < submesh.VertexCount; i++)
			{
				const Vertex& vertex = vertices[submesh.BaseVertex + i];
				attributes.insert(attributes.end(), { vertex.Normal.x, vertex.Normal.y, vertex.Normal.z, vertex.TexCoord.x, vertex.TexCoord.y });
			}
			const std::vector<uint32_t> source(indices.begin() + submesh.BaseIndex, indices.begin() + submesh.BaseIndex + submesh.IndexCount);
			// Errors come back relative to the part's size (shading changes counted in); this turns them into its own units.
			const float scale = meshopt_simplifyScale(positions, submesh.VertexCount, sizeof(Vertex));
			size_t previousCount = source.size();
			std::vector<uint32_t> simplified(source.size());
			for (uint32_t level = 0; level < c_MaxLevels; level++)
			{
				// Each level starts again from the full detail, for the best result at its size.
				const size_t target = (previousCount / 2) / 3 * 3;
				float error = 0.0f;
				// Shading and texturing count too: a simpler part whose outline holds but whose highlights or
				// image move looks different.
				const size_t count = meshopt_simplifyWithAttributes(simplified.data(), source.data(), source.size(), positions, submesh.VertexCount,
					sizeof(Vertex), attributes.data(), c_AttributeCount * sizeof(float), c_AttributeWeights, c_AttributeCount, nullptr, target, 0.05f, 0, &error);
				// Stop when it no longer gets much simpler (the shape would have to break).
				if (count == 0 || count > previousCount * 3 / 4)
					break;
				SubmeshLod lod;
				lod.BaseIndex = static_cast<uint32_t>(indices.size());
				lod.IndexCount = static_cast<uint32_t>(count);
				lod.Error = error * scale;
				indices.insert(indices.end(), simplified.begin(), simplified.begin() + static_cast<std::ptrdiff_t>(count));
				submesh.Lods.push_back(lod);
				previousCount = count;
				if (count / 3 < c_MinTriangles / 4)
					break;
			}
		}
	}

	uint32_t Select(const Submesh& submesh, float scale, float distance, float pixelsPerMeter)
	{
		uint32_t chosen = 0;
		const float pixelsPerUnit = scale * pixelsPerMeter / std::max(distance, 1e-3f);
		for (uint32_t i = 0; i < submesh.Lods.size(); i++)
		{
			if (submesh.Lods[i].Error * pixelsPerUnit > c_MaxPixelError)
				break;
			chosen = i + 1;
		}
		return chosen;
	}

}
