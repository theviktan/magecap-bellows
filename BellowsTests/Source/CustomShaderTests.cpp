#include <doctest/doctest.h>

#include "TestUtilities.h"

#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Asset/MeshImporter.h"
#include "Bellows/Asset/ShaderParameterFiles.h"
#include "Bellows/Core/FileSystem.h"
#include "Bellows/Math/Math.h"
#include "Bellows/Renderer/CustomShader.h"
#include "Bellows/Renderer/RenderDevice.h"
#include "Bellows/Renderer/Renderer.h"
#include "Bellows/Renderer/SceneRenderer.h"
#include "Bellows/Renderer/ShaderParameters.h"
#include "Bellows/Scene/Components.h"
#include "Bellows/Scene/Scene.h"
#include "Bellows/Scene/SceneSerializer.h"
#include "Bellows/Scene/SpriteSystem.h"
#include "Bellows/Serialization/JsonUtils.h"
#include "ShaderCompiler.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

using namespace Bellows;

namespace {

	constexpr const char* c_Dissolve = R"(shader_type surface;

// Burns a hole through the surface where its noise falls under 'amount'.
uniform float amount : range(0.0, 1.0) = 0.25;
uniform vec4 edge_color : color = vec4(1.0, 0.4, 0.1, 1.0);
uniform float edge_width = 0.05;
uniform sampler2D noise : white;

float wave(float x)
{
	return sin(x * 3.0 + TIME);
}

void vertex()
{
	VERTEX += NORMAL * 0.01 * wave(VERTEX.y);
}

void surface()
{
	float n = texture(noise, UV).r;
	if (n < amount)
		discard;
	EMISSION += edge_color.rgb * step(n, amount + edge_width);
}
)";

	bool HasErrorAt(const ShaderDescription& description, uint32_t line, const std::string& words)
	{
		return std::any_of(description.Errors.begin(), description.Errors.end(),
			[&](const ShaderMessage& message) { return message.Line == line && message.Text.find(words) != std::string::npos; });
	}

}

TEST_CASE("A .bshader's settings, functions and render modes are read, with std140 offsets")
{
	const ShaderDescription description = CustomShaders::Parse(c_Dissolve);
	REQUIRE_MESSAGE(description.IsValid(), (description.Errors.empty() ? std::string() : description.Errors[0].Text));
	REQUIRE(description.Settings.size() == 4);

	const ShaderSetting* amount = description.FindSetting("amount");
	REQUIRE(amount);
	CHECK(amount->Type == ShaderSettingType::Float);
	CHECK(amount->Hint == ShaderSettingHint::Range);
	CHECK(amount->Min == 0.0f);
	CHECK(amount->Max == 1.0f);
	CHECK(amount->Default.x == doctest::Approx(0.25f));
	CHECK(amount->Offset == 0);
	CHECK(amount->Line == 4);

	// std140: the vec4 starts on the next 16-byte boundary, and the float after it right behind it.
	const ShaderSetting* edge = description.FindSetting("edge_color");
	REQUIRE(edge);
	CHECK(edge->Hint == ShaderSettingHint::Color);
	CHECK(edge->Offset == 16);
	CHECK(edge->Default == glm::vec4(1.0f, 0.4f, 0.1f, 1.0f));
	CHECK(description.FindSetting("edge_width")->Offset == 32);
	CHECK(description.BlockSize == 48);

	const ShaderSetting* noise = description.FindSetting("noise");
	REQUIRE(noise);
	CHECK(noise->Type == ShaderSettingType::Texture);
	CHECK(noise->TextureSlot == 0);
	CHECK(noise->TextureDefault == ShaderTextureDefault::White);
	CHECK(description.TextureCount == 1);

	CHECK(description.HasVertex);
	CHECK(description.Kind == CustomShaderKind::Surface);
	CHECK(description.GetBody(CustomShaderEntry::Vertex).find("VERTEX += NORMAL") != std::string::npos);
	CHECK(description.GetBody(CustomShaderEntry::Surface).find("discard") != std::string::npos);
	CHECK(description.HasEntry(CustomShaderEntry::Surface));
	CHECK_FALSE(description.HasEntry(CustomShaderEntry::Fragment));
	CHECK(description.Helpers.find("float wave(float x)") != std::string::npos);
	CHECK_FALSE(description.Unlit);

	const ShaderDescription unlit = CustomShaders::Parse("shader_type surface;\nrender_mode unlit;\nvoid surface() { ALBEDO = vec3(1.0); }\n");
	CHECK(unlit.IsValid());
	CHECK(unlit.Unlit);
	CHECK_FALSE(unlit.HasVertex);
}

TEST_CASE("Godot's hint names are read too, and defaults fill vectors")
{
	const ShaderDescription description = CustomShaders::Parse(R"(shader_type surface;
uniform vec3 tint : source_color;
uniform float speed : hint_range(0, 10, 0.5) = 2;
uniform vec2 scroll = vec2(0.5);
uniform int bands = 3;
uniform bool flip = true;
uniform sampler2D detail : hint_normal;
uniform sampler2D mask : hint_default_black;
void surface() {}
)");
	REQUIRE(description.IsValid());
	CHECK(description.FindSetting("tint")->Default == glm::vec4(1.0f));	// A color starts white
	CHECK(description.FindSetting("speed")->Max == 10.0f);
	CHECK(description.FindSetting("speed")->Default.x == 2.0f);
	CHECK(description.FindSetting("scroll")->Default == glm::vec4(0.5f, 0.5f, 0.0f, 0.0f));
	CHECK(description.FindSetting("bands")->Default.x == 3.0f);
	CHECK(description.FindSetting("flip")->Default.x == 1.0f);
	CHECK(description.FindSetting("detail")->TextureDefault == ShaderTextureDefault::Normal);
	CHECK(description.FindSetting("mask")->TextureDefault == ShaderTextureDefault::Black);
	CHECK(description.FindSetting("mask")->TextureSlot == 1);
}

TEST_CASE("A setting takes several hints, and a color texture is marked as one")
{
	const ShaderDescription description = CustomShaders::Parse(R"(shader_type surface;
uniform sampler2D albedo_texture : source_color, hint_default_black;
uniform sampler2D bumps : hint_normal;
uniform sampler2D mask;
uniform float level : hint_range(0.0, 2.0, 0.1) = 1.5;
void surface() {}
)");
	REQUIRE(description.IsValid());
	CHECK(description.FindSetting("albedo_texture")->Hint == ShaderSettingHint::Color);
	CHECK(description.FindSetting("albedo_texture")->TextureDefault == ShaderTextureDefault::Black);
	CHECK(description.FindSetting("bumps")->Hint == ShaderSettingHint::None);
	CHECK(description.FindSetting("mask")->Hint == ShaderSettingHint::None);
	CHECK(description.FindSetting("level")->Max == 2.0f);

	const auto errorFor = [](const char* line)
	{
		const ShaderDescription broken = CustomShaders::Parse(std::string("shader_type surface;\n") + line + "\nvoid surface() {}\n");
		return broken.Errors.empty() ? std::string() : broken.Errors.front().Text;
	};
	CHECK(errorFor("uniform sampler2D t : filter_nearest;").find("Texture Filter") != std::string::npos);
	CHECK(errorFor("uniform sampler2D t : white, black;").find("can't be used here") != std::string::npos);
	CHECK(errorFor("uniform vec4 c : color, color;").find("can't be used here") != std::string::npos);
	CHECK(errorFor("uniform sampler2D n : color, normal;").find("directions") != std::string::npos);
	CHECK(errorFor("uniform float f : ;").find("followed by a hint") != std::string::npos);
	CHECK(errorFor("uniform float f : color;").find("vec3, vec4 or sampler2D") != std::string::npos);
}

TEST_CASE("The blank shader and every starter in Resources/Shaders compile")
{
	REQUIRE(CustomShaders::HasCompiler());
	const Ref<CustomShader> blank = CustomShader::FromSource("NewShader.bshader", CustomShaders::GetBlankSource());
	CHECK_MESSAGE(blank->IsReady(), (blank->GetErrors().empty() ? std::string() : blank->GetErrors().front()));
	const Ref<CustomShader> blankSprite = CustomShader::FromSource("NewSpriteShader.bshader", CustomShaders::GetBlankSource(CustomShaderKind::Sprite));
	CHECK_MESSAGE(blankSprite->IsReady(), (blankSprite->GetErrors().empty() ? std::string() : blankSprite->GetErrors().front()));
	CHECK(blankSprite->GetKind() == CustomShaderKind::Sprite);

	const std::filesystem::path folder = std::filesystem::path(BELLOWS_SOURCE_DIR) / "Resources" / "Shaders";
	std::vector<std::string> names;
	for (const auto& entry : std::filesystem::directory_iterator(folder))
	{
		if (entry.path().extension() != ".bshader")
			continue;
		std::ifstream file(entry.path(), std::ios::binary);
		std::stringstream text;
		text << file.rdbuf();
		const Ref<CustomShader> shader = CustomShader::FromSource(entry.path().filename().string(), text.str());
		CHECK_MESSAGE(shader->IsReady(), entry.path().filename().string() << ": " << (shader->GetErrors().empty() ? std::string() : shader->GetErrors().front()));
		names.push_back(entry.path().stem().string());
	}
	std::sort(names.begin(), names.end());
	CHECK(names == std::vector<std::string> { "Black and White", "Depth Haze", "Dissolve", "Energy Ribbon", "Orbit", "Pixelate", "Scrolling Water", "Sprite Dissolve", "Sprite Flash", "Sprite Outline", "Sprite Sway", "Toon", "Twinkle", "Vignette", "Wind Gust", "Wind Sway" });
}

