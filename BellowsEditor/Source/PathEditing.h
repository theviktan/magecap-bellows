#pragma once

#include "Bellows/Scene/Components.h"
#include "Bellows/Scene/PathCurve.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

// What the editor does to a Path's points, kept apart from the UI so the tests can drive it: finding
// the point under the mouse, where a new point goes, inserting and removing points, and switching a
// point between Smooth and Bezier without changing the curve's shape.
namespace Bellows::PathEditing {

	// Where a world position shows in the viewport, in screen pixels (top-left origin); nothing when it
	// is behind the camera.
	std::optional<glm::vec2> WorldToScreen(const glm::vec3& world, const glm::mat4& viewProjection,
		const glm::vec2& viewportPosition, const glm::vec2& viewportSize);

	// The index of the point nearest 'mouse' among 'screenPoints' (nothing where a point is behind the
	// camera), if one is within 'radius' pixels. Later points win a tie, so the newest is picked.
	std::optional<size_t> PickPoint(const std::vector<std::optional<glm::vec2>>& screenPoints, const glm::vec2& mouse, float radius);

	// Where a ray (world space) meets a plane; nothing when it runs along it or away from it.
	std::optional<glm::vec3> RayToPlane(const glm::vec3& origin, const glm::vec3& direction, const glm::vec3& planePoint, const glm::vec3& planeNormal);

	// Where Shift+click adds a point, in world space: on the plane through the path's last point (its
	// entity's origin with no points) facing 'planeNormal' (the world's up in 3D, the camera in 2D).
	std::optional<glm::vec3> NewPointPosition(const PathComponent& path, const glm::mat4& pathWorld,
		const glm::vec3& rayOrigin, const glm::vec3& rayDirection, const glm::vec3& planeNormal);

	// Adds a smooth point at a position in the path's own space, at the end. Returns its index, or
	// nothing when the path is full.
	std::optional<size_t> AppendPoint(PathComponent& path, const glm::vec3& localPosition);

	// Adds a point after 'index': halfway along the curve to the next point, or past the last point by
	// its last segment's length and direction (2 m along +X for a path of one point). Returns the new
	// point's index, or nothing when the path is full or 'index' isn't a point.
	std::optional<size_t> InsertPointAfter(PathComponent& path, size_t index);

	// The editor keeps two points, so there's always a path to click. False when it refused.
	static constexpr size_t c_MinEditorPoints = 2;
	bool RemovePoint(PathComponent& path, size_t index);

	// Switches a point to Smooth or Bezier. To Bezier, the point's handles start where the smooth curve
	// had them, so the shape doesn't jump.
	void SetPointMode(PathComponent& path, size_t index, PathPointMode mode);

	// Drops each point straight down or up (along the world's Y) onto the ground at its x and z, keeping
	// a Bezier point's handles as they were. 'groundHeight' gives the ground's world height at a world x
	// and z, or nothing where there's no ground; points over no ground stay. Returns how many moved.
	size_t SnapPointsToGround(PathComponent& path, const glm::mat4& pathWorld, const std::function<std::optional<float>(float, float)>& groundHeight);

	// The curve as a line of points in the path's own space, for drawing: 'samples' per segment.
	std::vector<glm::vec3> CurvePolyline(const PathCurve& curve, uint32_t samples);

}
