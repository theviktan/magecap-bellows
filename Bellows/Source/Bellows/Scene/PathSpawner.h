#pragma once

#include "Bellows/Scene/Components.h"
#include "Bellows/Scene/PathCurve.h"

#include <glm/glm.hpp>

#include <optional>
#include <string_view>
#include <vector>

namespace Bellows {

	// "model", "prefab" (how scenes and scripts name them). Unknown text: none.
	const char* PathSpawnItemToString(PathSpawnItem item);
	std::optional<PathSpawnItem> PathSpawnItemFromString(std::string_view text);
	// "center", "left", "right", "both".
	const char* PathSpawnSideToString(PathSpawnSide side);
	std::optional<PathSpawnSide> PathSpawnSideFromString(std::string_view text);

	namespace PathSpawner {

		// Where a spawner's copies go, as transforms in the path's own space: every Spacing meters from
		// StartOffset to the end (a closed path stops short of coming back to its start), on the chosen
		// sides, facing along the path or not, with the seed's jitter. Stops at MaxCopies; 'truncated'
		// says when it did.
		std::vector<glm::mat4> Placements(const PathCurve& curve, const PathSpawnerSettings& settings, bool* truncated = nullptr);

		// A number from -1 to 1 for copy 'index', jitter 'channel', from 'seed': the same every time.
		float Jitter(uint32_t seed, uint64_t index, uint32_t channel);

	}

}