TEST_CASE("A .bshader's mistakes are named at their lines")
{
	CHECK(HasErrorAt(CustomShaders::Parse("void surface() {}\n"), 1, "such as 'shader_type surface;'"));
	CHECK(HasErrorAt(CustomShaders::Parse("shader_type surface;\n"), 0, "needs a 'void surface()'"));
	CHECK(HasErrorAt(CustomShaders::Parse("shader_type water;\nvoid surface() {}\n"), 1, "isn't a shader type"));
	CHECK(HasErrorAt(CustomShaders::Parse("shader_type surface;\nrender_mode shiny;\nvoid surface() {}\n"), 2, "'shiny' isn't a render mode"));
	CHECK(HasErrorAt(CustomShaders::Parse("shader_type surface;\nuniform mat4 m;\nvoid surface() {}\n"), 2, "isn't a setting type"));
	CHECK(HasErrorAt(CustomShaders::Parse("shader_type surface;\nuniform float ALBEDO;\nvoid surface() {}\n"), 2, "a name the shader already uses"));
	CHECK(HasErrorAt(CustomShaders::Parse("shader_type surface;\nuniform float u_Material;\nvoid surface() {}\n"), 2, "a name the shader already uses"));
	CHECK(HasErrorAt(CustomShaders::Parse("shader_type surface;\nuniform float a;\nuniform int a;\nvoid surface() {}\n"), 3, "already a setting"));
	CHECK(HasErrorAt(CustomShaders::Parse("shader_type surface;\nuniform float a : color;\nvoid surface() {}\n"), 2, "can be a color"));
	CHECK(HasErrorAt(CustomShaders::Parse("shader_type surface;\nuniform float a : range(2, 1);\nvoid surface() {}\n"), 2, "high above low"));
	CHECK(HasErrorAt(CustomShaders::Parse("shader_type surface;\nuniform int a = 1.5;\nvoid surface() {}\n"), 2, "whole number"));
	CHECK(HasErrorAt(CustomShaders::Parse("shader_type surface;\nuniform vec3 a = vec3(1, 2);\nvoid surface() {}\n"), 2, "vec3(3 numbers)"));
	CHECK(HasErrorAt(CustomShaders::Parse("shader_type surface;\nuniform sampler2D a = 1;\nvoid surface() {}\n"), 2, "no '= default'"));
	CHECK(HasErrorAt(CustomShaders::Parse("shader_type surface;\n#version 450\nvoid surface() {}\n"), 2, "adds #version itself"));
	CHECK(HasErrorAt(CustomShaders::Parse("shader_type surface;\n#extension GL_EXT_debug_printf : enable\nvoid surface() {}\n"), 2, "adds #extension itself"));
	CHECK(HasErrorAt(CustomShaders::Parse("shader_type surface;\n#include \"common.glsl\"\nvoid surface() {}\n"), 2, "adds #include itself"));
	CHECK(HasErrorAt(CustomShaders::Parse("shader_type surface;\nin vec3 x;\nvoid surface() {}\n"), 2, "inputs and outputs"));
	CHECK(HasErrorAt(CustomShaders::Parse("shader_type surface;\nvec3 surface(float x) { return vec3(x); }\n"), 2, "'void surface()'"));
	CHECK(HasErrorAt(CustomShaders::Parse("shader_type surface;\nvoid surface() {\n\tALBEDO = vec3(1.0);\n"), 2, "never closed"));
	CHECK(HasErrorAt(CustomShaders::Parse("shader_type surface;\nvoid surface() {}\nuniform float a\n"), 3, "needs a ';'"));

	std::string tooMany = "shader_type surface;\n";
	for (int i = 0; i < 5; i++)
		tooMany += "uniform sampler2D t" + std::to_string(i) + ";\n";
	tooMany += "void surface() {}\n";
	CHECK(HasErrorAt(CustomShaders::Parse(tooMany), 6, "at most 4 texture settings"));

	std::string tooBig = "shader_type surface;\n";
	for (int i = 0; i < 17; i++)
		tooBig += "uniform vec4 v" + std::to_string(i) + ";\n";
	tooBig += "void surface() {}\n";
	CHECK(HasErrorAt(CustomShaders::Parse(tooBig), 18, "256 bytes"));
}

TEST_CASE("The include a .bshader makes holds its settings, names and code under its own line numbers")
{
	const ShaderDescription description = CustomShaders::Parse(c_Dissolve);
	REQUIRE(description.IsValid());

	const std::string fragment = CustomShaders::MakeInclude(description, CustomShaderStage::Surface, "Dissolve.bshader");
	CHECK(fragment.find("layout(set = 1, binding = 9, std140) uniform BellowsCustomSettings") != std::string::npos);
	CHECK(fragment.find("\tfloat amount;\n\tvec4 edge_color;\n\tfloat edge_width;\n") != std::string::npos);
	CHECK(fragment.find("layout(set = 1, binding = 10) uniform texture2D BellowsCustomTexture0;") != std::string::npos);
	CHECK(fragment.find("#define noise sampler2D(BellowsCustomTexture0, s_Material)") != std::string::npos);
	CHECK(fragment.find("#line 9 \"Dissolve.bshader\"") != std::string::npos);	// The helper
	CHECK(fragment.find("void BellowsCustomSurface()") != std::string::npos);
	CHECK(fragment.find("#define BELLOWS_CUSTOM_UNLIT false") != std::string::npos);

	// A vertex stage has no surface(): discard and derivatives only work in fragment shaders.
	const std::string vertex = CustomShaders::MakeInclude(description, CustomShaderStage::MeshVertex, "Dissolve.bshader");
	CHECK(vertex.find("void BellowsCustomVertex()") != std::string::npos);
	CHECK(vertex.find("void BellowsCustomSurface()") == std::string::npos);
	CHECK(vertex.find("uniform sampler s_Material") == std::string::npos);
	// The shadow vertex shaders don't declare the material's sampler, so its textures bring it.
	CHECK(CustomShaders::MakeInclude(description, CustomShaderStage::ShadowVertex, "Dissolve.bshader").find("uniform sampler s_Material") != std::string::npos);

	// A name that would end the #line mark's string is made safe.
	CHECK(CustomShaders::MakeInclude(description, CustomShaderStage::Surface, "Bad\"Name.bshader").find("#line 9 \"Bad_Name.bshader\"") != std::string::npos);
}

TEST_CASE("A .bshader's own #define and #if lines work in its helpers and functions")
{
	// docs/Shaders.md says these pass through with the helpers; Bellows adds only #version, #extension and #include.
	REQUIRE(CustomShaders::HasCompiler());
	const Ref<CustomShader> surface = CustomShader::FromSource("Shaders/Defines.bshader",
		"shader_type surface;\n#define WAVE_SPEED 3.0\n#define USE_GLOW 1\n"
		"float pulse() { return 0.5 + 0.5 * sin(TIME * WAVE_SPEED); }\n"
		"void surface() {\n#if USE_GLOW\n\tEMISSION += vec3(pulse());\n#else\n\tALBEDO = vec3(0.0);\n#endif\n}\n");
	CHECK_MESSAGE(surface->IsReady(), (surface->GetErrors().empty() ? std::string() : surface->GetErrors().front()));
	const Ref<CustomShader> sprite = CustomShader::FromSource("Shaders/SpriteDefines.bshader",
		"shader_type sprite;\n#define TINT vec4(1.0, 0.5, 0.5, 1.0)\nvoid fragment() {\n#ifdef TINT\n\tCOLOR *= TINT;\n#endif\n}\n");
	CHECK_MESSAGE(sprite->IsReady(), (sprite->GetErrors().empty() ? std::string() : sprite->GetErrors().front()));
}

