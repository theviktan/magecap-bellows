#include "bwpch.h"
#include "Bellows/Scene/SceneLightProbes.h"

#include "Bellows/Core/FileSystem.h"

#include <string>
#include <system_error>
#include <vector>

namespace Bellows {

	std::filesystem::path GetLightProbePath(const std::filesystem::path& sceneFile)
	{
		std::filesystem::path path = sceneFile;
		path.replace_extension(".bgi");
		return path;
	}

	Ref<LightProbeData> LoadSceneLightProbes(const std::filesystem::path& sceneFile)
	{
		const std::filesystem::path path = GetLightProbePath(sceneFile);
		std::error_code error;
		if (!std::filesystem::is_regular_file(path, error))
			return nullptr;
		const Buffer file = FileSystem::ReadBinaryFile(path);
		std::string reason;
		Scope<LightProbeData> probes = LightProbeData::Load(std::span<const uint8_t>(file.Data(), file.Size()), reason);
		if (!probes)
		{
			BW_CORE_ERROR("GI: '{}' can't be used: {}. Bake the scene's GI again", path.filename().string(), reason);
			return nullptr;
		}
		return Ref<LightProbeData>(std::move(probes));
	}

	bool SaveSceneLightProbes(const LightProbeData& probes, const std::filesystem::path& sceneFile)
	{
		const std::vector<uint8_t> bytes = probes.Save();
		const std::filesystem::path path = GetLightProbePath(sceneFile);
		if (!FileSystem::WriteBinaryFile(path, bytes.data(), bytes.size()))
		{
			BW_CORE_ERROR("GI: couldn't write '{}'", path.string());
			return false;
		}
		return true;
	}

}
