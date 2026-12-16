#pragma once

#include "Bellows/Scene/Components.h"
#include "Bellows/Scene/PathCurve.h"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <optional>
#include <string_view>

namespace Bellows {

	// "extrude", "bend" (how scenes and scripts name them). Unknown text: none.
	const char* PathMeshModeToString(PathMeshMode mode);
	std::optional<PathMeshMode> PathMeshModeFromString(std::string_view text);
	// "strip", "tube", "channel", "custom".
	const char* PathMeshShapeToString(PathMeshShape shape);
	std::optional<PathMeshShape> PathMeshShapeFromString(std::string_view text);
	// "loop", "ping_pong", "stop". Unknown text: none.
	const char* PathEndModeToString(PathEndMode mode);
	std::optional<PathEndMode> PathEndModeFromString(std::string_view text);
	// "none", "forward_3d", "forward_2d".
	const char* PathFacingToString(PathFacing facing);
	std::optional<PathFacing> PathFacingFromString(std::string_view text);

	namespace PathSystem {

		// Meters in the world per meter of a path's own space, for its entity's world transform. Distances
		// that followers move and scripts give are in the world; a path scaled unevenly is measured by its
		// average scale.
		float GetWorldScale(const glm::mat4& pathWorld);

		// The path's curve in its entity's own space, built again only when its points have changed.
		const PathCurve& GetCurve(PathComponent& path);

		// Moves a follower 'seconds' along a path 'length' meters long, by its Speed and EndMode, and
		// returns true when it reached an end this step (each lap of a loop, each turn of a ping-pong,
		// and the stop). A closed path's ends are its first point. A path of length 0 holds it at 0.
		bool Step(PathFollowerComponent& follower, float length, float seconds);

		// Where a follower sits: 'sample' is the curve's point in the path's own space and
		// 'pathWorld' the path entity's world transform. Returns the world position and, unless
		// Facing is None, the world rotation it turns to.
		struct Placement
		{
			glm::vec3 Position { 0.0f };
			std::optional<glm::quat> Rotation;
		};
		Placement Place(const PathSample& sample, const glm::mat4& pathWorld, PathFacing facing, bool backward);

	}

}
