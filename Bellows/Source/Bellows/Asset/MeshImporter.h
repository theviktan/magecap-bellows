#pragma once

#include "Bellows/Animation/AnimationClip.h"
#include "Bellows/Core/Base.h"
#include "Bellows/Renderer/Mesh.h"

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Bellows {

	// Which way a model's front faces in its file. Bellows' forward is -Z; glTF's convention (and
	// Blender's exporter) puts the front at +Z, so such a model is turned 180 degrees about its up axis.
	enum class ModelFront : uint8_t
	{
		NegativeZ,	// As made: the model already faces Bellows' forward
		PositiveZ	// Turned at import, around its own origin, to face forward
	};

	const char* ModelFrontToString(ModelFront front);	// "-Z" or "+Z"
	std::optional<ModelFront> ModelFrontFromString(std::string_view text);

	// What a model's settings add to one of its clips.
	struct ClipImportSettings
	{
		std::vector<AnimationEvent> Events;

		bool operator==(const ClipImportSettings&) const = default;
	};

	// A model's import settings, kept beside it in '<model file>.bimport' (JSON).
	struct MeshImportSettings
	{
		ModelFront Front = ModelFront::NegativeZ;
		std::map<std::string, ClipImportSettings> Clips;	// By clip name; a clip the model doesn't have is kept, unused

		static constexpr size_t MaxClips = 1024;

		static std::filesystem::path GetFilePath(const std::filesystem::path& modelPath);
		// The model's settings file, or nothing when it has none; a damaged file is logged and ignored.
		static std::optional<MeshImportSettings> Load(const std::filesystem::path& modelPath);
		bool Save(const std::filesystem::path& modelPath) const;
	};

	// Imports glTF 2.0 files (.gltf with external/embedded buffers, or binary .glb).
	// All mesh primitives of the default scene become submeshes with baked node transforms;
	// glTF PBR metallic-roughness materials and their textures are imported as Materials.
	class MeshImporter
	{
	public:
		static Ref<Mesh> ImportGLTF(const std::filesystem::path& path, const MeshImportSettings& settings = {});
		// What a model's import is named by in the import cache, besides its source: the settings that
		// change what it makes (its turn). Clip events don't; they're applied after loading.
		static std::string GetCacheDetails(const MeshImportSettings& settings);
	};

}
