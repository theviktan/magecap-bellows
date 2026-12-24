#pragma once

#include "Bellows/Core/Base.h"

#include <glm/glm.hpp>
#include <nvrhi/nvrhi.h>

#include <array>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Bellows {

	// Custom shaders (.bshader): a material's own surface code, in GLSL, the way Godot's shaders are
	// written. A file names its kind (shader_type surface), its settings (uniform float speed = 1.0;),
	// and its code: a surface() that changes ALBEDO, ALPHA, NORMAL, ROUGHNESS, METALLIC, EMISSION and
	// OCCLUSION, and an optional vertex() that moves VERTEX and NORMAL. The engine keeps the lighting,
	// shadows, fog and reflections: the code goes into the custom paths (#ifdef BELLOWS_CUSTOM) of the
	// engine's own mesh shaders, compiled once per stage below, so it never falls behind them.
	//
	// The editor compiles them (BellowsShaderCompiler, glslang, registered with CustomShaders::SetCompiler)
	// into the import cache; exported games load the compiled shaders from their pack and carry no
	// compiler. Without either, a material with a custom shader draws as its plain self.

	// The engine's shaders a custom shader is compiled into, one compiled shader each.
	enum class CustomShaderStage : uint8_t
	{
		MeshVertex = 0,			// Mesh.vert
		SkinnedVertex,			// MeshSkinned.vert
		Prepass,				// DepthNormal.frag
		Surface,				// PBR.frag: the opaque and transparent passes
		ShadowVertex,			// Shadow.vert
		ShadowSkinnedVertex,	// ShadowSkinned.vert
		Shadow,					// Shadow.frag
		Count
	};
	constexpr size_t c_CustomShaderStageCount = static_cast<size_t>(CustomShaderStage::Count);

	// The engine shader file a stage compiles ("Mesh.vert"), and whether it's a vertex shader.
	const char* GetCustomShaderStageFile(CustomShaderStage stage);
	bool IsCustomShaderVertexStage(CustomShaderStage stage);

	enum class ShaderSettingType : uint8_t
	{
		Float = 0,
		Int,
		Bool,
		Vec2,
		Vec3,
		Vec4,
		Texture,		// sampler2D
	};

	// How the editor shows a setting: a plain number, a color picker (vec3 and vec4) or a slider.
	enum class ShaderSettingHint : uint8_t
	{
		None = 0,
		Color,
		Range,
	};

	// What a texture setting reads while it has no texture.
	enum class ShaderTextureDefault : uint8_t
	{
		White = 0,
		Black,
		Normal,		// A flat normal map
	};

	// One uniform of a custom shader.
	struct ShaderSetting
	{
		std::string Name;
		ShaderSettingType Type = ShaderSettingType::Float;
		ShaderSettingHint Hint = ShaderSettingHint::None;
		float Min = 0.0f;			// A range's ends
		float Max = 1.0f;
		glm::vec4 Default { 0.0f };	// Numbers in x to w (bool and int as 0 and 1, whole numbers)
		ShaderTextureDefault TextureDefault = ShaderTextureDefault::White;
		uint32_t Offset = 0;		// Numbers: bytes into the settings block (std140)
		uint32_t TextureSlot = 0;	// Textures: 0 to c_MaxTextures - 1
		uint32_t Line = 0;			// In the file, from 1

		uint32_t GetComponentCount() const;	// 1 to 4 for numbers, 0 for a texture
	};

	// A problem with a .bshader, at a line of it (from 1; 0 for the whole file).
	struct ShaderMessage
	{
		uint32_t Line = 0;
		std::string Text;
	};

	// What a .bshader says, before it's compiled: its settings and code, or what's wrong with it.
	struct ShaderDescription
	{
		std::vector<ShaderSetting> Settings;
		uint32_t BlockSize = 0;		// Bytes of the numbers' std140 block, 0 without numbers
		uint32_t TextureCount = 0;
		bool Unlit = false;			// render_mode unlit: shown as ALBEDO plus EMISSION, no lights

		std::string Helpers;		// Code outside vertex() and surface() (functions, constants), with #line marks
		std::string VertexBody;		// Inside vertex()'s braces, with a #line mark; empty without one
		std::string SurfaceBody;	// Inside surface()'s braces, with a #line mark
		bool HasVertex = false;

		std::vector<ShaderMessage> Errors;

		bool IsValid() const { return Errors.empty(); }
		const ShaderSetting* FindSetting(std::string_view name) const;
	};

	namespace CustomShaders {

		// A material's custom settings live in set 1, after its own bindings (SceneBindings.glsl's 0 to 8).
		constexpr uint32_t c_SettingsBinding = 9;
		constexpr uint32_t c_FirstTextureBinding = 10;
		constexpr uint32_t c_MaxSettingsBytes = 256;
		constexpr uint32_t c_MaxTextures = 4;
		constexpr uint32_t c_MaxSourceBytes = 256 * 1024;
		// What a compiled custom shader in the import cache is: a change to how the code is put into the
		// engine's shaders, or to the cache file, moves it. The engine's own shaders are hashed separately.
		constexpr uint32_t c_ImportVersion = 1;
		// TIME goes back to 0 after this many seconds, so shaders keep float precision in long sessions.
		constexpr double c_TimeRollover = 3600.0;

		// Reads a .bshader's text. Never fails: what's wrong is in the description's Errors.
		ShaderDescription Parse(std::string_view text);
		// A new .bshader's text: a setting, and vertex() and surface() with notes on what they can change.
		std::string_view GetBlankSource();

		// The BellowsCustom.glsl the engine's shaders include for one stage: the settings' block and
		// textures, the built-in names (ALBEDO, TIME and so on), the helpers and the stage's function.
		// 'fileName' is what compile errors name ("Dissolve.bshader").
		std::string MakeInclude(const ShaderDescription& description, CustomShaderStage stage, std::string_view fileName);

		// The editor's compiler: the engine shader for 'stage' compiled with BELLOWS_CUSTOM and 'include'.
		// Spirv is empty when it failed, with glslang's messages in Errors.
		struct CompileResult
		{
			std::vector<uint32_t> Spirv;
			std::string Errors;
		};
		using CompileFunction = CompileResult (*)(CustomShaderStage stage, const std::string& include);
		void SetCompiler(CompileFunction compile);
		bool HasCompiler();

		// The seconds TIME reads now: the frames' time since the engine started, back to 0 every
		// c_TimeRollover. It moves with each frame's timestep (Application), as the game does, so a fixed
		// timestep (headless runs, recordings) plays shaders in step with everything else.
		float GetTime();
		void AdvanceTime(double seconds);

		// Turns glslang's messages into the ones about the .bshader ("Dissolve.bshader:15: 'x' :
		// undeclared identifier"), without the follow-on ones it adds after a first error.
		std::vector<std::string> FilterCompileErrors(std::string_view errors, std::string_view fileName);
	}

	// A hash of the engine's mesh shaders and their includes, made by the build (cmake/BellowsEmbedFiles.cmake).
	std::string_view GetEngineShaderHash();

	// A loaded custom shader: its description and, when compiled, a GPU shader for each stage.
	class CustomShader
	{
	public:
		// Loads a .bshader by asset path: its compiled shaders from the import cache (or an exported game's
		// pack), or compiled now when the editor's compiler is registered (and then cached).
		static Ref<CustomShader> Load(const std::string& assetPath);
		// The same for a file named by its absolute path ('assetPath' names it in messages): the exporter
		// packs the shaders of a project that needn't be the open one.
		static Ref<CustomShader> Load(const std::string& assetPath, const std::filesystem::path& file);
		// One made from text (tests, and the editor's checks); 'assetPath' names it in messages.
		static Ref<CustomShader> FromSource(const std::string& assetPath, std::string_view text);

		const std::string& GetPath() const { return m_Path; }
		const ShaderDescription& GetDescription() const { return m_Description; }
		// Compiled for every stage, so the passes can draw with it.
		bool IsReady() const { return m_Ready; }
		// Why it isn't ready, one problem a line ("Dissolve.bshader:15: ..."); empty when it is.
		const std::vector<std::string>& GetErrors() const { return m_Errors; }
		// Different for every shader loaded, so pipelines made for one are never used for another.
		uint64_t GetID() const { return m_ID; }

		// The stage's GPU shader, made on first use; null when it isn't ready.
		nvrhi::IShader* GetShader(CustomShaderStage stage);
		// The compiled stages, for the import cache and tests.
		const std::array<std::vector<uint32_t>, c_CustomShaderStageCount>& GetSpirv() const { return m_Spirv; }

		// The compiled shaders as the import cache keeps them, and back (false for a damaged file).
		static std::vector<uint8_t> SaveCompiled(const std::array<std::vector<uint32_t>, c_CustomShaderStageCount>& spirv);
		static bool LoadCompiled(std::span<const uint8_t> bytes, std::array<std::vector<uint32_t>, c_CustomShaderStageCount>& spirv);
		// What a compiled shader's cache name depends on besides its file: the engine's shaders.
		static std::string GetCacheDetails();

		// Takes on a newer load of the same file: its settings, code, errors and a new ID, so every
		// material holding this shader (loaded, made by a script, or a copy) draws the new one. Main thread.
		void TakeFrom(CustomShader& newer);
	private:
		CustomShader(std::string path, std::string_view text);
		bool Compile();
	private:
		std::string m_Path;
		ShaderDescription m_Description;
		std::array<std::vector<uint32_t>, c_CustomShaderStageCount> m_Spirv;
		std::array<nvrhi::ShaderHandle, c_CustomShaderStageCount> m_Shaders;
		std::vector<std::string> m_Errors;
		uint64_t m_ID = 0;
		bool m_Ready = false;
	};

}
