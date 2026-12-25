#include "bwpch.h"
#include "Bellows/Asset/ShaderParameterFiles.h"

#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Core/FileSystem.h"
#include "Bellows/Core/Log.h"

#include <cmath>
#include <map>
#include <optional>

namespace Bellows::ShaderParameterFiles {

	namespace {

		MaterialTextureUse UseOf(const ShaderSetting* setting)
		{
			if (setting && setting->Hint == ShaderSettingHint::Color)
				return MaterialTextureUse::Color;
			if (setting && setting->TextureDefault == ShaderTextureDefault::Normal)
				return MaterialTextureUse::Normal;
			return MaterialTextureUse::Data;
		}

	}

	void Write(const ShaderParameters& parameters, Json& json)
	{
		if (parameters.ShaderPath.empty())
			return;
		json["Shader"] = parameters.ShaderPath;
		const ShaderDescription* description = parameters.GetShader() ? &parameters.GetShader()->GetDescription() : nullptr;
		Json values = Json::object();
		for (const auto& [name, value] : parameters.GetValues())
		{
			// A name the shader hasn't got (or a shader that can't be read) keeps all four numbers.
			const ShaderSetting* setting = description ? description->FindSetting(name) : nullptr;
			const uint32_t components = setting ? setting->GetComponentCount() : 4;
			if (setting && setting->Type == ShaderSettingType::Bool)
				values[name] = value.x != 0.0f;
			else if (components == 1)
				values[name] = value.x;
			else
			{
				Json list = Json::array();
				for (uint32_t component = 0; component < components; component++)
					list.push_back(value[static_cast<glm::length_t>(component)]);
				values[name] = std::move(list);
			}
		}
		if (!values.empty())
			json["ShaderValues"] = std::move(values);
		Json textures = Json::object();
		for (const auto& [name, texture] : parameters.GetTextures())
			textures[name] = texture.Path;
		if (!textures.empty())
			json["ShaderTextures"] = std::move(textures);
	}

	void Read(const Json& json, ShaderParameters& parameters, std::string_view owner)
	{
		JsonRead(json, "Shader", parameters.ShaderPath);
		if (parameters.ShaderPath.empty())
			return;
		parameters.SetShader(AssetManager::GetShader(parameters.ShaderPath));
		if (const auto values = json.find("ShaderValues"); values != json.end() && values->is_object())
		{
			for (auto it = values->begin(); it != values->end(); ++it)
			{
				glm::vec4 value(0.0f);
				bool good = true;
				if (it->is_boolean())
					value.x = it->get<bool>() ? 1.0f : 0.0f;
				else if (it->is_number())
					value.x = it->get<float>();
				else if (it->is_array() && it->size() >= 1 && it->size() <= 4)
				{
					for (size_t component = 0; component < it->size() && good; component++)
					{
						good = (*it)[component].is_number();
						if (good)
							value[static_cast<glm::length_t>(component)] = (*it)[component].get<float>();
					}
				}
				else
					good = false;
				if (good && std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z) && std::isfinite(value.w))
					parameters.SetValue(it.key(), value);
				else
					BW_CORE_WARN("{}: the shader setting '{}' isn't a number, true or false, or a list of 2 to 4 numbers; it reads its default",
						owner, it.key());
			}
		}
		if (const auto textures = json.find("ShaderTextures"); textures != json.end() && textures->is_object())
		{
			for (auto it = textures->begin(); it != textures->end(); ++it)
			{
				if (!it->is_string() || it->get_ref<const std::string&>().empty())
					continue;
				const std::string& path = it->get_ref<const std::string&>();
				parameters.SetTexture(it.key(), path, AssetManager::GetMaterialTexture(path, GetTextureUse(parameters, it.key())));
			}
		}
	}

	MaterialTextureUse GetTextureUse(const ShaderParameters& parameters, const std::string& name)
	{
		return UseOf(parameters.GetShader() ? parameters.GetShader()->GetDescription().FindSetting(name) : nullptr);
	}

	void ReloadTextures(ShaderParameters& parameters)
	{
		const std::map<std::string, ShaderParameters::ShaderTexture> textures = parameters.GetTextures();
		for (const auto& [name, texture] : textures)
			parameters.SetTexture(name, texture.Path, AssetManager::GetMaterialTexture(texture.Path, GetTextureUse(parameters, name)));
	}

	void AddFileTextures(const Json& json, const std::filesystem::path& assetDirectory, std::vector<std::pair<std::string, MaterialTextureUse>>& textures)
	{
		const auto shaderTextures = json.find("ShaderTextures");
		if (shaderTextures == json.end() || !shaderTextures->is_object() || shaderTextures->empty())
			return;
		std::string shaderPath;
		JsonRead(json, "Shader", shaderPath);
		ShaderDescription description;
		if (!shaderPath.empty())
		{
			const std::filesystem::path shaderFile = assetDirectory.empty() ? AssetManager::GetAbsolutePath(shaderPath)
				: assetDirectory / std::filesystem::path(reinterpret_cast<const char8_t*>(shaderPath.c_str()));
			if (const std::optional<std::string> shaderText = FileSystem::ReadTextFile(shaderFile))
				description = CustomShaders::Parse(*shaderText);
		}
		for (auto it = shaderTextures->begin(); it != shaderTextures->end(); ++it)
		{
			if (!it->is_string() || it->get_ref<const std::string&>().empty())
				continue;
			textures.emplace_back(it->get<std::string>(), UseOf(description.FindSetting(it.key())));
		}
	}

	void AddNestedFileTextures(const Json& json, const std::filesystem::path& assetDirectory, std::vector<std::pair<std::string, MaterialTextureUse>>& textures)
	{
		// ParseJson refuses files nested past MaxJsonNesting, so this stays shallow.
		if (json.is_object())
		{
			if (json.contains("ShaderTextures"))
				AddFileTextures(json, assetDirectory, textures);
			for (const auto& [key, value] : json.items())
			{
				if (value.is_object() || value.is_array())
					AddNestedFileTextures(value, assetDirectory, textures);
			}
		}
		else if (json.is_array())
		{
			for (const Json& value : json)
			{
				if (value.is_object() || value.is_array())
					AddNestedFileTextures(value, assetDirectory, textures);
			}
		}
	}

}
