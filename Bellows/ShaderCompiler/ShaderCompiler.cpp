#include "ShaderCompiler.h"

#include <glslang/Public/ResourceLimits.h>
#include <glslang/Public/ShaderLang.h>
#include <SPIRV/GlslangToSpv.h>

#include <memory>
#include <mutex>

namespace Bellows::ShaderCompiler {

	namespace {

		// glslang's process-wide tables, made once and kept for the program's life.
		void InitializeGlslang()
		{
			static std::once_flag once;
			std::call_once(once, []() { glslang::InitializeProcess(); });
		}

		// Finds the files the engine's shaders #include: BellowsCustom.glsl is the one made for this shader,
		// every other name is an engine include, from the shaders built into this library.
		class Includer : public glslang::TShader::Includer
		{
		public:
			explicit Includer(const std::string& custom) : m_Custom(custom) {}

			IncludeResult* includeLocal(const char* headerName, const char* includerName, size_t depth) override
			{
				return Find(headerName, includerName, depth);
			}
			IncludeResult* includeSystem(const char* headerName, const char* includerName, size_t depth) override
			{
				return Find(headerName, includerName, depth);
			}
			void releaseInclude(IncludeResult* result) override
			{
				delete result;
			}
		private:
			IncludeResult* Find(const char* headerName, const char*, size_t)
			{
				const std::string name = headerName;
				if (name == "BellowsCustom.glsl")
					return new IncludeResult(name, m_Custom.data(), m_Custom.size(), nullptr);
				const std::string_view source = GetEngineShaderSource("Include/" + name);
				if (source.empty())
					return nullptr;
				return new IncludeResult(name, source.data(), source.size(), nullptr);
			}
		private:
			const std::string& m_Custom;
		};

	}

	void Register()
	{
		CustomShaders::SetCompiler(&Compile);
	}

	CustomShaders::CompileResult Compile(CustomShaderStage stage, const std::string& include)
	{
		InitializeGlslang();
		CustomShaders::CompileResult result;

		const char* fileName = GetCustomShaderStageFile(stage);
		const std::string_view source = GetEngineShaderSource(fileName);
		if (source.empty())
		{
			result.Errors = std::string("ERROR: the engine shader ") + fileName + " isn't built into this program";
			return result;
		}

		const CustomShaderStageType type = GetCustomShaderStageType(stage);
		const EShLanguage language = type == CustomShaderStageType::Vertex ? EShLangVertex
			: type == CustomShaderStageType::Compute ? EShLangCompute : EShLangFragment;
		glslang::TShader shader(language);
		const char* text = source.data();
		const int length = static_cast<int>(source.size());
		shader.setStringsWithLengthsAndNames(&text, &length, &fileName, 1);
		shader.setPreamble("#define BELLOWS_CUSTOM 1\n");
		shader.setEnvInput(glslang::EShSourceGlsl, language, glslang::EShClientVulkan, 100);
		shader.setEnvClient(glslang::EShClientVulkan, glslang::EShTargetVulkan_1_3);
		shader.setEnvTarget(glslang::EShTargetSpv, glslang::EShTargetSpv_1_6);
		shader.setEntryPoint("main");

		Includer includer(include);
		const EShMessages messages = static_cast<EShMessages>(EShMsgSpvRules | EShMsgVulkanRules);
		if (!shader.parse(GetDefaultResources(), 460, false, messages, includer))
		{
			result.Errors = shader.getInfoLog();
			return result;
		}

		glslang::TProgram program;
		program.addShader(&shader);
		if (!program.link(messages))
		{
			result.Errors = program.getInfoLog();
			return result;
		}

		glslang::SpvOptions options;
		options.generateDebugInfo = false;
		options.disableOptimizer = true;
		glslang::GlslangToSpv(*program.getIntermediate(language), result.Spirv, &options);
		if (result.Spirv.empty())
			result.Errors = std::string("ERROR: glslang made no SPIR-V for ") + fileName;
		return result;
	}

}