TEST_CASE("A custom shader compiles into every stage, and its compile errors name its own lines")
{
	REQUIRE(CustomShaders::HasCompiler());
	Ref<CustomShader> shader = CustomShader::FromSource("Shaders/Dissolve.bshader", c_Dissolve);
	REQUIRE_MESSAGE(shader->IsReady(), (shader->GetErrors().empty() ? std::string() : shader->GetErrors()[0]));
	// Every stage of its kind; the stages of other kinds (a screen effect's) stay empty.
	for (size_t stage = 0; stage < shader->GetSpirv().size(); stage++)
	{
		const std::vector<uint32_t>& spirv = shader->GetSpirv()[stage];
		if (GetCustomShaderStageKind(static_cast<CustomShaderStage>(stage)) != CustomShaderKind::Surface)
		{
			CHECK(spirv.empty());
			continue;
		}
		REQUIRE(spirv.size() > 5);
		CHECK(spirv[0] == 0x07230203u);
	}

	// A sprite shader compiles into the sprite stages only.
	Ref<CustomShader> sprite = CustomShader::FromSource("Shaders/Wave.bshader",
		"shader_type sprite;\nuniform sampler2D noise;\nvoid vertex() { VERTEX.x += sin(TIME); }\nvoid fragment() { COLOR *= texture(noise, UV) * texture(TEXTURE, UV); }\n");
	REQUIRE_MESSAGE(sprite->IsReady(), (sprite->GetErrors().empty() ? std::string() : sprite->GetErrors()[0]));
	for (size_t stage = 0; stage < sprite->GetSpirv().size(); stage++)
	{
		const bool ours = GetCustomShaderStageKind(static_cast<CustomShaderStage>(stage)) == CustomShaderKind::Sprite;
		CHECK(sprite->GetSpirv()[stage].empty() != ours);
	}
	// Pixel-only words in a sprite's vertex() are refused there, with the hint naming fragment().
	const Ref<CustomShader> pixelWords = CustomShader::FromSource("Shaders/Bad.bshader",
		"shader_type sprite;\nvoid vertex() { VERTEX.x += dFdx(UV.x); }\nvoid fragment() {}\n");
	CHECK_FALSE(pixelWords->IsReady());
	REQUIRE_FALSE(pixelWords->GetErrors().empty());
	CHECK(pixelWords->GetErrors().front().find("inside fragment() itself") != std::string::npos);

	// A shader with no settings, textures or vertex() compiles too (its block gets a placeholder member).
	CHECK(CustomShader::FromSource("Plain.bshader", "shader_type surface;\nvoid surface() { ROUGHNESS = 0.2; }\n")->IsReady());
	CHECK(CustomShader::FromSource("Flat.bshader", "shader_type surface;\nrender_mode unlit;\nvoid surface() { ALBEDO = COLOR.rgb; }\n")->IsReady());

	Ref<CustomShader> broken = CustomShader::FromSource("Shaders/Broken.bshader",
		"shader_type surface;\n\nvoid surface()\n{\n\tALBEDO = vec3(not_a_name);\n}\n");
	CHECK_FALSE(broken->IsReady());
	REQUIRE_FALSE(broken->GetErrors().empty());
	CHECK(broken->GetErrors()[0].find("Broken.bshader:5:") == 0);
	CHECK(broken->GetErrors()[0].find("not_a_name") != std::string::npos);
	// glslang's follow-on messages about the engine's own files are left out.
	for (const std::string& error : broken->GetErrors())
		CHECK(error.find("PBR.frag") == std::string::npos);

	// A mistake the parser catches is named the same way, without compiling.
	Ref<CustomShader> unread = CustomShader::FromSource("Shaders/Unread.bshader", "shader_type surface;\nuniform mat4 m;\nvoid surface() {}\n");
	CHECK_FALSE(unread->IsReady());
	CHECK(unread->GetErrors()[0].find("Unread.bshader:2: ") == 0);
}

TEST_CASE("Compiled custom shaders go into the import cache's format and back, and damaged copies are refused")
{
	Ref<CustomShader> shader = CustomShader::FromSource("Dissolve.bshader", c_Dissolve);
	REQUIRE(shader->IsReady());
	const std::vector<uint8_t> bytes = CustomShader::SaveCompiled(CustomShaderKind::Surface, shader->GetSpirv());

	std::array<std::vector<uint32_t>, c_CustomShaderStageCount> loaded;
	REQUIRE(CustomShader::LoadCompiled(bytes, CustomShaderKind::Surface, loaded));
	CHECK(loaded == shader->GetSpirv());

	std::array<std::vector<uint32_t>, c_CustomShaderStageCount> refused;
	CHECK_FALSE(CustomShader::LoadCompiled(std::span<const uint8_t>(bytes.data(), bytes.size() - 1), CustomShaderKind::Surface, refused));
	std::vector<uint8_t> wrongMagic = bytes;
	wrongMagic[0] ^= 0xFFu;
	CHECK_FALSE(CustomShader::LoadCompiled(wrongMagic, CustomShaderKind::Surface, refused));
	std::vector<uint8_t> extra = bytes;
	extra.push_back(0);
	CHECK_FALSE(CustomShader::LoadCompiled(extra, CustomShaderKind::Surface, refused));
	// A copy compiled for another kind isn't this shader's.
	CHECK_FALSE(CustomShader::LoadCompiled(bytes, CustomShaderKind::Sprite, refused));

	// What the cache name depends on: the engine's shaders, as the build hashed them.
	CHECK(GetEngineShaderHash().size() == 64);
	CHECK(CustomShader::GetCacheDetails().find(std::string(GetEngineShaderHash())) != std::string::npos);
	CHECK_FALSE(GetEngineShaderSource("PBR.frag").empty());
	CHECK_FALSE(GetEngineShaderSource("Include/MaterialSurface.glsl").empty());
	CHECK(GetEngineShaderSource("NotAShader.frag").empty());
}

TEST_CASE("TIME moves with the frames' time and goes back to 0 at the rollover")
{
	const double start = CustomShaders::GetTime();
	CustomShaders::AdvanceTime(0.25);
	CHECK(CustomShaders::GetTime() == doctest::Approx(std::fmod(start + 0.25, CustomShaders::c_TimeRollover)));
	CustomShaders::AdvanceTime(-1.0);				// Never backward,
	CustomShaders::AdvanceTime(std::nan(""));		// nor broken
	CHECK(CustomShaders::GetTime() == doctest::Approx(std::fmod(start + 0.25, CustomShaders::c_TimeRollover)));
	// Brought up to just under the rollover, a frame more starts it again near 0.
	CustomShaders::AdvanceTime(CustomShaders::c_TimeRollover - 0.1 - CustomShaders::GetTime());
	CHECK(CustomShaders::GetTime() == doctest::Approx(CustomShaders::c_TimeRollover - 0.1).epsilon(1e-6));
	CustomShaders::AdvanceTime(0.35);
	CHECK(CustomShaders::GetTime() == doctest::Approx(0.25).epsilon(1e-4));
	CHECK(CustomShaders::GetTime() >= 0.0f);
}

