#include "bwpch.h"
#include "Bellows/Scene/PathCurve.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace Bellows {

	namespace {

		glm::vec3 Bezier(const PathCurve::Segment& s, float t)
		{
			const float u = 1.0f - t;
			return u * u * u * s.P0 + 3.0f * u * u * t * s.P1 + 3.0f * u * t * t * s.P2 + t * t * t * s.P3;
		}

		glm::vec3 BezierDerivative(const PathCurve::Segment& s, float t)
		{
			const float u = 1.0f - t;
			return 3.0f * u * u * (s.P1 - s.P0) + 6.0f * u * t * (s.P2 - s.P1) + 3.0f * t * t * (s.P3 - s.P2);
		}

		bool IsFinite(const glm::vec3& v)
		{
			return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
		}

	}

	void PathCurve::GetSmoothHandles(const std::vector<PathPoint>& points, bool closed, size_t index,
		glm::vec3& inHandle, glm::vec3& outHandle)
	{
		inHandle = outHandle = glm::vec3(0.0f);
		const size_t count = std::min(points.size(), c_MaxPoints);
		if (index >= count)
			return;
		const PathPoint& point = points[index];
		if (point.Mode == PathPointMode::Bezier)
		{
			inHandle = point.InHandle;
			outHandle = point.OutHandle;
			return;
		}
		if (count < 2)
			return;

		const bool hasPrevious = closed || index > 0;
		const bool hasNext = closed || index + 1 < count;
		const glm::vec3 p = point.Position;
		const glm::vec3 previous = points[(index + count - 1) % count].Position;
		const glm::vec3 next = points[(index + 1) % count].Position;

		if (hasPrevious && hasNext)
		{
			// Catmull-Rom's tangent, with each handle a third of the distance to its own neighbor, so
			// unevenly spaced points don't make the curve overshoot.
			glm::vec3 tangent = next - previous;
			const float tangentLength = glm::length(tangent);
			if (tangentLength < 1e-6f)
			{
				tangent = next - p;
				const float l = glm::length(tangent);
				if (l < 1e-6f)
					return;
				tangent /= l;
			}
			else
				tangent /= tangentLength;
			outHandle = tangent * (glm::length(next - p) / 3.0f);
			inHandle = -tangent * (glm::length(p - previous) / 3.0f);
		}
		else if (hasNext)
		{
			outHandle = (next - p) / 3.0f;
			inHandle = -outHandle;
		}
		else
		{
			inHandle = (previous - p) / 3.0f;
			outHandle = -inHandle;
		}
	}

	void PathCurve::Build(const std::vector<PathPoint>& points, bool closed)
	{
		m_Segments.clear();
		m_Lengths.clear();
		const size_t count = std::min(points.size(), c_MaxPoints);
		m_Closed = closed && count >= 2;
		m_SinglePoint = count > 0 && IsFinite(points[0].Position) ? points[0].Position : glm::vec3(0.0f);
		if (count < 2)
			return;

		std::vector<glm::vec3> ins(count), outs(count), positions(count);
		for (size_t i = 0; i < count; i++)
		{
			positions[i] = IsFinite(points[i].Position) ? points[i].Position : glm::vec3(0.0f);
			GetSmoothHandles(points, closed, i, ins[i], outs[i]);
			if (!IsFinite(ins[i])) ins[i] = glm::vec3(0.0f);
			if (!IsFinite(outs[i])) outs[i] = glm::vec3(0.0f);
		}

		const size_t segmentCount = m_Closed ? count : count - 1;
		m_Segments.reserve(segmentCount);
		for (size_t i = 0; i < segmentCount; i++)
		{
			const size_t j = (i + 1) % count;
			m_Segments.push_back({ positions[i], positions[i] + outs[i], positions[j] + ins[j], positions[j] });
		}

		m_Lengths.reserve(segmentCount * c_SamplesPerSegment + 1);
		m_Lengths.push_back(0.0f);
		float total = 0.0f;
		for (const Segment& segment : m_Segments)
		{
			glm::vec3 previous = segment.P0;
			for (uint32_t k = 1; k <= c_SamplesPerSegment; k++)
			{
				const glm::vec3 p = Bezier(segment, float(k) / float(c_SamplesPerSegment));
				total += glm::length(p - previous);
				m_Lengths.push_back(total);
				previous = p;
			}
		}
	}

	glm::vec3 PathCurve::Evaluate(size_t segment, float t) const
	{
		if (m_Segments.empty())
			return m_SinglePoint;
		segment = std::min(segment, m_Segments.size() - 1);
		return Bezier(m_Segments[segment], std::clamp(t, 0.0f, 1.0f));
	}

	float PathCurve::WrapDistance(float distance) const
	{
		const float length = GetLength();
		if (!std::isfinite(distance) || length <= 0.0f)
			return 0.0f;
		if (m_Closed)
		{
			distance = std::fmod(distance, length);
			if (distance < 0.0f)
				distance += length;
			return distance;
		}
		return std::clamp(distance, 0.0f, length);
	}

	PathSample PathCurve::SampleAtDistance(float distance) const
	{
		PathSample sample;
		if (m_Segments.empty())
		{
			sample.Position = m_SinglePoint;
			return sample;
		}
		distance = WrapDistance(distance);
		sample.Distance = distance;

		// The sample span holding this distance, then the fraction along it.
		const auto it = std::upper_bound(m_Lengths.begin(), m_Lengths.end(), distance);
		size_t k = size_t(std::max<ptrdiff_t>(it - m_Lengths.begin(), 1)) - 1;
		k = std::min(k, m_Lengths.size() - 2);
		const float spanLength = m_Lengths[k + 1] - m_Lengths[k];
		const float fraction = spanLength > 0.0f ? std::clamp((distance - m_Lengths[k]) / spanLength, 0.0f, 1.0f) : 0.0f;

		const size_t segment = k / c_SamplesPerSegment;
		const float t = (float(k % c_SamplesPerSegment) + fraction) / float(c_SamplesPerSegment);
		const Segment& s = m_Segments[segment];
		sample.Position = Bezier(s, t);

		glm::vec3 direction = BezierDerivative(s, t);
		float directionLength = glm::length(direction);
		if (directionLength < 1e-6f)
		{
			// A handle sits on its point, so the curve's derivative is zero at the end: use the chord.
			direction = s.P3 - s.P0;
			directionLength = glm::length(direction);
		}
		if (directionLength >= 1e-6f && std::isfinite(directionLength))
			sample.Direction = direction / directionLength;
		return sample;
	}

	float PathCurve::GetNearestDistance(const glm::vec3& position) const
	{
		if (m_Segments.empty() || !IsFinite(position))
			return 0.0f;

		float bestDistanceSquared = std::numeric_limits<float>::max();
		float best = 0.0f;
		for (size_t segment = 0; segment < m_Segments.size(); segment++)
		{
			glm::vec3 a = m_Segments[segment].P0;
			for (uint32_t k = 1; k <= c_SamplesPerSegment; k++)
			{
				const size_t index = segment * c_SamplesPerSegment + k;
				const glm::vec3 b = Bezier(m_Segments[segment], float(k) / float(c_SamplesPerSegment));
				const glm::vec3 ab = b - a;
				const float abLengthSquared = glm::dot(ab, ab);
				const float f = abLengthSquared > 0.0f ? std::clamp(glm::dot(position - a, ab) / abLengthSquared, 0.0f, 1.0f) : 0.0f;
				const glm::vec3 offset = position - (a + ab * f);
				const float distanceSquared = glm::dot(offset, offset);
				if (distanceSquared < bestDistanceSquared)
				{
					bestDistanceSquared = distanceSquared;
					best = m_Lengths[index - 1] + f * (m_Lengths[index] - m_Lengths[index - 1]);
				}
				a = b;
			}
		}
		return best;
	}

	float PathCurve::GetPointDistance(size_t index) const
	{
		if (m_Segments.empty())
			return 0.0f;
		const size_t sample = std::min(index, m_Segments.size()) * c_SamplesPerSegment;
		return m_Lengths[std::min(sample, m_Lengths.size() - 1)];
	}

}
