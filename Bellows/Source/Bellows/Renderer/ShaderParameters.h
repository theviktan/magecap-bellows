#pragma once

#include "Bellows/Core/Base.h"
#include "Bellows/Renderer/CustomShader.h"
#include "Bellows/Renderer/Texture.h"

#include <glm/glm.hpp>
#include <nvrhi/nvrhi.h>

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace Bellows {

	// What uses a custom shader holds: the shader, and the values it gives the shader's settings. Materials
	// hold one for a surface shader; sprites, particle emitters and screen effects hold one for their kind.
	// A shader of another kind, or one that didn't compile, isn't used: what holds it draws as it would
	// without one.
	class ShaderParameters
	{
	public:
		struct ShaderTexture
		{
			std::string Path;
			Ref<Texture2D> Texture;

			bool operator==(const ShaderTexture& other) const { return Path == other.Path && Texture == other.Texture; }
		};

		explicit ShaderParameters(CustomShaderKind kind = CustomShaderKind::Surface) : m_Kind(kind) {}

		// The kind of shader this takes.
		CustomShaderKind GetKind() const { return m_Kind; }

		const Ref<CustomShader>& GetShader() const { return m_Shader; }
		void SetShader(Ref<CustomShader> shader);
		// A shader of the right kind that compiled, so it can draw.
		bool HasReadyShader() const;
		// Why the shader isn't used, one problem a line: its own errors, or that it's of another kind. Empty
		// without a shader, or with one that's used.
		std::vector<std::string> GetErrors() const;
		std::string ShaderPath;		// Its asset path, for saving; kept when the file can't be loaded

		// The shader's settings this sets, by name: numbers in x to w (bool and int as 0 and 1, whole
		// numbers), and textures with their asset paths. A setting it doesn't set reads its default. Values
		// are kept for names the shader doesn't have (yet), so a file edited back keeps them.
		const std::map<std::string, glm::vec4>& GetValues() const { return m_Values; }
		void SetValue(const std::string& name, const glm::vec4& value);
		void ClearValue(const std::string& name);
		// What a setting reads: this value, else the shader's default; nothing for a name the shader
		// hasn't got, or a texture.
		std::optional<glm::vec4> GetValue(const std::string& name) const;

		const std::map<std::string, ShaderTexture>& GetTextures() const { return m_Textures; }
		void SetTexture(const std::string& name, std::string path, Ref<Texture2D> texture);
		void ClearTexture(const std::string& name);

		// Takes the shader, path, values and textures of 'other' (not its kind), moving only the versions
		// of what changed.
		void CopyFrom(const ShaderParameters& other);

		// The settings block as the shader reads it (std140): each number setting's value, else its default;
		// zeros without a ready shader.
		std::array<uint8_t, CustomShaders::c_MaxSettingsBytes> PackSettings() const;
		// The texture for each of the shader's texture slots: the one set, else its default (white, black or
		// a flat normal map); white for slots it doesn't use, or without a ready shader. Main thread, with
		// the renderer running.
		std::array<nvrhi::ITexture*, CustomShaders::c_MaxTextures> GetSlotTextures() const;

		// Move whenever what they cover changes: the settings block (values, or the shader), and the
		// bindings (textures, or the shader). Different for every change anywhere, so a copy has the same
		// versions as what it was copied from only while it's the same. A shader reloaded in place keeps
		// the versions and takes a new ID (CustomShader::TakeFrom): compare that too.
		uint64_t GetSettingsVersion() const { return m_SettingsVersion; }
		uint64_t GetBindingsVersion() const { return m_BindingsVersion; }
	private:
		void SettingsChanged();
		void BindingsChanged();
	private:
		CustomShaderKind m_Kind;
		Ref<CustomShader> m_Shader;
		std::map<std::string, glm::vec4> m_Values;
		std::map<std::string, ShaderTexture> m_Textures;
		uint64_t m_SettingsVersion = 0;
		uint64_t m_BindingsVersion = 0;
	};

	// The GPU's copy of a ShaderParameters' settings block, uploaded when it changes, for whatever draws
	// with the shader. Main thread.
	class ShaderSettingsBuffer
	{
	public:
		// Uploads the block if the settings changed since the last call and gives the buffer to bind at
		// CustomShaders::c_SettingsBinding: this one with a ready shader, else the renderer's empty one.
		nvrhi::IBuffer* Update(nvrhi::ICommandList* commandList, const ShaderParameters& parameters, const std::string& debugName);
		// The binding set items for set 1's bindings c_SettingsBinding to c_FirstTextureBinding +
		// c_MaxTextures - 1, and, given a sampler, c_SamplerBinding (every kind but surface, whose textures
		// use the material's own sampler). Call Update first in the frame.
		void AddBindings(nvrhi::BindingSetDesc& desc, const ShaderParameters& parameters, nvrhi::ISampler* sampler = nullptr) const;
	private:
		nvrhi::BufferHandle m_Buffer;
		uint64_t m_UploadedVersion = 0;
		uint64_t m_UploadedShaderID = 0;
		bool m_Uploaded = false;
		bool m_UsingBuffer = false;
	};

}