TEST_CASE("Materials save and load their custom shader, its settings and its textures")
{
	const std::filesystem::path assets = BellowsTests::GetTestOutputDirectory() / "MaterialShader";
	std::filesystem::remove_all(assets);
	AssetManager::SetAssetDirectory(assets);
	CHECK(AssetManager::GetAssetType("Shaders/Glow.bshader") == AssetType::Shader);
	REQUIRE(FileSystem::WriteTextFile(assets / "Shaders" / "Glow.bshader", R"(shader_type surface;
uniform float strength : range(0.0, 2.0) = 1.0;
uniform vec3 tint : color;
uniform bool pulse = true;
uniform sampler2D mask : source_color;
uniform sampler2D bumps : normal;
void surface() { EMISSION += tint * strength * texture(mask, UV).r; }
)"));

	Ref<Material> material = CreateRef<Material>("Glow");
	material->GetShaderParameters().ShaderPath = "Shaders/Glow.bshader";
	material->SetShader(AssetManager::GetShader(material->GetShaderParameters().ShaderPath));
	REQUIRE(material->HasReadyShader());
	material->SetShaderValue("strength", glm::vec4(0.75f, 0.0f, 0.0f, 0.0f));
	material->SetShaderValue("tint", glm::vec4(1.0f, 0.5f, 0.25f, 0.0f));
	material->SetShaderValue("pulse", glm::vec4(0.0f));
	material->SetShaderValue("removed", glm::vec4(1.0f, 2.0f, 3.0f, 4.0f));	// A setting the shader no longer has
	material->SetShaderTexture("mask", "Textures/Mask.png", nullptr);
	material->EditProperties().CullMargin = 2.5f;
	REQUIRE(AssetManager::SaveMaterial(material, "Materials/Glow.bmat"));

	// The file keeps each value in its setting's shape.
	const Json json = Json::parse(*FileSystem::ReadTextFile(assets / "Materials" / "Glow.bmat"));
	CHECK(json["Shader"] == "Shaders/Glow.bshader");
	CHECK(json["ShaderValues"]["strength"].get<float>() == doctest::Approx(0.75f));
	CHECK(json["ShaderValues"]["tint"].size() == 3);
	CHECK(json["ShaderValues"]["pulse"] == false);
	CHECK(json["ShaderValues"]["removed"].size() == 4);
	CHECK(json["ShaderTextures"]["mask"] == "Textures/Mask.png");

	Ref<Material> loaded = AssetManager::LoadMaterialFile(assets / "Materials" / "Glow.bmat");
	REQUIRE(loaded);
	CHECK(loaded->GetShaderParameters().ShaderPath == "Shaders/Glow.bshader");
	CHECK(loaded->HasReadyShader());
	CHECK(loaded->GetProperties().CullMargin == doctest::Approx(2.5f));
	CHECK(loaded->GetShaderValue("strength")->x == doctest::Approx(0.75f));
	CHECK(*loaded->GetShaderValue("tint") == glm::vec4(1.0f, 0.5f, 0.25f, 0.0f));
	CHECK(loaded->GetShaderValue("pulse")->x == 0.0f);
	CHECK(loaded->GetShaderValues().at("removed") == glm::vec4(1.0f, 2.0f, 3.0f, 4.0f));
	CHECK(loaded->GetShaderTextures().at("mask").Path == "Textures/Mask.png");
	CHECK(loaded->Clone()->GetShaderTextures().at("mask").Path == "Textures/Mask.png");

	// Preloading and exporting load the shader's textures as its hints say: 'mask' is a color.
	std::vector<std::pair<std::string, MaterialTextureUse>> textures;
	AssetManager::AddMaterialFileTextures(assets / "Materials" / "Glow.bmat", textures);
	CHECK(std::find(textures.begin(), textures.end(), std::make_pair(std::string("Textures/Mask.png"), MaterialTextureUse::Color)) != textures.end());

	// Values that aren't numbers are left out, with a warning; the setting reads its default.
	REQUIRE(FileSystem::WriteTextFile(assets / "Materials" / "Bad.bmat",
		R"({ "Name": "Bad", "Shader": "Shaders/Glow.bshader", "ShaderValues": { "strength": "high", "tint": [1, 2, 3, 4, 5], "pulse": [true] } })"));
	Ref<Material> bad = AssetManager::LoadMaterialFile(assets / "Materials" / "Bad.bmat");
	REQUIRE(bad);
	CHECK(bad->GetShaderValues().empty());
	CHECK(bad->GetProperties().CullMargin == doctest::Approx(1.0f));		// Older files: the default
	REQUIRE(FileSystem::WriteTextFile(assets / "Materials" / "Far.bmat", R"({ "Name": "Far", "CullMargin": 1e9 })"));
	CHECK(AssetManager::LoadMaterialFile(assets / "Materials" / "Far.bmat")->GetProperties().CullMargin == doctest::Approx(Material::MaxCullMargin));
	CHECK(bad->GetShaderValue("strength")->x == doctest::Approx(1.0f));

	// A material whose shader is missing loads, keeps its path, and draws without it.
	REQUIRE(FileSystem::WriteTextFile(assets / "Materials" / "Lost.bmat", R"({ "Name": "Lost", "Shader": "Shaders/Gone.bshader" })"));
	Ref<Material> lost = AssetManager::LoadMaterialFile(assets / "Materials" / "Lost.bmat");
	REQUIRE(lost);
	CHECK(lost->GetShaderParameters().ShaderPath == "Shaders/Gone.bshader");
	CHECK_FALSE(lost->HasReadyShader());

	// A shader saved again reaches the loaded materials that use it, and copies and materials scripts made.
	Ref<Material> cached = AssetManager::GetMaterial("Materials/Glow.bmat");
	REQUIRE(cached);
	const Ref<Material> copy = cached->Clone();
	Ref<Material> scripted = CreateRef<Material>("Scripted");
	scripted->GetShaderParameters().ShaderPath = "Shaders/Glow.bshader";
	scripted->SetShader(AssetManager::GetShader(scripted->GetShaderParameters().ShaderPath));
	const uint64_t oldID = cached->GetShader()->GetID();
	REQUIRE(FileSystem::WriteTextFile(assets / "Shaders" / "Glow.bshader",
		"shader_type surface;\nuniform float strength = 1.0;\nuniform float added = 2.0;\nvoid surface() { ROUGHNESS = added * strength; }\n"));
	const Ref<CustomShader> reloaded = AssetManager::ReloadShader("Shaders/Glow.bshader");
	CHECK(reloaded->IsReady());
	CHECK(cached->GetShader() == reloaded);
	CHECK(reloaded->GetID() != oldID);
	CHECK(cached->GetShaderValue("added")->x == doctest::Approx(2.0f));
	CHECK(copy->GetShaderValue("added")->x == doctest::Approx(2.0f));
	CHECK(scripted->GetShaderValue("added")->x == doctest::Approx(2.0f));
	// A mistake saved over it shows in every holder's errors, and fixing it clears them.
	REQUIRE(FileSystem::WriteTextFile(assets / "Shaders" / "Glow.bshader", "shader_type surface;\nvoid surface() { ALBEDO = 1; }\n"));
	AssetManager::ReloadShader("Shaders/Glow.bshader");
	CHECK_FALSE(scripted->HasReadyShader());
	CHECK_FALSE(scripted->GetShader()->GetErrors().empty());
	REQUIRE(FileSystem::WriteTextFile(assets / "Shaders" / "Glow.bshader", "shader_type surface;\nvoid surface() { ALBEDO = vec3(1.0); }\n"));
	AssetManager::ReloadShader("Shaders/Glow.bshader");
	CHECK(scripted->HasReadyShader());
	CHECK(scripted->GetShader()->GetErrors().empty());

	AssetManager::ClearCache();
	AssetManager::SetAssetDirectory({});
}

TEST_CASE("Sprites save and load their custom shader, its settings and textures, and export their textures")
{
	REQUIRE(CustomShaders::HasCompiler());
	const std::filesystem::path assets = BellowsTests::GetTestOutputDirectory() / "SpriteShader";
	std::filesystem::remove_all(assets);
	AssetManager::SetAssetDirectory(assets);
	REQUIRE(FileSystem::WriteTextFile(assets / "Shaders" / "Flash.bshader", R"(shader_type sprite;
uniform float amount : range(0.0, 1.0) = 0.0;
uniform sampler2D pattern : source_color;
void fragment() { COLOR.rgb = mix(COLOR.rgb, texture(pattern, UV).rgb, amount); }
)"));

	{
		Scene scene;
		Entity hero = scene.CreateEntity("Hero");
		SpriteRendererComponent& sprite = hero.AddComponent<SpriteRendererComponent>();
		sprite.Shader.ShaderPath = "Shaders/Flash.bshader";
		sprite.Shader.SetShader(AssetManager::GetShader(sprite.Shader.ShaderPath));
		REQUIRE(sprite.Shader.HasReadyShader());
		sprite.Shader.SetValue("amount", glm::vec4(0.5f, 0.0f, 0.0f, 0.0f));
		sprite.Shader.SetTexture("pattern", "Textures/Stripes.png", nullptr);
		scene.CreateEntity("Plain").AddComponent<SpriteRendererComponent>();
		REQUIRE(SceneSerializer::Serialize(scene, assets / "Scenes" / "Sprites.bscene"));
	}

	// The scene file keeps it beside the sprite's other settings; a sprite without one writes nothing.
	const Json json = Json::parse(*FileSystem::ReadTextFile(assets / "Scenes" / "Sprites.bscene"));
	int withShader = 0;
	int without = 0;
	for (const Json& entity : json["Entities"])
	{
		if (!entity.contains("SpriteRenderer"))
			continue;
		const Json& sprite = entity["SpriteRenderer"];
		if (sprite.contains("Shader"))
		{
			withShader++;
			CHECK(sprite["Shader"] == "Shaders/Flash.bshader");
			CHECK(sprite["ShaderValues"]["amount"].get<float>() == doctest::Approx(0.5f));
			CHECK(sprite["ShaderTextures"]["pattern"] == "Textures/Stripes.png");
		}
		else
			without++;
	}
	CHECK(withShader == 1);
	CHECK(without == 1);

	Scene loaded;
	REQUIRE(SceneSerializer::Deserialize(loaded, assets / "Scenes" / "Sprites.bscene"));
	bool found = false;
	for (auto [handle, tag, sprite] : loaded.GetRegistry().view<TagComponent, SpriteRendererComponent>().each())
	{
		if (tag.Tag != "Hero")
			continue;
		found = true;
		CHECK(sprite.Shader.GetKind() == CustomShaderKind::Sprite);
		CHECK(sprite.Shader.ShaderPath == "Shaders/Flash.bshader");
		CHECK(sprite.Shader.HasReadyShader());
		CHECK(sprite.Shader.GetValue("amount")->x == doctest::Approx(0.5f));
		CHECK(sprite.Shader.GetTextures().at("pattern").Path == "Textures/Stripes.png");
	}
	CHECK(found);

	// The exporter finds the textures of shaders inside scenes, used as their hints say.
	std::vector<std::pair<std::string, MaterialTextureUse>> textures;
	ShaderParameterFiles::AddNestedFileTextures(json, assets, textures);
	REQUIRE(textures.size() == 1);
	CHECK(textures[0] == std::make_pair(std::string("Textures/Stripes.png"), MaterialTextureUse::Color));

	AssetManager::ClearCache();
	AssetManager::SetAssetDirectory({});
}

TEST_CASE("Godot's names for a shader's type and functions are pointed to Bellows' names")
{
	const ShaderDescription spatial = CustomShaders::Parse("shader_type spatial;\nvoid surface() {}\n");
	CHECK(HasErrorAt(spatial, 1, "shader_type surface"));
	const ShaderDescription fragment = CustomShaders::Parse("shader_type surface;\nvoid fragment() {\n\tALBEDO = vec3(1.0);\n}\nvoid surface() {}\n");
	CHECK(HasErrorAt(fragment, 2, "surface()"));
	const ShaderDescription light = CustomShaders::Parse("shader_type surface;\nvoid surface() {}\nvoid light() {\n}\n");
	CHECK(HasErrorAt(light, 3, "LIGHT_DIRECTION"));
}

TEST_CASE("Each kind of shader has its own functions, and the parser names the ones it takes")
{
	CHECK(GetCustomShaderKindByName("particle_draw") == CustomShaderKind::ParticleDraw);
	CHECK_FALSE(GetCustomShaderKindByName("spatial").has_value());
	for (size_t index = 0; index < c_CustomShaderKindCount; index++)
	{
		const CustomShaderKind kind = static_cast<CustomShaderKind>(index);
		CHECK(GetCustomShaderKindByName(GetCustomShaderKindName(kind)) == kind);
	}
	// Every stage belongs to its kind's list, and a surface shader has all seven mesh shaders.
	CHECK(GetCustomShaderStages(CustomShaderKind::Surface).size() == 7);
	for (size_t index = 0; index < c_CustomShaderStageCount; index++)
	{
		const CustomShaderStage stage = static_cast<CustomShaderStage>(index);
		const std::vector<CustomShaderStage> stages = GetCustomShaderStages(GetCustomShaderStageKind(stage));
		CHECK(std::find(stages.begin(), stages.end(), stage) != stages.end());
	}

	// The kinds' functions are read whatever the kind, and checked once it's known (shader_type may come last).
	const ShaderDescription late = CustomShaders::Parse("void surface() { ALBEDO = vec3(1.0); }\nshader_type surface;\n");
	CHECK(late.IsValid());
	CHECK(HasErrorAt(CustomShaders::Parse("shader_type canvas_item;\nvoid fragment() {}\n"), 1, "shader_type sprite;"));
	CHECK(HasErrorAt(CustomShaders::Parse("shader_type surface;\nvoid surface() {}\nvoid start() {}\n"), 3, "functions are vertex() and surface()"));
	CHECK(HasErrorAt(CustomShaders::Parse("shader_type surface;\nvoid surface() {}\nvoid surface() {}\n"), 3, "already a surface()"));

	// A kind no engine shader takes yet says so; its functions are still checked against its own.
	const ShaderDescription later = CustomShaders::Parse("shader_type screen;\nvoid surface() {}\n");
	if (GetCustomShaderStages(CustomShaderKind::Screen).empty())
		CHECK(HasErrorAt(later, 1, "aren't in this version"));
	CHECK(later.Kind == CustomShaderKind::Screen);
	CHECK(HasErrorAt(later, 2, "a screen shader's is fragment()"));
	CHECK(HasErrorAt(later, 0, "needs a 'void fragment()'"));
	CHECK(HasErrorAt(CustomShaders::Parse("shader_type particles;\nvoid fragment() {}\n"), 2, "particle_draw"));
	CHECK(HasErrorAt(CustomShaders::Parse("shader_type particles;\n"), 0, "start() and process(), or one of them"));
	CHECK(HasErrorAt(CustomShaders::Parse("shader_type sprite;\nrender_mode unlit;\nvoid fragment() {}\n"), 2, "for surface shaders"));
	CHECK(HasErrorAt(CustomShaders::Parse("shader_type sprite;\nvoid fragment() {}\nvoid light() {}\n"), 3, "no light()"));
	// A sprite shader may have only one of its functions, but not neither.
	CHECK(CustomShaders::Parse("shader_type sprite;\nvoid vertex() { VERTEX.y += 1.0; }\n").IsValid());
	CHECK(HasErrorAt(CustomShaders::Parse("shader_type sprite;\n"), 0, "vertex() and fragment(), or one of them"));
	// Every kind's built-in names are kept from settings, so a setting's name works in any kind.
	CHECK(HasErrorAt(CustomShaders::Parse("shader_type surface;\nuniform float LIFE;\nvoid surface() {}\n"), 2, "a name the shader already uses"));
	CHECK(HasErrorAt(CustomShaders::Parse("shader_type surface;\nuniform float linear_depth;\nvoid surface() {}\n"), 2, "a name the shader already uses"));
}

TEST_CASE("The include a shader makes declares its kind's names, marks the functions it has and runs the stage's own")
{
	const std::string fileName = "Kinds.bshader";
	// A surface shader without vertex() still gets an empty BellowsCustomVertex() for the engine shaders to call.
	const ShaderDescription surface = CustomShaders::Parse("shader_type surface;\nuniform sampler2D noise;\nvoid surface() { ALBEDO = texture(noise, UV).rgb; }\n");
	REQUIRE(surface.IsValid());
	const std::string surfacePixel = CustomShaders::MakeInclude(surface, CustomShaderStage::Surface, fileName);
	CHECK(surfacePixel.find("#define BELLOWS_CUSTOM_KIND_SURFACE 1") != std::string::npos);
	CHECK(surfacePixel.find("#define BELLOWS_CUSTOM_HAS_SURFACE 1") != std::string::npos);
	CHECK(surfacePixel.find("BELLOWS_CUSTOM_HAS_VERTEX") == std::string::npos);
	CHECK(surfacePixel.find("void BellowsCustomVertex()") != std::string::npos);
	CHECK(surfacePixel.find("void BellowsCustomSurface()") != std::string::npos);
	CHECK(surfacePixel.find("sampler2D(BellowsCustomTexture0, s_Material)") != std::string::npos);
	const std::string surfaceVertex = CustomShaders::MakeInclude(surface, CustomShaderStage::MeshVertex, fileName);
	CHECK(surfaceVertex.find("void BellowsCustomSurface()") == std::string::npos);

	// The other kinds are described as they'll be compiled, whatever the stage's type: their names, their
	// own sampler for textures, and the engine-declared names as #defines.
	ShaderDescription screen = CustomShaders::Parse("shader_type screen;\nuniform sampler2D grain;\nvoid fragment() { COLOR = texture(SCREEN_TEXTURE, SCREEN_UV); }\n");
	CHECK(screen.Kind == CustomShaderKind::Screen);
	screen.Errors.clear();
	const std::string screenPixel = CustomShaders::MakeInclude(screen, CustomShaderStage::Surface, fileName);
	CHECK(screenPixel.find("#define BELLOWS_CUSTOM_KIND_SCREEN 1") != std::string::npos);
	CHECK(screenPixel.find("#define BELLOWS_CUSTOM_HAS_FRAGMENT 1") != std::string::npos);
	CHECK(screenPixel.find("vec2 SCREEN_UV;") != std::string::npos);
	CHECK(screenPixel.find("#define SCREEN_TEXTURE sampler2D(BellowsScreenTexture, BellowsScreenSampler)") != std::string::npos);
	CHECK(screenPixel.find("binding = " + std::to_string(CustomShaders::c_SamplerBinding) + ") uniform sampler BellowsCustomSampler;") != std::string::npos);
	CHECK(screenPixel.find("sampler2D(BellowsCustomTexture0, BellowsCustomSampler)") != std::string::npos);
	CHECK(screenPixel.find("void BellowsCustomFragment()") != std::string::npos);
	CHECK(screenPixel.find("vec3 ALBEDO;") == std::string::npos);

	ShaderDescription particles = CustomShaders::Parse("shader_type particles;\nvoid process() { VELOCITY.y -= 9.8 * DELTA; }\n");
	CHECK(particles.Kind == CustomShaderKind::Particles);
	CHECK(particles.HasEntry(CustomShaderEntry::Process));
	CHECK_FALSE(particles.HasEntry(CustomShaderEntry::Start));
	particles.Errors.clear();
	// A vertex stage runs vertex() only, which a particles shader hasn't got.
	const std::string particleVertex = CustomShaders::MakeInclude(particles, CustomShaderStage::MeshVertex, fileName);
	CHECK(particleVertex.find("#define BELLOWS_CUSTOM_HAS_PROCESS 1") != std::string::npos);
	CHECK(particleVertex.find("mat4 EMITTER_TRANSFORM;") != std::string::npos);
	CHECK(particleVertex.find("void BellowsCustomProcess()") == std::string::npos);
}

TEST_CASE("Shader parameters keep values and textures, move their versions on change, and take a shader of their kind only")
{
	ShaderParameters parameters(CustomShaderKind::Surface);
	CHECK_FALSE(parameters.HasReadyShader());
	CHECK(parameters.GetErrors().empty());
	CHECK(parameters.PackSettings() == std::array<uint8_t, CustomShaders::c_MaxSettingsBytes> {});

	const Ref<CustomShader> shader = CustomShader::FromSource("Shaders/Packed.bshader", R"(shader_type surface;
uniform float amount = 0.25;
uniform vec3 tint : color = vec3(1.0, 0.5, 0.25);
uniform int steps = 3;
uniform bool on = true;
uniform sampler2D noise;
void surface() { ALBEDO = tint * amount * float(steps) * (on ? 1.0 : 0.0) * texture(noise, UV).r; }
)");
	REQUIRE(shader->IsReady());
	const uint64_t settings = parameters.GetSettingsVersion();
	const uint64_t bindings = parameters.GetBindingsVersion();
	parameters.SetShader(shader);
	CHECK(parameters.HasReadyShader());
	CHECK(parameters.GetSettingsVersion() != settings);
	CHECK(parameters.GetBindingsVersion() != bindings);

	// The block reads each value set, else the default, at its std140 place; int and bool as integers.
	parameters.SetValue("steps", glm::vec4(7.0f, 0.0f, 0.0f, 0.0f));
	const std::array<uint8_t, CustomShaders::c_MaxSettingsBytes> bytes = parameters.PackSettings();
	auto floatAt = [&](uint32_t offset) { float value = 0.0f; std::memcpy(&value, bytes.data() + offset, 4); return value; };
	auto intAt = [&](uint32_t offset) { int32_t value = 0; std::memcpy(&value, bytes.data() + offset, 4); return value; };
	const ShaderDescription& description = shader->GetDescription();
	CHECK(floatAt(description.FindSetting("amount")->Offset) == 0.25f);
	CHECK(floatAt(description.FindSetting("tint")->Offset + 4) == 0.5f);
	CHECK(intAt(description.FindSetting("steps")->Offset) == 7);
	CHECK(intAt(description.FindSetting("on")->Offset) == 1);

	// Setting the same value again changes nothing; clearing moves the settings version only.
	const uint64_t afterSteps = parameters.GetSettingsVersion();
	parameters.SetValue("steps", glm::vec4(7.0f, 0.0f, 0.0f, 0.0f));
	CHECK(parameters.GetSettingsVersion() == afterSteps);
	const uint64_t bindingsBefore = parameters.GetBindingsVersion();
	parameters.ClearValue("steps");
	CHECK(parameters.GetSettingsVersion() != afterSteps);
	CHECK(parameters.GetBindingsVersion() == bindingsBefore);
	// After clearing, it reads the shader's default again (a number setting's value is in x).
	REQUIRE(parameters.GetValue("steps").has_value());
	CHECK(parameters.GetValue("steps")->x == 3.0f);
	CHECK_FALSE(parameters.GetValue("noise").has_value());
	parameters.SetTexture("noise", "Textures/Noise.png", nullptr);
	CHECK(parameters.GetBindingsVersion() != bindingsBefore);

	// A copy shares the versions while it's the same, and takes only what changed.
	ShaderParameters copy(CustomShaderKind::Surface);
	copy.CopyFrom(parameters);
	CHECK(copy.GetShader() == shader);
	CHECK(copy.GetSettingsVersion() == parameters.GetSettingsVersion());
	CHECK(copy.GetBindingsVersion() == parameters.GetBindingsVersion());
	const uint64_t copyBindings = copy.GetBindingsVersion();
	parameters.SetValue("amount", glm::vec4(0.75f));
	copy.CopyFrom(parameters);
	CHECK(copy.GetSettingsVersion() == parameters.GetSettingsVersion());
	CHECK(copy.GetBindingsVersion() == copyBindings);

	// What takes another kind of shader doesn't use a surface shader, and says why.
	ShaderParameters screen(CustomShaderKind::Screen);
	screen.SetShader(shader);
	CHECK_FALSE(screen.HasReadyShader());
	REQUIRE(screen.GetErrors().size() == 1);
	CHECK(screen.GetErrors()[0] == "Packed.bshader is a surface shader: this takes a screen shader");
	CHECK(screen.PackSettings() == std::array<uint8_t, CustomShaders::c_MaxSettingsBytes> {});
}

TEST_CASE("Helpers are shared with vertex(), so pixel-only code there is refused, and fine in surface()")
{
	REQUIRE(CustomShaders::HasCompiler());
	const Ref<CustomShader> helperDiscard = CustomShader::FromSource("Holes.bshader",
		"shader_type surface;\nvoid cut(float a) {\n\tif (a < 0.5)\n\t\tdiscard;\n}\nvoid surface() { cut(UV.x); }\n");
	CHECK_FALSE(helperDiscard->IsReady());
	REQUIRE_FALSE(helperDiscard->GetErrors().empty());
	CHECK(helperDiscard->GetErrors().front().find("Holes.bshader:4:") == 0);
	CHECK(helperDiscard->GetErrors().front().find("inside surface()") != std::string::npos);
	const Ref<CustomShader> helperDerivative = CustomShader::FromSource("Edges.bshader",
		"shader_type surface;\nfloat edge() { return fwidth(UV.x); }\nvoid surface() { ALBEDO *= edge(); }\n");
	CHECK_FALSE(helperDerivative->IsReady());
	REQUIRE_FALSE(helperDerivative->GetErrors().empty());
	CHECK(helperDerivative->GetErrors().front().find("inside surface()") != std::string::npos);
	CHECK(CustomShader::FromSource("Fine.bshader",
		"shader_type surface;\nvoid surface() {\n\tif (UV.x < 0.5)\n\t\tdiscard;\n\tALBEDO *= fwidth(UV.x);\n}\n")->IsReady());
}

namespace {

	struct ShadedPicture
	{
		Image Picture;
		uint32_t CenterID = 0;
		std::vector<uint32_t> FloorIDs;		// At each point of FloorPoints()
	};

	// Points on the floor around the cube, where its shadow may fall.
	std::vector<glm::ivec2> FloorPoints()
	{
		std::vector<glm::ivec2> points;
		for (int y = 100; y < 176; y += 6)
		{
			for (int x = 60; x < 300; x += 8)
				points.emplace_back(x, y);
		}
		return points;
	}

	// A cube (or the skinned column) on a floor under a sun, as in the renderer's own tests, without bloom
	// and vignette so a color reads the same everywhere.
	ShadedPicture RenderShaded(const Ref<Material>& material, const char* name, const Ref<Mesh>& mesh = nullptr, float sunIntensity = 3.0f,
		const glm::vec3& sunTravel = glm::vec3(-0.4f, -1.0f, -0.3f))
	{
		SceneRenderer renderer;
		renderer.SetViewportSize(320, 180);
		renderer.GetSettings().Vignette = 0.0f;
		renderer.GetSettings().BloomEnabled = false;
		const Ref<Mesh> drawn = mesh ? mesh : Renderer::GetPrimitiveMesh(PrimitiveMesh::Cube);
		const std::vector<glm::mat4>* skin = drawn->GetSkin() ? &drawn->GetSkin()->RestSkinMatrices : nullptr;
		for (int frame = 0; frame < 2; frame++)
		{
			RenderCamera camera;
			camera.Position = glm::vec3(2.5f, 2.0f, 3.5f);
			camera.View = glm::lookAt(camera.Position, glm::vec3(0.0f, 0.3f, 0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
			camera.NearClip = 0.1f;
			camera.FarClip = 200.0f;
			camera.Projection = Math::PerspectiveProjection(glm::radians(50.0f), 320.0f / 180.0f, camera.NearClip, camera.FarClip);
			renderer.BeginScene(camera);
			DirectionalLightData sun;
			sun.Direction = glm::normalize(sunTravel);
			sun.Intensity = sunIntensity;
			renderer.SubmitDirectionalLight(sun);
			renderer.SubmitMesh(drawn, glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.5f, 0.0f)), 7, material, true, skin);
			renderer.SubmitMesh(Renderer::GetPrimitiveMesh(PrimitiveMesh::Plane), glm::scale(glm::mat4(1.0f), glm::vec3(10.0f)), 8);
			renderer.EndScene();
		}
		ShadedPicture result;
		result.Picture = Renderer::ReadbackTexture(renderer.GetFinalImage());
		REQUIRE(result.Picture.IsValid());
		result.Picture.SavePNG(BellowsTests::GetTestOutputDirectory() / (std::string("CustomShader_") + name + ".png"));
		result.CenterID = renderer.ReadEntityID(160, 90);
		for (const glm::ivec2& point : FloorPoints())
			result.FloorIDs.push_back(renderer.ReadEntityID(static_cast<uint32_t>(point.x), static_cast<uint32_t>(point.y)));
		return result;
	}

	Ref<Material> ShadedMaterial(const char* name, const std::string& code)
	{
		Ref<Material> material = CreateRef<Material>(name);
		material->EditProperties().AlbedoColor = glm::vec4(0.6f, 0.6f, 0.6f, 1.0f);
		const Ref<CustomShader> shader = CustomShader::FromSource(std::string(name) + ".bshader", code);
		INFO((shader->GetErrors().empty() ? std::string() : shader->GetErrors().front()));
		REQUIRE(shader->IsReady());
		material->SetShader(shader);
		return material;
	}

	float Brightness(const glm::vec4& color)
	{
		return (color.r + color.g + color.b) / 3.0f;
	}

}

TEST_CASE("[gpu] A custom shader recolors a mesh, reads its settings and textures, moves its corners and cuts holes in it and its shadow")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();

	Ref<Material> plain = CreateRef<Material>("Plain");
	plain->EditProperties().AlbedoColor = glm::vec4(0.6f, 0.6f, 0.6f, 1.0f);
	const ShadedPicture plainPicture = RenderShaded(plain, "Plain");
	CHECK(plainPicture.CenterID == 7u);
	// A low sun from the left throws the plain cube's shadow onto the floor to its right, in view.
	const glm::vec3 lowSun(1.0f, -0.6f, 0.1f);
	const ShadedPicture plainShadow = RenderShaded(plain, "PlainShadow", nullptr, 3.0f, lowSun);

	// surface() replaces the albedo.
	const ShadedPicture blue = RenderShaded(ShadedMaterial("Blue", "shader_type surface;\nvoid surface() { ALBEDO = vec3(0.0, 0.0, 1.0); }\n"), "Blue");
	const glm::vec4 blueCenter = blue.Picture.GetAverageColor(150, 80, 20, 20);
	CHECK(blueCenter.b > 0.2f);
	CHECK(blueCenter.b > blueCenter.r * 3.0f);
	CHECK(blue.CenterID == 7u);

	// A setting, as the material sets it, and a texture setting: black by its hint until the material gives one.
	Ref<Material> settings = ShadedMaterial("Settings", R"(shader_type surface;
uniform float strength = 0.0;
uniform vec3 tint : color;
uniform sampler2D glow : black;
void surface() { ALBEDO = tint * strength + texture(glow, UV).rgb; }
)");
	settings->SetShaderValue("strength", glm::vec4(1.0f, 0.0f, 0.0f, 0.0f));
	settings->SetShaderValue("tint", glm::vec4(0.0f, 1.0f, 0.0f, 0.0f));
	const glm::vec4 green = RenderShaded(settings, "Settings").Picture.GetAverageColor(150, 80, 20, 20);
	CHECK(green.g > 0.2f);
	CHECK(green.g > green.r * 3.0f);
	CHECK(green.g > green.b * 3.0f);
	settings->SetShaderTexture("glow", "Builtin/White", Renderer::GetWhiteTexture());
	const glm::vec4 white = RenderShaded(settings, "SettingsTexture").Picture.GetAverageColor(150, 80, 20, 20);
	CHECK(white.r > green.r + 0.1f);
	CHECK(white.b > green.b + 0.1f);

	// vertex() lifts the cube out of view: the floor shows where it stood.
	const ShadedPicture lifted = RenderShaded(ShadedMaterial("Lifted", "shader_type surface;\nvoid vertex() { VERTEX.y += 20.0; }\nvoid surface() {}\n"), "Lifted");
	CHECK(lifted.CenterID == 8u);

	// discard leaves nothing, in every pass: no cube to pick, and no shadow on the floor.
	const ShadedPicture gone = RenderShaded(ShadedMaterial("Gone", "shader_type surface;\nvoid surface() { discard; }\n"), "Gone", nullptr, 3.0f, lowSun);
	CHECK(gone.CenterID == 8u);
	float shadowLifted = 0.0f;
	const std::vector<glm::ivec2> points = FloorPoints();
	for (size_t i = 0; i < points.size(); i++)
	{
		if (plainShadow.FloorIDs[i] != 8u || gone.FloorIDs[i] != 8u)
			continue;
		const float before = Brightness(plainShadow.Picture.GetAverageColor(static_cast<uint32_t>(points[i].x), static_cast<uint32_t>(points[i].y), 3, 3));
		const float after = Brightness(gone.Picture.GetAverageColor(static_cast<uint32_t>(points[i].x), static_cast<uint32_t>(points[i].y), 3, 3));
		shadowLifted = std::max(shadowLifted, after - before);
	}
	CHECK(shadowLifted > 0.1f);		// Where the plain cube's shadow fell, the floor is lit

	// render_mode unlit shows the same color under a dim sun and a bright one.
	Ref<Material> flat = ShadedMaterial("Flat", "shader_type surface;\nrender_mode unlit;\nvoid surface() { ALBEDO = vec3(0.8, 0.2, 0.1); }\n");
	const glm::vec4 dim = RenderShaded(flat, "UnlitDim", nullptr, 0.5f).Picture.GetAverageColor(150, 80, 20, 20);
	const glm::vec4 bright = RenderShaded(flat, "UnlitBright", nullptr, 6.0f).Picture.GetAverageColor(150, 80, 20, 20);
	CHECK(glm::length(glm::vec3(dim) - glm::vec3(bright)) < 0.02f);

	CHECK(RenderDevice::GetValidationErrorCount() == 0);
}

TEST_CASE("[gpu] A custom shader draws skinned meshes through their skinned shaders")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();
	const Ref<Mesh> column = MeshImporter::ImportGLTF(BellowsTests::GetSourceDirectory() / "BellowsTests" / "Data" / "SkinnedColumn.glb");
	REQUIRE(column);
	REQUIRE(column->GetSkin());

	Ref<Material> plain = CreateRef<Material>("Plain");
	const ShadedPicture plainPicture = RenderShaded(plain, "SkinnedPlain", column);
	const ShadedPicture blue = RenderShaded(ShadedMaterial("SkinnedBlue", "shader_type surface;\nrender_mode unlit;\nvoid surface() { ALBEDO = vec3(0.0, 0.0, 1.0); }\n"), "SkinnedBlue", column);
	const ShadedPicture lifted = RenderShaded(ShadedMaterial("SkinnedLifted", "shader_type surface;\nvoid vertex() { VERTEX.y += 20.0; }\nvoid surface() {}\n"), "SkinnedLifted", column);

	// Wherever the plain column shows, the blue one (unlit, as the test column is dark under this sun) is
	// blue, and the lifted one is gone.
	size_t columnPixels = 0;
	for (uint32_t y = 4; y < 176; y += 4)
	{
		for (uint32_t x = 4; x < 316; x += 4)
		{
			if (plainPicture.Picture.GetPixel(x, y) == lifted.Picture.GetPixel(x, y))
				continue;
			const glm::u8vec4 pixel = blue.Picture.GetPixel(x, y);
			if (pixel.b > pixel.r + 20 && pixel.b > pixel.g + 20)
				columnPixels++;
		}
	}
	CHECK(columnPixels > 20);
	CHECK(lifted.CenterID != 7u);
	CHECK(RenderDevice::GetValidationErrorCount() == 0);
}

