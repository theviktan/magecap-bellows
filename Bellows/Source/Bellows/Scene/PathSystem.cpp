#include "bwpch.h"
#include "Bellows/Scene/PathSystem.h"

#include <algorithm>
#include <cmath>

namespace Bellows {

	const char* PathMeshModeToString(PathMeshMode mode)
	{
		return mode == PathMeshMode::Bend ? "bend" : "extrude";
	}

	std::optional<PathMeshMode> PathMeshModeFromString(std::string_view text)
	{
		if (text == "extrude") return PathMeshMode::Extrude;
		if (text == "bend") return PathMeshMode::Bend;
		return std::nullopt;
	}

	const char* PathMeshShapeToString(PathMeshShape shape)
	{
		switch (shape)
		{
			case PathMeshShape::Strip: return "strip";
			case PathMeshShape::Tube: return "tube";
			case PathMeshShape::Channel: return "channel";
			case PathMeshShape::Custom: return "custom";
		}
		return "strip";
	}

	std::optional<PathMeshShape> PathMeshShapeFromString(std::string_view text)
	{
		if (text == "strip") return PathMeshShape::Strip;
		if (text == "tube") return PathMeshShape::Tube;
		if (text == "channel") return PathMeshShape::Channel;
		if (text == "custom") return PathMeshShape::Custom;
		return std::nullopt;
	}

	const char* PathEndModeToString(PathEndMode mode)
	{
		switch (mode)
		{
			case PathEndMode::Loop: return "loop";
			case PathEndMode::PingPong: return "ping_pong";
			case PathEndMode::Stop: return "stop";
		}
		return "loop";
	}

	std::optional<PathEndMode> PathEndModeFromString(std::string_view text)
	{
		if (text == "loop") return PathEndMode::Loop;
		if (text == "ping_pong") return PathEndMode::PingPong;
		if (text == "stop") return PathEndMode::Stop;
		return std::nullopt;
	}

	const char* PathFacingToString(PathFacing facing)
	{
		switch (facing)
		{
			case PathFacing::None: return "none";
			case PathFacing::Forward3D: return "forward_3d";
			case PathFacing::Forward2D: return "forward_2d";
		}
		return "none";
	}

	std::optional<PathFacing> PathFacingFromString(std::string_view text)
	{
		if (text == "none") return PathFacing::None;
		if (text == "forward_3d") return PathFacing::Forward3D;
		if (text == "forward_2d") return PathFacing::Forward2D;
		return std::nullopt;
	}

	namespace PathSystem {

		float GetWorldScale(const glm::mat4& pathWorld)
		{
			const glm::mat3 m(pathWorld);
			const float scale = (glm::length(m[0]) + glm::length(m[1]) + glm::length(m[2])) / 3.0f;
			return std::isfinite(scale) && scale > 1e-6f ? scale : 1.0f;
		}

		const PathCurve& GetCurve(PathComponent& path)
		{
			if (!path.RuntimeBuilt || path.RuntimeBuiltClosed != path.Closed || path.RuntimeBuiltPoints != path.Points)
			{
				path.RuntimeCurve.Build(path.Points, path.Closed);
				path.RuntimeBuiltPoints = path.Points;
				path.RuntimeBuiltClosed = path.Closed;
				path.RuntimeBuilt = true;
			}
			return path.RuntimeCurve;
		}

		bool Step(PathFollowerComponent& follower, float length, float seconds)
		{
			follower.Clamp();
			if (!(length > 0.0f) || !std::isfinite(length))
			{
				follower.RuntimeDistance = 0.0f;
				follower.RuntimeStarted = true;
				return false;
			}
			if (!follower.RuntimeStarted)
			{
				follower.RuntimeDistance = std::clamp(follower.StartDistance, 0.0f, length);
				follower.RuntimeStarted = true;
			}
			if (!std::isfinite(follower.RuntimeDistance))
				follower.RuntimeDistance = 0.0f;
			follower.RuntimeDistance = std::clamp(follower.RuntimeDistance, 0.0f, length);
			if (!follower.Playing || !(seconds > 0.0f) || !std::isfinite(seconds) || follower.Speed == 0.0f)
				return false;

			bool reachedEnd = false;
			float distance = follower.RuntimeDistance;
			switch (follower.EndMode)
			{
				case PathEndMode::Loop:
					// Switched from ping-pong on its way back, it carries on the way Speed says.
					follower.RuntimeBackward = false;
					distance += follower.Speed * seconds;
					if (distance >= length || distance < 0.0f)
					{
						reachedEnd = true;
						distance = std::fmod(distance, length);
						if (distance < 0.0f)
							distance += length;
					}
					break;
				case PathEndMode::PingPong:
				{
					// There and back is one loop twice the path's length: move along it, note each end
					// passed (a long step at a high speed can pass several), then fold it back onto the path.
					const float period = 2.0f * length;
					const float before = follower.RuntimeBackward ? period - distance : distance;
					const float after = before + follower.Speed * seconds;
					reachedEnd = std::floor(after / length) != std::floor(before / length);
					float folded = std::fmod(after, period);
					if (folded < 0.0f)
						folded += period;
					follower.RuntimeBackward = folded > length;
					distance = follower.RuntimeBackward ? period - folded : folded;
					break;
				}
				case PathEndMode::Stop:
				{
					const float sign = follower.RuntimeBackward ? -1.0f : 1.0f;
					distance += follower.Speed * sign * seconds;
					if (distance >= length || distance <= 0.0f)
					{
						const bool movingForward = follower.Speed * sign > 0.0f;
						// Only the end it is moving toward stops it; starting at 0 and moving forward doesn't.
						if ((movingForward && distance >= length) || (!movingForward && distance <= 0.0f))
						{
							reachedEnd = true;
							follower.Playing = false;
						}
						distance = std::clamp(distance, 0.0f, length);
					}
					break;
				}
			}
			follower.RuntimeDistance = std::clamp(distance, 0.0f, length);
			return reachedEnd;
		}

		Placement Place(const PathSample& sample, const glm::mat4& pathWorld, PathFacing facing, bool backward)
		{
			Placement placement;
			placement.Position = glm::vec3(pathWorld * glm::vec4(sample.Position, 1.0f));
			if (facing == PathFacing::None)
				return placement;

			glm::vec3 direction = glm::mat3(pathWorld) * sample.Direction;
			if (backward)
				direction = -direction;
			const float length = glm::length(direction);
			if (!(length > 1e-6f) || !std::isfinite(length))
				return placement;
			direction /= length;

			if (facing == PathFacing::Forward2D)
			{
				const float angle = std::atan2(direction.y, direction.x);
				placement.Rotation = glm::angleAxis(angle, glm::vec3(0.0f, 0.0f, 1.0f));
				return placement;
			}
			// Straight up or down there is no heading to keep upright by, so it takes another up.
			const glm::vec3 up = std::abs(direction.y) > 0.999f ? glm::vec3(0.0f, 0.0f, direction.y > 0.0f ? 1.0f : -1.0f) : glm::vec3(0.0f, 1.0f, 0.0f);
			placement.Rotation = glm::quatLookAtRH(direction, up);
			return placement;
		}

	}

}
