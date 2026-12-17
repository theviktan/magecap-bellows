#pragma once

#include <glm/glm.hpp>

#include <cstdint>
#include <vector>

namespace Bellows {

	// How a path's curve passes a point.
	enum class PathPointMode : uint8_t
	{
		Smooth = 0,	// The curve runs smoothly through it, shaped by its neighbors (Catmull-Rom)
		Bezier,		// Shaped by the point's own handles: exact curves and sharp corners
	};

	// One point of a path, in the path entity's own space. The handles are offsets from Position and
	// are used only in Bezier mode.
	struct PathPoint
	{
		glm::vec3 Position { 0.0f };
		PathPointMode Mode = PathPointMode::Smooth;
		glm::vec3 InHandle { 0.0f };	// Toward the previous point
		glm::vec3 OutHandle { 0.0f };	// Toward the next point

		bool operator==(const PathPoint&) const = default;
	};

	// Where a path is at a distance along it.
	struct PathSample
	{
		glm::vec3 Position { 0.0f };
		glm::vec3 Direction { 0.0f, 0.0f, -1.0f };	// Unit length, the way the path runs
		float Distance = 0.0f;						// Meters from the first point, after wrapping or clamping
	};

	// A path's curve, built from its points: a cubic Bezier segment between each pair of points (and
	// from the last back to the first when closed), measured so it can be walked by distance. Pure
	// math with no scene, so it is tested on its own and shared by the follower, meshes and scripts.
	class PathCurve
	{
	public:
		static constexpr size_t c_MaxPoints = 4096;
		static constexpr uint32_t c_SamplesPerSegment = 32;

		PathCurve() = default;
		PathCurve(const std::vector<PathPoint>& points, bool closed) { Build(points, closed); }

		// Points past c_MaxPoints are ignored. Fewer than two points make a curve of length 0 that sits
		// at the one point there is (or the origin with none).
		void Build(const std::vector<PathPoint>& points, bool closed);

		bool IsClosed() const { return m_Closed; }
		size_t GetSegmentCount() const { return m_Segments.size(); }
		float GetLength() const { return m_Lengths.empty() ? 0.0f : m_Lengths.back(); }

		// A closed path wraps the distance around; an open one clamps it to its ends.
		PathSample SampleAtDistance(float distance) const;
		// Where the curve is at segment 'segment', 't' from 0 to 1 along it.
		glm::vec3 Evaluate(size_t segment, float t) const;
		// The distance along the path of the point on it nearest 'position'.
		float GetNearestDistance(const glm::vec3& position) const;
		// The distance along the path at which point 'index' sits.
		float GetPointDistance(size_t index) const;

		// The four control points of each segment, for drawing it.
		struct Segment { glm::vec3 P0, P1, P2, P3; };
		const std::vector<Segment>& GetSegments() const { return m_Segments; }

		// A smooth point's handles as the curve uses them (Bezier points return their own), so the
		// editor can show them and keep the shape when a point is switched to Bezier.
		static void GetSmoothHandles(const std::vector<PathPoint>& points, bool closed, size_t index,
			glm::vec3& inHandle, glm::vec3& outHandle);

	private:
		float WrapDistance(float distance) const;

	private:
		std::vector<Segment> m_Segments;
		std::vector<float> m_Lengths;		// Cumulative length at each sample: segments * samples + 1 entries
		glm::vec3 m_SinglePoint { 0.0f };
		bool m_Closed = false;
	};

}