namespace {

	// A small scene for culling: a camera at (0, 1, 6) looking at (0, 0.5, 0), a floor, and the given
	// draws. Returns the entity ID at each point asked about.
	struct CullingDraw
	{
		Ref<Material> MaterialPtr;
		glm::vec3 Position;
		glm::vec3 Scale { 1.0f };
		uint32_t EntityID = 0;
	};

	std::vector<uint32_t> RenderCulling(const std::vector<CullingDraw>& draws, const std::vector<glm::uvec2>& points, const char* name,
		bool occlusion = true)
	{
		SceneRenderer renderer;
		renderer.SetViewportSize(320, 180);
		renderer.GetSettings().OcclusionCulling = occlusion;
		for (int frame = 0; frame < 2; frame++)
		{
			RenderCamera camera;
			camera.Position = glm::vec3(0.0f, 1.0f, 6.0f);
			camera.View = glm::lookAt(camera.Position, glm::vec3(0.0f, 0.5f, 0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
			camera.NearClip = 0.1f;
			camera.FarClip = 200.0f;
			camera.Projection = Math::PerspectiveProjection(glm::radians(50.0f), 320.0f / 180.0f, camera.NearClip, camera.FarClip);
			renderer.BeginScene(camera);
			DirectionalLightData sun;
			sun.Direction = glm::normalize(glm::vec3(-0.4f, -1.0f, -0.3f));
			sun.Intensity = 3.0f;
			renderer.SubmitDirectionalLight(sun);
			for (const CullingDraw& draw : draws)
				renderer.SubmitMesh(Renderer::GetPrimitiveMesh(PrimitiveMesh::Cube), glm::scale(glm::translate(glm::mat4(1.0f), draw.Position), draw.Scale),
					draw.EntityID, draw.MaterialPtr);
			renderer.SubmitMesh(Renderer::GetPrimitiveMesh(PrimitiveMesh::Plane), glm::scale(glm::mat4(1.0f), glm::vec3(30.0f)), 1);
			renderer.EndScene();
		}
		Renderer::ReadbackTexture(renderer.GetFinalImage()).SavePNG(BellowsTests::GetTestOutputDirectory() / (std::string("CustomShader_") + name + ".png"));
		std::vector<uint32_t> ids;
		for (const glm::uvec2& point : points)
			ids.push_back(renderer.ReadEntityID(point.x, point.y));
		return ids;
	}

}

TEST_CASE("[gpu] A mesh a custom vertex() moves is culled by its material's Cull Margin, and occlusion culling leaves it alone")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();
	const glm::uvec2 center(160, 90);

	// A cube placed 10 m to the left, out of view, that vertex() moves back to the middle.
	Ref<Material> moved = ShadedMaterial("Moved", "shader_type surface;\nvoid vertex() { VERTEX.x += 10.0; }\nvoid surface() {}\n");
	moved->EditProperties().CullMargin = 10.5f;
	CHECK(RenderCulling({ { moved, glm::vec3(-10.0f, 0.5f, 0.0f), glm::vec3(1.0f), 7 } }, { center }, "CullMargin")[0] == 7u);
	// With no margin, its own bounds are out of view, so it's culled: the margin is what kept it.
	moved->EditProperties().CullMargin = 0.0f;
	CHECK(RenderCulling({ { moved, glm::vec3(-10.0f, 0.5f, 0.0f), glm::vec3(1.0f), 7 } }, { center }, "NoCullMargin")[0] != 7u);

	// Behind a wall, a cube vertex() moves out to the side is drawn: it's never hidden by where its
	// triangles were, even with no margin.
	Ref<Material> wallMaterial = CreateRef<Material>("Wall");
	Ref<Material> beside = ShadedMaterial("Beside", "shader_type surface;\nvoid vertex() { VERTEX.x += 2.5; }\nvoid surface() {}\n");
	beside->EditProperties().CullMargin = 0.0f;
	const CullingDraw wall { wallMaterial, glm::vec3(0.0f, 1.0f, 2.0f), glm::vec3(2.0f, 2.0f, 0.2f), 5 };
	const glm::uvec2 besideWall(229, 88);	// Where the moved cube shows, right of the wall (which ends near x = 208)
	const std::vector<uint32_t> shown = RenderCulling({ wall, { beside, glm::vec3(0.0f, 0.5f, -1.0f), glm::vec3(1.0f), 7 } }, { center, besideWall },
		"MovedFromBehindWall");
	CHECK(shown[0] == 5u);
	CHECK(shown[1] == 7u);
	// Nor does a wall vertex() moves away hide what was behind where it stood.
	Ref<Material> movedWall = ShadedMaterial("MovedWall", "shader_type surface;\nvoid vertex() { VERTEX.y += 40.0; }\nvoid surface() {}\n");
	movedWall->EditProperties().CullMargin = 0.0f;
	const std::vector<uint32_t> uncovered = RenderCulling({ { movedWall, wall.Position, wall.Scale, 5 }, { wallMaterial, glm::vec3(0.0f, 0.5f, -1.0f),
		glm::vec3(1.0f), 7 } }, { center }, "WallMovedAway");
	CHECK(uncovered[0] == 7u);
	CHECK(RenderDevice::GetValidationErrorCount() == 0);
}

TEST_CASE("[gpu] With TAA, a custom vertex() that moves points over time gives them motion vectors")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();

