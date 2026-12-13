#pragma once

#include "Bellows/Core/Base.h"
#include "Bellows/Renderer/LightProbes.h"

#include <filesystem>

namespace Bellows {

	// The baked GI file that goes with a scene file ("Scenes/Level.bscene" -> "Scenes/Level.bgi").
	std::filesystem::path GetLightProbePath(const std::filesystem::path& sceneFile);

	// The scene's baked probes, or null when it has none (quietly) or its file is broken (with an error logged).
	Ref<LightProbeData> LoadSceneLightProbes(const std::filesystem::path& sceneFile);
	bool SaveSceneLightProbes(const LightProbeData& probes, const std::filesystem::path& sceneFile);

}
