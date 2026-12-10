#include "bwpch.h"
#include "Bellows/Renderer/OcclusionBuffer.h"

#include "Bellows/Core/JobSystem.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace Bellows {

	void OcclusionBuffer::Begin(uint32_t width, uint32_t height, const glm::mat4& viewProjection)
	{
		m_ViewWidth = std::max(width, 1u);
		m_ViewHeight = std::max(height, 1u);
		m_Width = (m_ViewWidth + c_TexelSize - 1) / c_TexelSize;
		m_Height = (m_ViewHeight + c_TexelSize - 1) / c_TexelSize;
		m_ViewProjection = glm::dmat4(viewProjection);
		m_Triangles.clear();

		// Texels past the view's right or top edge have pixel centers that don't exist; they count as
		// covered, as no one can see anything there.
		Texel empty;
		empty.Samples.fill(c_Empty);
		empty.Farthest = c_Empty;
		m_Texels.assign(static_cast<size_t>(m_Width) * m_Height, empty);
		const uint32_t lastColumnPixels = m_ViewWidth - (m_Width - 1) * c_TexelSize;
		const uint32_t lastRowPixels = m_ViewHeight - (m_Height - 1) * c_TexelSize;
		uint64_t missingColumns = 0;
		uint64_t missingRows = 0;
		for (uint32_t i = 0; i < c_TexelSize; i++)
		{
			for (uint32_t j = 0; j < c_TexelSize; j++)
			{
				if (i >= lastColumnPixels)
					missingColumns |= uint64_t(1) << (j * c_TexelSize + i);
				if (i >= lastRowPixels)
					missingRows |= uint64_t(1) << (i * c_TexelSize + j);
			}
		}
		const auto markMissing = [](Texel& texel, uint64_t missing)
		{
			for (uint32_t sample = 0; sample < c_TexelSize * c_TexelSize; sample++)
			{
				if (missing & (uint64_t(1) << sample))
					texel.Samples[sample] = 0.0f;
			}
		};
		for (uint32_t y = 0; y < m_Height; y++)
			markMissing(m_Texels[static_cast<size_t>(y) * m_Width + m_Width - 1], missingColumns);
		for (uint32_t x = 0; x < m_Width; x++)
			markMissing(m_Texels[static_cast<size_t>(m_Height - 1) * m_Width + x], missingRows);

		m_LevelSizes.clear();
		glm::uvec2 size(m_Width, m_Height);
		for (;;)
		{
			m_LevelSizes.push_back(size);
			if (size.x == 1 && size.y == 1)
				break;
			size = glm::uvec2((size.x + 1) / 2, (size.y + 1) / 2);
		}
		m_Levels.resize(m_LevelSizes.size());
		for (size_t level = 0; level < m_Levels.size(); level++)
			m_Levels[level].assign(static_cast<size_t>(m_LevelSizes[level].x) * m_LevelSizes[level].y, c_Empty);
	}

	bool OcclusionBuffer::EdgeKey::operator<(const EdgeKey& other) const
	{
		return Corners != other.Corners ? Corners < other.Corners : Counterclockwise < other.Counterclockwise;
	}

	namespace {

		template<typename Key>
		Key MakeEdgeKey(const glm::vec3& from, const glm::vec3& to, bool counterclockwise)
		{
			return { { from.x, from.y, from.z, to.x, to.y, to.z }, counterclockwise };
		}

	}

	void OcclusionBuffer::AddOccluder(std::span<const Vertex> vertices, std::span<const uint32_t> indices, uint32_t baseVertex,
		const glm::mat4& transform, bool mirrored, bool doubleSided)
	{
		// The triangles the GPU draws: front faces, unless two-sided. Facing comes from the corners'
		// homogeneous coordinates, which says it right for a triangle reaching behind the camera too.
		std::vector<KeptTriangle>& kept = m_Kept;
		kept.clear();
		const glm::dmat4 toClip = m_ViewProjection * glm::dmat4(transform);
		for (size_t i = 0; i + 2 < indices.size(); i += 3)
		{
			KeptTriangle triangle;
			bool valid = true;
			for (int corner = 0; corner < 3 && valid; corner++)
			{
				const size_t index = static_cast<size_t>(indices[i + corner]) + baseVertex;
				valid = index < vertices.size();
				if (!valid)
					break;
				triangle.Position[corner] = vertices[index].Position;
				triangle.Clip[corner] = toClip * glm::dvec4(glm::dvec3(triangle.Position[corner]), 1.0);
			}
			if (!valid)
				continue;
			const glm::dmat3 homogeneous(
				glm::dvec3(triangle.Clip[0].x, triangle.Clip[0].y, triangle.Clip[0].w),
				glm::dvec3(triangle.Clip[1].x, triangle.Clip[1].y, triangle.Clip[1].w),
				glm::dvec3(triangle.Clip[2].x, triangle.Clip[2].y, triangle.Clip[2].w));
			const double orientation = glm::determinant(homogeneous);
			if (orientation == 0.0 || !std::isfinite(orientation))
				continue;
			triangle.Counterclockwise = orientation > 0.0;
			if (triangle.Counterclockwise == mirrored && !doubleSided)
				continue;
			kept.push_back(triangle);
		}

		// An edge two drawn triangles share (wound the same way, so met from opposite sides) is inside the
		// occluder: a pixel center on it is drawn by one of them, so neither needs it clear of the edge.
		std::vector<EdgeKey>& sharedEdges = m_Edges;
		sharedEdges.clear();
		for (const KeptTriangle& triangle : kept)
		{
			for (int edge = 0; edge < 3; edge++)
				sharedEdges.push_back(MakeEdgeKey<EdgeKey>(triangle.Position[edge], triangle.Position[(edge + 1) % 3], triangle.Counterclockwise));
		}
		std::sort(sharedEdges.begin(), sharedEdges.end());

		for (const KeptTriangle& triangle : kept)
		{
			bool interior[3];
			for (int edge = 0; edge < 3; edge++)
			{
				interior[edge] = std::binary_search(sharedEdges.begin(), sharedEdges.end(),
					MakeEdgeKey<EdgeKey>(triangle.Position[(edge + 1) % 3], triangle.Position[edge], triangle.Counterclockwise));
			}

			// Clipped against the near plane (z >= 0 in clip space), as the GPU clips it: a triangle
			// reaching behind the camera still hides what is behind its part in front. Each corner of the
			// piece left keeps whether the edge from it to the next is inside the occluder; the cut along
			// the near plane isn't.
			glm::dvec4 polygon[4];
			bool polygonInterior[4];
			int count = 0;
			for (int corner = 0; corner < 3; corner++)
			{
				const glm::dvec4& from = triangle.Clip[corner];
				const glm::dvec4& to = triangle.Clip[(corner + 1) % 3];
				const bool fromInside = from.z >= 0.0;
				const bool toInside = to.z >= 0.0;
				if (fromInside)
				{
					polygon[count] = from;
					polygonInterior[count++] = interior[corner];
				}
				if (fromInside != toInside)
				{
					polygon[count] = from + (to - from) * (from.z / (from.z - to.z));
					polygonInterior[count++] = fromInside ? false : interior[corner];
				}
			}
			// A fan from the first corner; its inner diagonals are shared by the pieces beside them.
			for (int corner = 1; corner + 1 < count; corner++)
			{
				const bool edges[3] = { corner == 1 ? polygonInterior[0] : true, polygonInterior[corner],
					corner + 2 == count ? polygonInterior[count - 1] : true };
				AddClipTriangle(polygon[0], polygon[corner], polygon[corner + 1], edges);
			}
		}
	}

	void OcclusionBuffer::AddClipTriangle(const glm::dvec4& a, const glm::dvec4& b, const glm::dvec4& c, const bool interior[3])
	{
		// In front of the near plane w is positive (perspective) or 1 (orthographic).
		if (a.w <= 0.0 || b.w <= 0.0 || c.w <= 0.0)
			return;
		const auto toPixels = [this](const glm::dvec4& clip)
		{
			return glm::dvec3((clip.x / clip.w * 0.5 + 0.5) * m_ViewWidth, (clip.y / clip.w * 0.5 + 0.5) * m_ViewHeight, clip.z / clip.w);
		};
		glm::dvec3 p0 = toPixels(a);
		glm::dvec3 p1 = toPixels(b);
		glm::dvec3 p2 = toPixels(c);

		double area = (p1.x - p0.x) * (p2.y - p0.y) - (p2.x - p0.x) * (p1.y - p0.y);
		if (!std::isfinite(area) || area == 0.0)
			return;
		// Turned to wind counter-clockwise; the edges then run the other way round.
		bool edgeInterior[3] = { interior[0], interior[1], interior[2] };
		if (area < 0.0)
		{
			std::swap(p1, p2);
			area = -area;
			edgeInterior[0] = interior[2];
			edgeInterior[2] = interior[0];
		}

		Triangle triangle;
		const glm::dvec3* corners[3] = { &p0, &p1, &p2 };
		for (int edge = 0; edge < 3; edge++)
		{
			const glm::dvec3& from = *corners[edge];
			const glm::dvec3& to = *corners[(edge + 1) % 3];
			double* line = triangle.Edges[edge];
			line[0] = -(to.y - from.y);
			line[1] = to.x - from.x;
			line[2] = -(line[0] * from.x + line[1] * from.y);
			// The GPU snaps corners to its subpixel grid (1/256 of a pixel on desktop GPUs; occlusion culling
			// is off on GPUs coarser than c_MinSubpixelBits), so a center this close to an outer edge might
			// fall either way; one that close to an inner edge is drawn by this triangle or
			// the one beside it.
			triangle.Margins[edge] = 0.01 * std::sqrt(line[0] * line[0] + line[1] * line[1]);
			triangle.SampleMargins[edge] = edgeInterior[edge] ? -triangle.Margins[edge] : triangle.Margins[edge];
		}

		// Depth is a plane over the pixels: z = z0 + dzdx (x - x0) + dzdy (y - y0).
		const glm::dvec3 e1 = p1 - p0;
		const glm::dvec3 e2 = p2 - p0;
		triangle.DepthDX = (e1.z * e2.y - e2.z * e1.y) / area;
		triangle.DepthDY = (e2.z * e1.x - e1.z * e2.x) / area;
		triangle.DepthAtOrigin = p0.z - triangle.DepthDX * p0.x - triangle.DepthDY * p0.y;
		triangle.MaxDepth = static_cast<float>(std::max({ p0.z, p1.z, p2.z }));
		if (triangle.MaxDepth >= 1.0f && std::min({ p0.z, p1.z, p2.z }) >= 1.0)
			return;

		const double minX = std::min({ p0.x, p1.x, p2.x });
		const double maxX = std::max({ p0.x, p1.x, p2.x });
		const double minY = std::min({ p0.y, p1.y, p2.y });
		const double maxY = std::max({ p0.y, p1.y, p2.y });
		if (maxX < 0.0 || maxY < 0.0 || minX > m_ViewWidth || minY > m_ViewHeight)
			return;
		const double texelSize = c_TexelSize;
		triangle.MinX = static_cast<int>(std::max(std::floor(minX / texelSize), 0.0));
		triangle.MinY = static_cast<int>(std::max(std::floor(minY / texelSize), 0.0));
		triangle.MaxX = static_cast<int>(std::min(std::floor(maxX / texelSize), static_cast<double>(m_Width) - 1.0));
		triangle.MaxY = static_cast<int>(std::min(std::floor(maxY / texelSize), static_cast<double>(m_Height) - 1.0));
		m_Triangles.push_back(triangle);
	}

	void OcclusionBuffer::Rasterize(const Triangle& triangle, int firstRow, int lastRow)
	{
		const double size = c_TexelSize;
		// The plane's farthest value over a texel: at its center plus half a texel along each axis.
		const double depthSlack = 0.5 * size * (std::abs(triangle.DepthDX) + std::abs(triangle.DepthDY));
		for (int y = std::max(triangle.MinY, firstRow); y <= std::min(triangle.MaxY, lastRow); y++)
		{
			for (int x = triangle.MinX; x <= triangle.MaxX; x++)
			{
				const double left = x * size;
				const double bottom = y * size;
				// Each edge's least and greatest value over the texel's square.
				bool whole = true;
				bool none = false;
				for (int edge = 0; edge < 3; edge++)
				{
					const double* line = triangle.Edges[edge];
					const double atCorner = line[0] * left + line[1] * bottom + line[2];
					const double low = atCorner + std::min(line[0], 0.0) * size + std::min(line[1], 0.0) * size;
					const double high = atCorner + std::max(line[0], 0.0) * size + std::max(line[1], 0.0) * size;
					whole = whole && low > triangle.Margins[edge];
					none = none || high <= triangle.SampleMargins[edge];
				}
				if (none)
					continue;

				const double centerDepth = triangle.DepthAtOrigin + triangle.DepthDX * (left + 0.5 * size) + triangle.DepthDY * (bottom + 0.5 * size);
				const float depth = std::min(static_cast<float>(centerDepth + depthSlack), triangle.MaxDepth);
				Texel& texel = m_Texels[static_cast<size_t>(y) * m_Width + x];
				// Something nearer covers all of it already: this triangle can't make any of it nearer.
				if (depth >= texel.Farthest)
					continue;
				if (whole)
				{
					for (float& sample : texel.Samples)
						sample = std::min(sample, depth);
					texel.Farthest = *std::max_element(texel.Samples.begin(), texel.Samples.end());
					continue;
				}

				// The pixel centers inside, as the GPU would test them: along each row of centers an edge
				// keeps a run of them, found from where the edge crosses the row.
				uint64_t covered = ~uint64_t(0);
				for (int edge = 0; edge < 3 && covered; edge++)
				{
					const double* line = triangle.Edges[edge];
					uint64_t inside = 0;
					for (uint32_t sy = 0; sy < c_TexelSize; sy++)
					{
						// Value at the row's first center, and the step from one center to the next.
						const double first = line[0] * (left + 0.5) + line[1] * (bottom + sy + 0.5) + line[2] - triangle.SampleMargins[edge];
						uint64_t row = 0;
						if (line[0] == 0.0)
							row = first > 0.0 ? 0xFF : 0x00;
						else
						{
							// Centers sx with first + A sx > 0.
							const double crossing = -first / line[0];
							if (line[0] > 0.0)
							{
								const double from = std::floor(crossing) + 1.0;
								const int start = static_cast<int>(std::clamp(from, 0.0, 8.0));
								row = start >= 8 ? 0x00 : (0xFFu << start) & 0xFFu;
							}
							else
							{
								const double to = std::ceil(crossing) - 1.0;
								const int end = static_cast<int>(std::clamp(to, -1.0, 7.0));
								row = end < 0 ? 0x00 : (0xFFu >> (7 - end));
							}
						}
						inside |= row << (sy * c_TexelSize);
					}
					covered &= inside;
				}
				if (covered)
				{
					for (uint32_t sample = 0; sample < c_TexelSize * c_TexelSize; sample++)
					{
						if (covered & (uint64_t(1) << sample))
							texel.Samples[sample] = std::min(texel.Samples[sample], depth);
					}
					texel.Farthest = *std::max_element(texel.Samples.begin(), texel.Samples.end());
				}
			}
		}
	}

	void OcclusionBuffer::Finish()
	{
		// Bands of rows, one job each: every band draws all the triangles that reach it.
		const int bands = static_cast<int>(std::min<uint32_t>(m_Height, 4 * (JobSystem::GetWorkerCount() + 1)));
		const int rowsPerBand = (static_cast<int>(m_Height) + bands - 1) / bands;
		JobSystem::ParallelFor(static_cast<size_t>(bands), 1, [&](size_t begin, size_t end)
		{
			for (size_t band = begin; band < end; band++)
			{
				const int firstRow = static_cast<int>(band) * rowsPerBand;
				const int lastRow = std::min(firstRow + rowsPerBand, static_cast<int>(m_Height)) - 1;
				for (const Triangle& triangle : m_Triangles)
				{
					if (triangle.MaxY >= firstRow && triangle.MinY <= lastRow)
						Rasterize(triangle, firstRow, lastRow);
				}
			}
		});

		std::vector<float>& depths = m_Levels[0];
		for (size_t i = 0; i < m_Texels.size(); i++)
			depths[i] = m_Texels[i].Farthest;

		for (size_t level = 1; level < m_Levels.size(); level++)
		{
			const glm::uvec2 below = m_LevelSizes[level - 1];
			const glm::uvec2 size = m_LevelSizes[level];
			const std::vector<float>& source = m_Levels[level - 1];
			std::vector<float>& target = m_Levels[level];
			for (uint32_t y = 0; y < size.y; y++)
			{
				for (uint32_t x = 0; x < size.x; x++)
				{
					float farthest = 0.0f;
					for (uint32_t sy = 2 * y; sy < std::min(2 * y + 2, below.y); sy++)
					{
						for (uint32_t sx = 2 * x; sx < std::min(2 * x + 2, below.x); sx++)
							farthest = std::max(farthest, source[static_cast<size_t>(sy) * below.x + sx]);
					}
					target[static_cast<size_t>(y) * size.x + x] = farthest;
				}
			}
		}
	}

	bool OcclusionBuffer::IsOccluded(const AABB& box) const
	{
		if (m_Triangles.empty() || !box.IsValid())
			return false;

		glm::dvec2 minPixel(std::numeric_limits<double>::max());
		glm::dvec2 maxPixel(std::numeric_limits<double>::lowest());
		double nearest = std::numeric_limits<double>::max();
		for (int corner = 0; corner < 8; corner++)
		{
			const glm::dvec3 point((corner & 1) ? box.Max.x : box.Min.x, (corner & 2) ? box.Max.y : box.Min.y, (corner & 4) ? box.Max.z : box.Min.z);
			const glm::dvec4 clip = m_ViewProjection * glm::dvec4(point, 1.0);
			// A box reaching the near plane is too close to say.
			if (clip.z < 0.0 || clip.w <= 0.0)
				return false;
			const glm::dvec2 pixel((clip.x / clip.w * 0.5 + 0.5) * m_ViewWidth, (clip.y / clip.w * 0.5 + 0.5) * m_ViewHeight);
			minPixel = glm::min(minPixel, pixel);
			maxPixel = glm::max(maxPixel, pixel);
			nearest = std::min(nearest, clip.z / clip.w);
		}
		// Off the view entirely: that's for the frustum to say. Otherwise every texel it could touch counts;
		// the part off the view isn't seen anyway.
		if (maxPixel.x < 0.0 || maxPixel.y < 0.0 || minPixel.x > m_ViewWidth || minPixel.y > m_ViewHeight)
			return false;
		const double texelSize = c_TexelSize;
		const int x0 = static_cast<int>(std::clamp(std::floor(minPixel.x / texelSize), 0.0, m_Width - 1.0));
		const int y0 = static_cast<int>(std::clamp(std::floor(minPixel.y / texelSize), 0.0, m_Height - 1.0));
		const int x1 = static_cast<int>(std::clamp(std::floor(maxPixel.x / texelSize), 0.0, m_Width - 1.0));
		const int y1 = static_cast<int>(std::clamp(std::floor(maxPixel.y / texelSize), 0.0, m_Height - 1.0));

		// The box must be behind by more than the GPU's rounding of depths (a few steps of a float).
		float limit = static_cast<float>(nearest);
		for (int step = 0; step < 8; step++)
			limit = std::nextafter(limit, 0.0f);

		// A level where the box spans a few texels; each holds the farthest of the texels under it.
		size_t level = 0;
		while (level + 1 < m_Levels.size() && std::max((x1 >> level) - (x0 >> level), (y1 >> level) - (y0 >> level)) > 3)
			level++;
		const uint32_t levelWidth = m_LevelSizes[level].x;
		const std::vector<float>& depths = m_Levels[level];
		for (int y = y0 >> level; y <= (y1 >> level); y++)
		{
			for (int x = x0 >> level; x <= (x1 >> level); x++)
			{
				if (depths[static_cast<size_t>(y) * levelWidth + x] >= limit)
					return false;
			}
		}
		return true;
	}

}
