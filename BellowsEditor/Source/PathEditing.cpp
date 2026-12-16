#include "PathEditing.h"

#include "Bellows/Scene/PathSystem.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace Bellows::PathEditing {

	std::optional<glm::vec2> WorldToScreen(const glm::vec3& world, const glm::mat4& viewProjection,
		const glm::vec2& viewportPosition, const glm::vec2& viewportSize)
	{
		const glm::vec4 clip = viewProjection * glm::vec4(world, 1.0f);
		if (!(clip.w > 1e-6f) || !std::isfinite(clip.x) || !std::isfinite(clip.y))
			return std::nullopt;
		const glm::vec2 ndc = glm::vec2(clip) / clip.w;
		// Clip space is Y-up; the screen's Y runs down.
		return viewportPosition + glm::vec2((ndc.x + 1.0f) * 0.5f, (1.0f - ndc.y) * 0.5f) * viewportSize;
	}

	std::optional<size_t> PickPoint(const std::vector<std::optional<glm::vec2>>& screenPoints, const glm::vec2& mouse, float radius)
	{
		std::optional<size_t> best;
		float bestDistance = radius;
		for (size_t i = 0; i < screenPoints.size(); i++)
		{
			if (!screenPoints[i])
				continue;
			const float distance = glm::length(*screenPoints[i] - mouse);
			if (distance <= bestDistance)
			{
				bestDistance = distance;
				best = i;
			}
		}
		return best;
	}

	std::optional<glm::vec3> RayToPlane(const glm::vec3& origin, const glm::vec3& direction, const glm::vec3& planePoint, const glm::vec3& planeNormal)
	{
		const float facing = glm::dot(direction, planeNormal);
		if (std::abs(facing) < 1e-6f || !std::isfinite(facing))
			return std::nullopt;
		const float t = glm::dot(planePoint - origin, planeNormal) / facing;
		if (!(t >= 0.0f) || !std::isfinite(t))
			return std::nullopt;
		return origin + direction * t;
	}

	std::optional<glm::vec3> NewPointPosition(const PathComponent& path, const glm::mat4& pathWorld,
		const glm::vec3& rayOrigin, const glm::vec3& rayDirection, const glm::vec3& planeNormal)
	{
		const glm::vec3 local = path.Points.empty() ? glm::vec3(0.0f) : path.Points.back().Position;
		return RayToPlane(rayOrigin, rayDirection, glm::vec3(pathWorld * glm::vec4(local, 1.0f)), planeNormal);
	}

	std::optional<size_t> AppendPoint(PathComponent& path, const glm::vec3& localPosition)
	{
		if (path.Points.size() >= PathComponent::MaxPoints)
			return std::nullopt;
		path.Points.push_back(PathPoint { localPosition });
		return path.Points.size() - 1;
	}

	std::optional<size_t> InsertPointAfter(PathComponent& path, size_t index)
	{
		std::vector<PathPoint>& points = path.Points;
		if (index >= points.size() || points.size() >= PathComponent::MaxPoints)
			return std::nullopt;

		glm::vec3 position;
		const bool last = index + 1 == points.size();
		if (!last || (path.Closed && points.size() >= 2))
		{
			// Halfway along the curve to the next point, so the new point sits on the line already drawn.
			const PathCurve& curve = PathSystem::GetCurve(path);
			const float from = curve.GetPointDistance(index);
			const float to = last ? curve.GetLength() : curve.GetPointDistance(index + 1);
			position = curve.SampleAtDistance((from + to) * 0.5f).Position;
		}
		else if (points.size() >= 2)
			position = points[index].Position + (points[index].Position - points[index - 1].Position);
		else
			position = points[index].Position + glm::vec3(2.0f, 0.0f, 0.0f);

		points.insert(points.begin() + static_cast<std::ptrdiff_t>(index + 1), PathPoint { position });
		return index + 1;
	}

	bool RemovePoint(PathComponent& path, size_t index)
	{
		if (index >= path.Points.size() || path.Points.size() <= c_MinEditorPoints)
			return false;
		path.Points.erase(path.Points.begin() + static_cast<std::ptrdiff_t>(index));
		return true;
	}

	void SetPointMode(PathComponent& path, size_t index, PathPointMode mode)
	{
		if (index >= path.Points.size() || path.Points[index].Mode == mode)
			return;
		if (mode == PathPointMode::Bezier)
		{
			glm::vec3 in, out;
			PathCurve::GetSmoothHandles(path.Points, path.Closed, index, in, out);
			path.Points[index].InHandle = in;
			path.Points[index].OutHandle = out;
		}
		path.Points[index].Mode = mode;
	}

	size_t SnapPointsToGround(PathComponent& path, const glm::mat4& pathWorld, const std::function<std::optional<float>(float, float)>& groundHeight)
	{
		const glm::mat4 toLocal = glm::inverse(pathWorld);
		size_t moved = 0;
		for (PathPoint& point : path.Points)
		{
			glm::vec3 world = glm::vec3(pathWorld * glm::vec4(point.Position, 1.0f));
			const std::optional<float> height = groundHeight(world.x, world.z);
			if (!height || !std::isfinite(*height) || std::abs(*height - world.y) < 1e-6f)
				continue;
			world.y = *height;
			const glm::vec3 local = glm::vec3(toLocal * glm::vec4(world, 1.0f));
			if (!std::isfinite(local.x) || !std::isfinite(local.y) || !std::isfinite(local.z))
				continue;
			point.Position = local;
			moved++;
		}
		return moved;
	}

	std::vector<glm::vec3> CurvePolyline(const PathCurve& curve, uint32_t samples)
	{
		samples = std::max(samples, 1u);
		std::vector<glm::vec3> line;
		if (curve.GetSegmentCount() == 0)
			return line;
		line.reserve(curve.GetSegmentCount() * samples + 1);
		line.push_back(curve.Evaluate(0, 0.0f));
		for (size_t segment = 0; segment < curve.GetSegmentCount(); segment++)
		{
			for (uint32_t k = 1; k <= samples; k++)
				line.push_back(curve.Evaluate(segment, float(k) / float(samples)));
		}
		return line;
	}

}
