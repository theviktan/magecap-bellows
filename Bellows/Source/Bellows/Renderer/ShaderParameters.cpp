#include "bwpch.h"
#include "Bellows/Renderer/ShaderParameters.h"

#include "Bellows/Renderer/Renderer.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <filesystem>

namespace Bellows {

	namespace {

		// Versions come from one counter, so two holders share a version only by copying it.
		std::atomic<uint64_t> s_NextVersion { 1 };

	}

	void ShaderParameters::SetShader(Ref<CustomShader> shader)
	{
		if (shader == m_Shader)
			return;
		m_Shader = std::move(shader);
		SettingsChanged();
		BindingsChanged();
	}

	bool ShaderParameters::HasReadyShader() const
	{
		return m_Shader && m_Shader->IsReady() && m_Shader->GetKind() == m_Kind;
	}

	std::vector<std::string> ShaderParameters::GetErrors() const
	{
		if (!m_Shader)
			return {};
		if (m_Shader->GetKind() != m_Kind)
		{
			const std::string fileName = std::filesystem::path(m_Shader->GetPath()).filename().string();
			return { fileName + " is a " + GetCustomShaderKindName(m_Shader->GetKind()) + " shader: this takes a "
				+ std::string(GetCustomShaderKindName(m_Kind)) + " shader" };
		}
		return m_Shader->GetErrors();
	}

	void ShaderParameters::SetValue(const std::string& name, const glm::vec4& value)
	{
		const auto found = m_Values.find(name);
		if (found != m_Values.end() && found->second == value)
			return;
		m_Values[name] = value;
		SettingsChanged();
	}

	void ShaderParameters::ClearValue(const std::string& name)
	{
		if (m_Values.erase(name) > 0)
			SettingsChanged();
	}

	std::optional<glm::vec4> ShaderParameters::GetValue(const std::string& name) const
	{
		if (!m_Shader)
			return std::nullopt;
		const ShaderSetting* setting = m_Shader->GetDescription().FindSetting(name);
		if (!setting || setting->Type == ShaderSettingType::Texture)
			return std::nullopt;
		const auto found = m_Values.find(name);
		return found != m_Values.end() ? found->second : setting->Default;
	}

	void ShaderParameters::SetTexture(const std::string& name, std::string path, Ref<Texture2D> texture)
	{
		ShaderTexture value { std::move(path), std::move(texture) };
		const auto found = m_Textures.find(name);
		if (found != m_Textures.end() && found->second == value)
			return;
		m_Textures[name] = std::move(value);
		BindingsChanged();
	}

	void ShaderParameters::ClearTexture(const std::string& name)
	{
		if (m_Textures.erase(name) > 0)
			BindingsChanged();
	}

	void ShaderParameters::CopyFrom(const ShaderParameters& other)
	{
		if (this == &other)
			return;
		ShaderPath = other.ShaderPath;
		bool settings = false;
		bool bindings = false;
		if (m_Shader != other.m_Shader)
		{
			m_Shader = other.m_Shader;
			settings = true;
			bindings = true;
		}
		if (m_Values != other.m_Values)
		{
			m_Values = other.m_Values;
			settings = true;
		}
		if (m_Textures != other.m_Textures)
		{
			m_Textures = other.m_Textures;
			bindings = true;
		}
		if (settings)
			m_SettingsVersion = other.m_SettingsVersion;
		if (bindings)
			m_BindingsVersion = other.m_BindingsVersion;
	}

