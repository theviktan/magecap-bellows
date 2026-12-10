#pragma once

#include "Bellows/Math/AABB.h"
#include "Bellows/Renderer/Mesh.h"

#include <glm/glm.hpp>

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace Bellows {

	// A coarse depth image of the biggest opaque things in view, drawn on the CPU, that tells which boxes
	// are hidden behind them. It's conservative: a box is hidden only when every pixel center the GPU
	// could draw it at is covered, nearer, by an occluder's triangles, so leaving out what it hides never
	// changes the picture.
	//
	// Each texel stands for 8 by 8 of the view's pixels and holds which of their centers the occluders
	// cover (as the GPU samples them, with a margin for its rounding) and the farthest depth that covers
	// them. A box counts from its nearest corner over every texel it could touch.
	class OcclusionBuffer
	{
	public:
		static constexpr uint32_t c_TexelSize = 8;
		static constexpr float c_Empty = 2.0f;	// Farther than the far plane: not covered
		// A triangle edge counts a pixel center within 0.01 pixel of it as either side, which covers the
		// GPU snapping corners to its subpixel grid only when a corner moves less than that: half a step
		// of 1/64 pixel (6 bits) or finer. Desktop GPUs snap to 1/256; Vulkan allows 1/16.
		static constexpr uint32_t c_MinSubpixelBits = 6;
		static bool SupportsSubpixelBits(uint32_t bits) { return bits >= c_MinSubpixelBits; }

		// Starts a frame for a view of 'width' by 'height' pixels: 'viewProjection' takes occluders and
		// boxes (in one space) to clip space, with depth 0 at the near plane and 1 at the far plane.
		void Begin(uint32_t width, uint32_t height, const glm::mat4& viewProjection);

		// One occluder's triangles: 'indices' into 'vertices' (offset by 'baseVertex'), moved by 'transform'
		// into the space of the view. Only front faces (counter-clockwise, or clockwise when mirrored) are
		// drawn, as the GPU draws them, unless 'doubleSided'.
		void AddOccluder(std::span<const Vertex> vertices, std::span<const uint32_t> indices, uint32_t baseVertex,
			const glm::mat4& transform, bool mirrored, bool doubleSided);

		// Draws the occluders (on the job system's threads) and builds the depth hierarchy. After this,
		// IsOccluded may be called from any thread.
		void Finish();

		// True when the box (in the view's space) is certainly behind the occluders.
		bool IsOccluded(const AABB& box) const;

		uint32_t GetWidth() const { return m_Width; }		// In texels
		uint32_t GetHeight() const { return m_Height; }
		uint32_t GetTriangleCount() const { return static_cast<uint32_t>(m_Triangles.size()); }
		// The farthest depth occluders cover a texel with; c_Empty unless they cover all its pixel centers.
		float GetDepth(uint32_t x, uint32_t y) const { return m_Levels[0][static_cast<size_t>(y) * m_Width + x]; }
	private:
		// A triangle in the view's pixels (x right, y up), wound counter-clockwise, with its depth plane.
		struct Triangle
		{
			double Edges[3][3];		// A x + B y + C: positive inside
			double Margins[3];		// How far inside the whole texel must be to count as covered, in the edge's units
			double SampleMargins[3];	// How far inside a pixel center must be: less than nothing on inner edges
			double DepthAtOrigin, DepthDX, DepthDY;
			float MaxDepth;
			int MinX, MinY, MaxX, MaxY;	// Texels it may touch
		};

		// What the occluders left in one texel: for each pixel center, the farthest depth (over the texel)
		// of the nearest triangle covering it, and the farthest of those.
		struct Texel
		{
			std::array<float, c_TexelSize * c_TexelSize> Samples;
			float Farthest;
		};

		// A triangle of the occluder being added that the GPU draws, before clipping.
		struct KeptTriangle
		{
			glm::dvec4 Clip[3];
			glm::vec3 Position[3];
			bool Counterclockwise;
		};

		// A directed edge between two corners, by their positions (copies of a corner, split for their
		// texture coordinates, say, still join their triangles), and which way its triangle winds.
		struct EdgeKey
		{
			std::array<float, 6> Corners;
			bool Counterclockwise;
			bool operator<(const EdgeKey& other) const;
		};

		void AddClipTriangle(const glm::dvec4& a, const glm::dvec4& b, const glm::dvec4& c, const bool interior[3]);
		void Rasterize(const Triangle& triangle, int firstRow, int lastRow);
	private:
		uint32_t m_ViewWidth = 0;
		uint32_t m_ViewHeight = 0;
		uint32_t m_Width = 0;
		uint32_t m_Height = 0;
		glm::dmat4 m_ViewProjection { 1.0 };
		std::vector<Triangle> m_Triangles;
		std::vector<KeptTriangle> m_Kept;		// Scratch space for AddOccluder
		std::vector<EdgeKey> m_Edges;
		std::vector<Texel> m_Texels;
		std::vector<std::vector<float>> m_Levels;	// [0] the texels' depths; each next level the farthest of 2x2
		std::vector<glm::uvec2> m_LevelSizes;
	};

}
