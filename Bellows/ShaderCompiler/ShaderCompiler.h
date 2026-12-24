#pragma once

#include "Bellows/Renderer/CustomShader.h"

#include <string>
#include <string_view>

namespace Bellows::ShaderCompiler {

	// Compiles custom shaders (.bshader) with glslang. The engine's mesh shaders and their includes are
	// built into this library, so the editor needs no shader files beside it; exported games don't link it
	// and load compiled shaders from their pack instead.

	// Registers Compile with CustomShaders::SetCompiler. The editor and the tests call it at startup.
	void Register();

	// The engine shader for 'stage' with BELLOWS_CUSTOM defined, its BellowsCustom.glsl being 'include',
	// to SPIR-V for Vulkan 1.3, as the build compiles the built-in shaders.
	CustomShaders::CompileResult Compile(CustomShaderStage stage, const std::string& include);

}

namespace Bellows {

	// An engine shader file's text as it was built in ("PBR.frag", "Include/Common.glsl"), or empty.
	std::string_view GetEngineShaderSource(std::string_view name);

}