	// The middle of the screen's motion vector after a few frames of TAA, the shader's TIME moving 0.05 s a frame.
	const auto motionAtCenter = [](const Ref<Material>& material)
	{
		SceneRenderer renderer;
		renderer.SetViewportSize(160, 90);
		renderer.GetSettings().TAAEnabled = true;
		// TIME from about 0, so the slide below stays in view.
		CustomShaders::AdvanceTime(CustomShaders::c_TimeRollover - CustomShaders::GetTime());
		for (int frame = 0; frame < 4; frame++)
		{
			CustomShaders::AdvanceTime(0.05);
			RenderCamera camera;
			camera.Position = glm::vec3(0.0f, 0.5f, 4.0f);
			camera.View = glm::lookAt(camera.Position, glm::vec3(0.0f, 0.5f, 0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
			camera.NearClip = 0.1f;
			camera.FarClip = 100.0f;
			camera.Projection = Math::PerspectiveProjection(glm::radians(50.0f), 160.0f / 90.0f, camera.NearClip, camera.FarClip);
			renderer.BeginScene(camera);
			renderer.SubmitMesh(Renderer::GetPrimitiveMesh(PrimitiveMesh::Cube), glm::scale(glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.5f, 0.0f)),
				glm::vec3(2.0f)), 7, material);
			renderer.EndScene();
		}
		const std::vector<glm::vec4> motion = Renderer::ReadbackTextureFloat(renderer.GetMotionTexture());
		REQUIRE(motion.size() == 160u * 90u);
		return glm::vec2(motion[45u * 160u + 80u]);
	};

