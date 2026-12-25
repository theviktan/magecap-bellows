#pragma once

#include "Bellows/Asset/TextureImport.h"
#include "Bellows/Renderer/ShaderParameters.h"
#include "Bellows/Serialization/JsonUtils.h"

#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Bellows::ShaderParameterFiles {

	// A custom shader and its settings' values in a data file (a material, or a component in a scene):
	// "Shader" (the .bshader's path), "ShaderValues" (numbers by setting name: one number, true or false,
	// or a list of 2 to 4) and "ShaderTextures" (paths by name). Nothing is written without a shader.
	void Write(const ShaderParameters& parameters, Json& json);
	// Loads the shader and the textures. 'owner' starts the warnings about bad values ("Material 'Rock'").
	void Read(const Json& json, ShaderParameters& parameters, std::string_view owner);

	// The use a shader's texture setting is loaded for: a color (sRGB), a normal map or data.
	MaterialTextureUse GetTextureUse(const ShaderParameters& parameters, const std::string& name);
	// Loads the textures again for the shader as it is now, after it was reloaded: a setting's hint can
	// change how its texture is read.
	void ReloadTextures(ShaderParameters& parameters);

	// The textures a data file's "ShaderTextures" names, with their uses, for the exporter. The shader
	// is only read, not compiled: its path is under 'assetDirectory' (the open project's assets when
	// empty).
	void AddFileTextures(const Json& json, const std::filesystem::path& assetDirectory, std::vector<std::pair<std::string, MaterialTextureUse>>& textures);
	// The same for every shader inside a scene, prefab or effect file (each object that has
	// "ShaderTextures", such as a sprite's), at any depth.
	void AddNestedFileTextures(const Json& json, const std::filesystem::path& assetDirectory, std::vector<std::pair<std::string, MaterialTextureUse>>& textures);

}