	std::array<uint8_t, CustomShaders::c_MaxSettingsBytes> ShaderParameters::PackSettings() const
	{
		std::array<uint8_t, CustomShaders::c_MaxSettingsBytes> bytes {};
		if (!HasReadyShader())
			return bytes;
		for (const ShaderSetting& setting : m_Shader->GetDescription().Settings)
		{
			if (setting.Type == ShaderSettingType::Texture)
				continue;
			const auto found = m_Values.find(setting.Name);
			const glm::vec4 value = found != m_Values.end() ? found->second : setting.Default;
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
		return bytes;
	}

	std::array<nvrhi::ITexture*, CustomShaders::c_MaxTextures> ShaderParameters::GetSlotTextures() const
	{
		nvrhi::ITexture* white = Renderer::GetWhiteTexture()->GetHandle();
		std::array<nvrhi::ITexture*, CustomShaders::c_MaxTextures> textures;
		textures.fill(white);
		if (!HasReadyShader())
			return textures;
		for (const ShaderSetting& setting : m_Shader->GetDescription().Settings)
		{
			if (setting.Type != ShaderSettingType::Texture)
				continue;
			nvrhi::ITexture* fallback = setting.TextureDefault == ShaderTextureDefault::Black ? Renderer::GetBlackTexture()->GetHandle()
				: setting.TextureDefault == ShaderTextureDefault::Normal ? Renderer::GetFlatNormalTexture()->GetHandle() : white;
			const auto found = m_Textures.find(setting.Name);
			// A texture still loading, or one the GPU refused, has no handle yet.
			const Ref<Texture2D> texture = found != m_Textures.end() ? found->second.Texture : nullptr;
			textures[setting.TextureSlot] = texture && texture->GetHandle() ? texture->GetHandle() : fallback;
		}
		return textures;
	}

	void ShaderParameters::SettingsChanged()
	{
		m_SettingsVersion = s_NextVersion++;
	}

	void ShaderParameters::BindingsChanged()
	{
		m_BindingsVersion = s_NextVersion++;
	}

	nvrhi::IBuffer* ShaderSettingsBuffer::Update(nvrhi::ICommandList* commandList, const ShaderParameters& parameters, const std::string& debugName)
	{
		m_UsingBuffer = parameters.HasReadyShader();
		if (!m_UsingBuffer)
			return Renderer::GetEmptyCustomSettingsBuffer();
		const uint64_t shaderID = parameters.GetShader()->GetID();
		if (!m_Buffer)
		{
			m_Buffer = Renderer::GetDevice()->createBuffer(nvrhi::BufferDesc()
				.setByteSize(CustomShaders::c_MaxSettingsBytes)
				.setIsConstantBuffer(true)
				.setInitialState(nvrhi::ResourceStates::ConstantBuffer)
				.setKeepInitialState(true)
				.setDebugName(debugName));
			m_Uploaded = false;
		}
		if (!m_Uploaded || m_UploadedVersion != parameters.GetSettingsVersion() || m_UploadedShaderID != shaderID)
		{
			const std::array<uint8_t, CustomShaders::c_MaxSettingsBytes> bytes = parameters.PackSettings();
			commandList->writeBuffer(m_Buffer, bytes.data(), bytes.size());
			m_UploadedVersion = parameters.GetSettingsVersion();
			m_UploadedShaderID = shaderID;
			m_Uploaded = true;
		}
		return m_Buffer;
	}

	void ShaderSettingsBuffer::AddBindings(nvrhi::BindingSetDesc& desc, const ShaderParameters& parameters, nvrhi::ISampler* sampler) const
	{
		nvrhi::IBuffer* settings = m_UsingBuffer && m_Buffer ? m_Buffer.Get() : Renderer::GetEmptyCustomSettingsBuffer();
		desc.addItem(nvrhi::BindingSetItem::ConstantBuffer(CustomShaders::c_SettingsBinding, settings));
		const std::array<nvrhi::ITexture*, CustomShaders::c_MaxTextures> textures = parameters.GetSlotTextures();
		for (uint32_t slot = 0; slot < CustomShaders::c_MaxTextures; slot++)
			desc.addItem(nvrhi::BindingSetItem::Texture_SRV(CustomShaders::c_FirstTextureBinding + slot, textures[slot]));
		if (sampler)
			desc.addItem(nvrhi::BindingSetItem::Sampler(CustomShaders::c_SamplerBinding, sampler));
	}

}