	Ref<Material> still = CreateRef<Material>("Still");
	const glm::vec2 stillMotion = motionAtCenter(still);
	CHECK(glm::length(stillMotion) < 1e-3f);
	// It slides along x by 0.2 m a frame (TIME * 4): the motion vector says so, though the entity stands still.
	Ref<Material> sliding = ShadedMaterial("Sliding", "shader_type surface;\nvoid vertex() { VERTEX.x += TIME * 4.0 / 2.0; }\nvoid surface() {}\n");
	sliding->EditProperties().CullMargin = 1000.0f;
	const glm::vec2 slidingMotion = motionAtCenter(sliding);
	INFO("motion " << slidingMotion.x << ", " << slidingMotion.y);
	CHECK(std::abs(slidingMotion.x) > 0.005f);
	CHECK(std::abs(slidingMotion.y) < std::abs(slidingMotion.x) * 0.2f);
	CHECK(RenderDevice::GetValidationErrorCount() == 0);
}

namespace {

	struct SpritePicture
	{
		Image Picture;
		uint32_t CenterID = 0;
		uint32_t LeftID = 0;		// Where a second sprite, to the left, is
	};

	// A one-unit gray sprite (no image) facing the camera, entity 5, and optionally a second one to its left,
	// entity 6, with the same shader. 'world' places the first.
	SpritePicture RenderSprite(const char* name, const ShaderParameters* shader, bool second = false,
		const glm::mat4& world = glm::mat4(1.0f))
	{
		SceneRenderer renderer;
		renderer.SetViewportSize(320, 180);
		renderer.GetSettings().Vignette = 0.0f;
		renderer.GetSettings().BloomEnabled = false;
		SpriteRendererComponent sprite;
		sprite.Color = glm::vec4(0.5f, 0.5f, 0.5f, 1.0f);
		for (int frame = 0; frame < 2; frame++)
		{
			RenderCamera camera;
			camera.Position = glm::vec3(0.0f, 0.0f, 3.0f);
			camera.View = glm::lookAt(camera.Position, glm::vec3(0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
			camera.NearClip = 0.1f;
			camera.FarClip = 100.0f;
			camera.Projection = Math::PerspectiveProjection(glm::radians(50.0f), 320.0f / 180.0f, camera.NearClip, camera.FarClip);
			renderer.BeginScene(camera);
			std::vector<SpriteVertex> vertices;
			SpriteSystem::BuildVertices(sprite, glm::vec2(0.0f), world, 5, vertices);
			renderer.SubmitSprites(vertices.data(), vertices.size(), nullptr, TextureFilter::Linear, 0, 0, shader, &world);
			if (second)
			{
				const glm::mat4 left = glm::translate(glm::mat4(1.0f), glm::vec3(-1.5f, 0.0f, 0.0f));
				vertices.clear();
				SpriteSystem::BuildVertices(sprite, glm::vec2(0.0f), left, 6, vertices);
				renderer.SubmitSprites(vertices.data(), vertices.size(), nullptr, TextureFilter::Linear, 0, 0, shader, &left);
			}
			renderer.EndScene();
		}
		SpritePicture result;
		result.Picture = Renderer::ReadbackTexture(renderer.GetFinalImage());
		REQUIRE(result.Picture.IsValid());
		result.Picture.SavePNG(BellowsTests::GetTestOutputDirectory() / (std::string("SpriteShader_") + name + ".png"));
		result.CenterID = renderer.ReadEntityID(160, 90);
		// The second sprite's middle: 1.5 units left of the first at 3 units away, with a 50-degree view.
		const float unitsPerPixel = 2.0f * 3.0f * std::tan(glm::radians(25.0f)) / 180.0f;
		result.LeftID = renderer.ReadEntityID(static_cast<uint32_t>(160.0f - 1.5f / unitsPerPixel), 90);
		return result;
	}

	ShaderParameters SpriteShader(const char* name, const std::string& code)
	{
		ShaderParameters parameters(CustomShaderKind::Sprite);
		const Ref<CustomShader> shader = CustomShader::FromSource(std::string(name) + ".bshader", code);
		INFO((shader->GetErrors().empty() ? std::string() : shader->GetErrors().front()));
		REQUIRE(shader->IsReady());
		parameters.SetShader(shader);
		return parameters;
	}

}

TEST_CASE("[gpu] A sprite shader recolors a sprite, reads its settings and textures, moves its corners and keeps picking to its shape")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();

	const SpritePicture plain = RenderSprite("Plain", nullptr, true);
	const glm::vec4 gray = plain.Picture.GetAverageColor(150, 80, 20, 20);
	CHECK(std::abs(gray.r - 0.5f) < 0.03f);
	CHECK(plain.CenterID == 5u);
	CHECK(plain.LeftID == 6u);

	// fragment() replaces the color, on both sprites; picking still finds them.
	const ShaderParameters red = SpriteShader("Red", "shader_type sprite;\nvoid fragment() { COLOR = vec4(1.0, 0.0, 0.0, COLOR.a); }\n");
	const SpritePicture redPicture = RenderSprite("Red", &red, true);
	const glm::vec4 redCenter = redPicture.Picture.GetAverageColor(150, 80, 20, 20);
	CHECK(redCenter.r > 0.9f);
	CHECK(redCenter.g < 0.05f);
	CHECK(redPicture.CenterID == 5u);
	CHECK(redPicture.LeftID == 6u);

	// A setting as the sprite sets it, and a texture setting, black by its hint until one is given. TEXTURE
	// is the sprite's image (white without one).
	ShaderParameters settings = SpriteShader("Settings", R"(shader_type sprite;
uniform vec3 tint : color;
uniform sampler2D glow : black;
void fragment() { COLOR.rgb = tint * texture(TEXTURE, UV).rgb + texture(glow, UV).rgb; }
)");
	settings.SetValue("tint", glm::vec4(0.0f, 0.8f, 0.0f, 0.0f));
	const glm::vec4 green = RenderSprite("Settings", &settings).Picture.GetAverageColor(150, 80, 20, 20);
	CHECK(green.g > 0.7f);
	CHECK(green.r < 0.05f);
	settings.SetTexture("glow", "Builtin/White", Renderer::GetWhiteTexture());
	const glm::vec4 white = RenderSprite("SettingsTexture", &settings).Picture.GetAverageColor(150, 80, 20, 20);
	CHECK(white.r > 0.9f);
	CHECK(white.b > 0.9f);

	// vertex() moves the corners in the sprite's own units, which its matrix (here scaled by 2) places: a
	// move of 1 unit right goes 2 world units, so the two-unit sprite leaves the middle for the right.
	const ShaderParameters moved = SpriteShader("Moved", "shader_type sprite;\nvoid vertex() { VERTEX.x += 1.0; }\nvoid fragment() {}\n");
	const glm::mat4 doubled = glm::scale(glm::mat4(1.0f), glm::vec3(2.0f));
	const SpritePicture movedPicture = RenderSprite("Moved", &moved, false, doubled);
	CHECK(movedPicture.CenterID == 0u);
	const float unitsPerPixel = 2.0f * 3.0f * std::tan(glm::radians(25.0f)) / 180.0f;
	const uint32_t movedX = static_cast<uint32_t>(160.0f + 2.0f / unitsPerPixel);
	CHECK(movedPicture.Picture.GetPixelNormalized(movedX, 90).r > 0.4f);

	// A clear pixel isn't drawn or picked.
	const ShaderParameters clear = SpriteShader("Clear", "shader_type sprite;\nvoid fragment() { COLOR.a = 0.0; }\n");
	const SpritePicture clearPicture = RenderSprite("Clear", &clear);
	CHECK(clearPicture.CenterID == 0u);
	CHECK(glm::length(glm::vec3(clearPicture.Picture.GetAverageColor(150, 80, 20, 20)) - glm::vec3(gray)) > 0.05f);

	// A surface shader isn't a sprite's: the sprite draws as it is.
	ShaderParameters wrongKind(CustomShaderKind::Sprite);
	wrongKind.SetShader(CustomShader::FromSource("Surface.bshader", "shader_type surface;\nvoid surface() { ALBEDO = vec3(1.0, 0.0, 0.0); }\n"));
	CHECK_FALSE(wrongKind.HasReadyShader());
	const glm::vec4 asItIs = RenderSprite("WrongKind", &wrongKind).Picture.GetAverageColor(150, 80, 20, 20);
	CHECK(glm::length(glm::vec3(asItIs) - glm::vec3(gray)) < 0.02f);

	CHECK(RenderDevice::GetValidationErrorCount() == 0);
}
