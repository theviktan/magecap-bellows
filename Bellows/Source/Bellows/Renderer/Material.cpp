#include "bwpch.h"
#include "Bellows/Renderer/Material.h"

#include "Bellows/Renderer/Renderer.h"
#include "Bellows/Renderer/ShaderInterop.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace Bellows {

	const char* MaterialTextureToString(MaterialTexture texture)
	{
		switch (texture)
		{
			case MaterialTexture::Albedo:				return "Albedo";
			case MaterialTexture::Normal:				return "Normal";
			case MaterialTexture::MetallicRoughness:	return "MetallicRoughness";
			case MaterialTexture::Occlusion:			return "Occlusion";
			case MaterialTexture::Emissive:				return "Emissive";
			case MaterialTexture::Roughness:			return "Roughness";
			case MaterialTexture::Metallic:				return "Metallic";
			case MaterialTexture::Count:				break;
		}
		return "Albedo";
	}

	const char* AlphaModeToString(AlphaMode mode)
	{
		switch (mode)
		{
			case AlphaMode::Opaque:	return "Opaque";
			case AlphaMode::Mask:	return "Mask";
			case AlphaMode::Blend:	return "Blend";
		}
		return "Opaque";
	}

	AlphaMode AlphaModeFromString(std::string_view text)
	{
		if (text == "Mask")
			return AlphaMode::Mask;
		if (text == "Blend")
			return AlphaMode::Blend;
		return AlphaMode::Opaque;
	}

	const char* TextureFilterToString(TextureFilter filter)
	{
		return filter == TextureFilter::Nearest ? "Nearest" : "Linear";
	}

	std::optional<TextureFilter> TextureFilterFromString(std::string_view text)
	{
		if (text == "Linear")
			return TextureFilter::Linear;
		if (text == "Nearest")
			return TextureFilter::Nearest;
		return std::nullopt;
	}

	const char* TextureWrapToString(TextureWrap wrap)
	{
		switch (wrap)
		{
			case TextureWrap::Repeat:	return "Repeat";
			case TextureWrap::Clamp:	return "Clamp";
			case TextureWrap::Mirror:	return "Mirror";
		}
		return "Repeat";
	}

	std::optional<TextureWrap> TextureWrapFromString(std::string_view text)
	{
		if (text == "Repeat")
			return TextureWrap::Repeat;
		if (text == "Clamp")
			return TextureWrap::Clamp;
		if (text == "Mirror")
			return TextureWrap::Mirror;
		return std::nullopt;
	}

	Material::Material(std::string name)
		: m_Name(std::move(name))
	{
	}

	nvrhi::IBindingSet* Material::Prepare(nvrhi::ICommandList* commandList)
	{
		nvrhi::IDevice* device = Renderer::GetDevice();

		if (!m_ConstantBuffer)
		{
			m_ConstantBuffer = device->createBuffer(nvrhi::BufferDesc()
				.setByteSize(sizeof(ShaderInterop::MaterialData))
				.setIsConstantBuffer(true)
				.setInitialState(nvrhi::ResourceStates::ConstantBuffer)
				.setKeepInitialState(true)
				.setDebugName("MaterialConstants_" + m_Name));
			m_Dirty = true;
			m_BindingSetDirty = true;
		}

		if (m_Dirty)
		{
			ShaderInterop::MaterialData data {};
			data.AlbedoColor = m_Properties.AlbedoColor;
			data.EmissiveColor = glm::vec4(m_Properties.EmissiveColor * m_Properties.EmissiveIntensity, 1.0f);
			data.Params = glm::vec4(m_Properties.Metallic, m_Properties.Roughness, m_Properties.NormalStrength, m_Properties.AlphaCutoff);
			data.UVTransform = glm::vec4(m_Properties.UVTiling, m_Properties.UVOffset);

			uint32_t textureBits = 0;
			if (m_AlbedoMap) textureBits |= ShaderInterop::TextureAlbedo;
			if (m_NormalMap) textureBits |= ShaderInterop::TextureNormal;
			if (m_MetallicRoughnessMap) textureBits |= ShaderInterop::TextureMetallicRoughness;
			if (m_OcclusionMap) textureBits |= ShaderInterop::TextureOcclusion;
			if (m_EmissiveMap) textureBits |= ShaderInterop::TextureEmissive;
			if (m_RoughnessMap) textureBits |= ShaderInterop::TextureRoughness;
			if (m_MetallicMap) textureBits |= ShaderInterop::TextureMetallic;
			// Each texture's UV map, three bits apiece in texture-bit order (SceneBindings.glsl's UVMapOf).
			uint32_t uvMaps = 0;
			for (size_t texture = 0; texture < c_MaterialTextureCount; texture++)
				uvMaps |= (std::min<uint32_t>(m_Properties.UVMaps[texture], 7u) & 7u) << (texture * 3);
			data.Flags = glm::uvec4(static_cast<uint32_t>(m_Properties.Mode), textureBits, m_Properties.Unlit ? 1u : 0u, uvMaps);

			commandList->writeBuffer(m_ConstantBuffer, &data, sizeof(data));
			m_Dirty = false;
		}

		// A custom shader's settings, laid out as its block (std140): a value the material sets, else the default.
		const bool ready = HasReadyShader();
		const uint64_t shaderID = ready ? m_Shader->GetID() : 0;
		if (ready && (m_SettingsDirty || shaderID != m_BoundShaderID || !m_SettingsBuffer))
		{
			if (!m_SettingsBuffer)
			{
				m_SettingsBuffer = device->createBuffer(nvrhi::BufferDesc()
					.setByteSize(CustomShaders::c_MaxSettingsBytes)
					.setIsConstantBuffer(true)
					.setInitialState(nvrhi::ResourceStates::ConstantBuffer)
					.setKeepInitialState(true)
					.setDebugName("MaterialShaderSettings_" + m_Name));
				m_BindingSetDirty = true;
			}
			std::array<uint8_t, CustomShaders::c_MaxSettingsBytes> bytes {};
			for (const ShaderSetting& setting : m_Shader->GetDescription().Settings)
			{
				if (setting.Type == ShaderSettingType::Texture)
					continue;
				const auto found = m_ShaderValues.find(setting.Name);
				const glm::vec4 value = found != m_ShaderValues.end() ? found->second : setting.Default;
				for (uint32_t component = 0; component < setting.GetComponentCount(); component++)
				{
					const float number = value[static_cast<int>(component)];
					// int and bool are 32-bit integers in the block; numbers are floats.
					if (setting.Type == ShaderSettingType::Int || setting.Type == ShaderSettingType::Bool)
					{
						const int32_t whole = setting.Type == ShaderSettingType::Bool ? (number != 0.0f ? 1 : 0)
							: static_cast<int32_t>(std::clamp(std::round(number), -2147483520.0f, 2147483520.0f));
						std::memcpy(bytes.data() + setting.Offset + component * 4, &whole, 4);
					}
					else
					{
						std::memcpy(bytes.data() + setting.Offset + component * 4, &number, 4);
					}
				}
			}
			commandList->writeBuffer(m_SettingsBuffer, bytes.data(), bytes.size());
			m_SettingsDirty = false;
		}
		if (shaderID != m_BoundShaderID)
			m_BindingSetDirty = true;

		nvrhi::ISampler* sampler = Renderer::GetMaterialSampler(m_Properties.Filter, m_Properties.WrapU, m_Properties.WrapV);
		if (m_BindingSetDirty || !m_BindingSet || sampler != m_BoundSampler)
		{
			auto textureOr = [](const Ref<Texture2D>& texture, nvrhi::ITexture* fallback)
			{
				// A texture still loading, or one the GPU refused, has no handle yet.
				return texture && texture->GetHandle() ? texture->GetHandle() : fallback;
			};

			nvrhi::ITexture* white = Renderer::GetWhiteTexture()->GetHandle();
			nvrhi::ITexture* normal = Renderer::GetFlatNormalTexture()->GetHandle();

			nvrhi::BindingSetDesc desc;
			desc.addItem(nvrhi::BindingSetItem::ConstantBuffer(0, m_ConstantBuffer));
			desc.addItem(nvrhi::BindingSetItem::Texture_SRV(1, textureOr(m_AlbedoMap, white)));
			desc.addItem(nvrhi::BindingSetItem::Texture_SRV(2, textureOr(m_NormalMap, normal)));
			desc.addItem(nvrhi::BindingSetItem::Texture_SRV(3, textureOr(m_MetallicRoughnessMap, white)));
			desc.addItem(nvrhi::BindingSetItem::Texture_SRV(4, textureOr(m_OcclusionMap, white)));
			desc.addItem(nvrhi::BindingSetItem::Texture_SRV(5, textureOr(m_EmissiveMap, white)));
			desc.addItem(nvrhi::BindingSetItem::Sampler(6, sampler));
			desc.addItem(nvrhi::BindingSetItem::Texture_SRV(7, textureOr(m_RoughnessMap, white)));
			desc.addItem(nvrhi::BindingSetItem::Texture_SRV(8, textureOr(m_MetallicMap, white)));

			// The custom shader's settings and textures, or zeros and white for a material without one.
			nvrhi::ITexture* customTextures[CustomShaders::c_MaxTextures] = { white, white, white, white };
			if (ready)
			{
				for (const ShaderSetting& setting : m_Shader->GetDescription().Settings)
				{
					if (setting.Type != ShaderSettingType::Texture)
						continue;
					nvrhi::ITexture* fallback = setting.TextureDefault == ShaderTextureDefault::Black ? Renderer::GetBlackTexture()->GetHandle()
						: setting.TextureDefault == ShaderTextureDefault::Normal ? normal : white;
					const auto found = m_ShaderTextures.find(setting.Name);
					customTextures[setting.TextureSlot] = textureOr(found != m_ShaderTextures.end() ? found->second.Texture : nullptr, fallback);
				}
			}
			desc.addItem(nvrhi::BindingSetItem::ConstantBuffer(CustomShaders::c_SettingsBinding,
				ready ? m_SettingsBuffer.Get() : Renderer::GetEmptyCustomSettingsBuffer()));
			for (uint32_t slot = 0; slot < CustomShaders::c_MaxTextures; slot++)
				desc.addItem(nvrhi::BindingSetItem::Texture_SRV(CustomShaders::c_FirstTextureBinding + slot, customTextures[slot]));

			m_BindingSet = device->createBindingSet(desc, Renderer::GetMaterialBindingLayout());
			m_BindingSetDirty = false;
			m_BoundSampler = sampler;
			m_BoundShaderID = shaderID;
		}

		return m_BindingSet;
	}

	std::optional<glm::vec4> Material::GetShaderValue(const std::string& name) const
	{
		if (!m_Shader)
			return std::nullopt;
		const ShaderSetting* setting = m_Shader->GetDescription().FindSetting(name);
		if (!setting || setting->Type == ShaderSettingType::Texture)
			return std::nullopt;
		const auto found = m_ShaderValues.find(name);
		return found != m_ShaderValues.end() ? found->second : setting->Default;
	}

	void Material::SetShaderTexture(const std::string& name, std::string path, Ref<Texture2D> texture)
	{
		m_ShaderTextures[name] = { std::move(path), std::move(texture) };
		m_BindingSetDirty = true;
	}

	void Material::ClearShaderTexture(const std::string& name)
	{
		m_ShaderTextures.erase(name);
		m_BindingSetDirty = true;
	}

	Ref<Material> Material::Clone() const
	{
		Ref<Material> clone = CreateRef<Material>(m_Name);
		clone->m_Properties = m_Properties;
		clone->m_AlbedoMap = m_AlbedoMap;
		clone->m_NormalMap = m_NormalMap;
		clone->m_MetallicRoughnessMap = m_MetallicRoughnessMap;
		clone->m_OcclusionMap = m_OcclusionMap;
		clone->m_EmissiveMap = m_EmissiveMap;
		clone->m_RoughnessMap = m_RoughnessMap;
		clone->m_MetallicMap = m_MetallicMap;
		clone->AlbedoMapPath = AlbedoMapPath;
		clone->NormalMapPath = NormalMapPath;
		clone->MetallicRoughnessMapPath = MetallicRoughnessMapPath;
		clone->OcclusionMapPath = OcclusionMapPath;
		clone->EmissiveMapPath = EmissiveMapPath;
		clone->RoughnessMapPath = RoughnessMapPath;
		clone->MetallicMapPath = MetallicMapPath;
		clone->m_Shader = m_Shader;
		clone->ShaderPath = ShaderPath;
		clone->m_ShaderValues = m_ShaderValues;
		clone->m_ShaderTextures = m_ShaderTextures;
		return clone;
	}

	void Material::MatchExceptAlbedo(const Material& source, const glm::vec4& albedo)
	{
		m_Name = source.m_Name;
		MaterialProperties properties = source.m_Properties;
		properties.AlbedoColor = albedo;
		if (properties != m_Properties)
		{
			m_Properties = properties;
			m_Dirty = true;
		}
		auto match = [this](Ref<Texture2D>& mine, const Ref<Texture2D>& theirs)
		{
			if (mine != theirs)
			{
				mine = theirs;
				m_BindingSetDirty = true;
				m_Dirty = true;
			}
		};
		match(m_AlbedoMap, source.m_AlbedoMap);
		match(m_NormalMap, source.m_NormalMap);
		match(m_MetallicRoughnessMap, source.m_MetallicRoughnessMap);
		match(m_OcclusionMap, source.m_OcclusionMap);
		match(m_EmissiveMap, source.m_EmissiveMap);
		match(m_RoughnessMap, source.m_RoughnessMap);
		match(m_MetallicMap, source.m_MetallicMap);
		AlbedoMapPath = source.AlbedoMapPath;
		NormalMapPath = source.NormalMapPath;
		MetallicRoughnessMapPath = source.MetallicRoughnessMapPath;
		OcclusionMapPath = source.OcclusionMapPath;
		EmissiveMapPath = source.EmissiveMapPath;
		RoughnessMapPath = source.RoughnessMapPath;
		MetallicMapPath = source.MetallicMapPath;

		if (m_Shader != source.m_Shader)
		{
			m_Shader = source.m_Shader;
			m_BindingSetDirty = true;
			m_SettingsDirty = true;
		}
		ShaderPath = source.ShaderPath;
		if (m_ShaderValues != source.m_ShaderValues)
		{
			m_ShaderValues = source.m_ShaderValues;
			m_SettingsDirty = true;
		}
		bool texturesMatch = m_ShaderTextures.size() == source.m_ShaderTextures.size();
		for (auto mine = m_ShaderTextures.cbegin(), theirs = source.m_ShaderTextures.cbegin(); texturesMatch && mine != m_ShaderTextures.cend(); ++mine, ++theirs)
			texturesMatch = mine->first == theirs->first && mine->second.Texture == theirs->second.Texture && mine->second.Path == theirs->second.Path;
		if (!texturesMatch)
		{
			m_ShaderTextures = source.m_ShaderTextures;
			m_BindingSetDirty = true;
		}
	}

}
