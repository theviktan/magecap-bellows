#include "bwpch.h"
#include "Bellows/Scene/PathSpawner.h"

#include "Bellows/Scene/PathMeshBuilder.h"

#include <glm/gtc/matrix_transform.hpp>

#include <cmath>

namespace Bellows {

	const char* PathSpawnItemToString(PathSpawnItem item)
	{
		return item == PathSpawnItem::Prefab ? "prefab" : "model";
	}

	std::optional<PathSpawnItem> PathSpawnItemFromString(std::string_view text)
	{
		if (text == "model") return PathSpawnItem::Model;
		if (text == "prefab") return PathSpawnItem::Prefab;
		return std::nullopt;
	}

	const char* PathSpawnSideToString(PathSpawnSide side)
	{
		switch (side)
		{
			case PathSpawnSide::Center: return "center";
			case PathSpawnSide::Left: return "left";
			case PathSpawnSide::Right: return "right";
			case PathSpawnSide::Both: return "both";
		}
		return "center";
	}

	std::optional<PathSpawnSide> PathSpawnSideFromString(std::string_view text)
	{
		if (text == "center") return PathSpawnSide::Center;
		if (text == "left") return PathSpawnSide::Left;
		if (text == "right") return PathSpawnSide::Right;
		if (text == "both") return PathSpawnSide::Both;
		return std::nullopt;
	}

	namespace PathSpawner {

		float Jitter(uint32_t seed, uint64_t index, uint32_t channel)
		{
			// SplitMix64 over the seed, the copy and the channel: no state, so a copy's jitter doesn't change
			// when copies before it are added or removed.
			uint64_t x = (static_cast<uint64_t>(seed) << 32) ^ (index * 0x9E3779B97F4A7C15ull) ^ (static_cast<uint64_t>(channel) * 0xD1B54A32D192ED03ull);
			x += 0x9E3779B97F4A7C15ull;
			x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
			x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
			x ^= x >> 31;
			return static_cast<float>(static_cast<double>(x >> 11) / static_cast<double>(1ull << 53)) * 2.0f - 1.0f;
		}

		std::vector<glm::mat4> Placements(const PathCurve& curve, const PathSpawnerSettings& settings, bool* truncated)
		{
			if (truncated)
				*truncated = false;
			std::vector<glm::mat4> placements;
			const float length = curve.GetLength();
			if (!(length > 0.0f))
				return placements;

			std::vector<float> sides;
			switch (settings.Side)
			{
				case PathSpawnSide::Center: sides = { 0.0f }; break;
				case PathSpawnSide::Left: sides = { -settings.SideDistance }; break;
				case PathSpawnSide::Right: sides = { settings.SideDistance }; break;
				case PathSpawnSide::Both: sides = { -settings.SideDistance, settings.SideDistance }; break;
			}

			const float spacing = std::max(settings.Spacing, PathSpawnerSettings::MinSpacing);
			const float start = std::max(settings.StartOffset, 0.0f);
			// On a closed path a copy at the end would sit on the first one.
			const float end = curve.IsClosed() ? length - spacing * 0.5f : length + 1e-4f;
			uint64_t copy = 0;
			for (uint64_t step = 0;; step++)
			{
				const float distance = start + spacing * static_cast<float>(step);
				if (distance > end)
					break;
				const PathFrame frame = PathMeshBuilder::FrameAt(curve, std::min(distance, length));
				for (float side : sides)
				{
					if (placements.size() >= PathSpawnerSettings::MaxCopies)
					{
						if (truncated)
							*truncated = true;
						return placements;
					}
					const float across = side + settings.PositionJitter * Jitter(settings.Seed, copy, 0);
					const float turn = glm::radians(settings.RotationJitter) * Jitter(settings.Seed, copy, 1);
					const float scale = 1.0f + settings.ScaleJitter * Jitter(settings.Seed, copy, 2);
					copy++;

					glm::mat4 transform = glm::translate(glm::mat4(1.0f), frame.Position + frame.Right * across);
					if (settings.FacePath)
					{
						// Columns: the copy's X across the path, Y up, and Z back along it, so its forward (-Z) leads.
						const glm::mat4 basis(glm::vec4(frame.Right, 0.0f), glm::vec4(frame.Up, 0.0f), glm::vec4(-frame.Forward, 0.0f), glm::vec4(0, 0, 0, 1));
						transform = transform * basis;
					}
					transform = glm::rotate(transform, turn, glm::vec3(0.0f, 1.0f, 0.0f));
					transform = glm::scale(transform, glm::vec3(scale));
					placements.push_back(transform);
				}
			}
			return placements;
		}

	}

}
