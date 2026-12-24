#include <doctest/doctest.h>

#include "TestUtilities.h"

#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Asset/RuntimeTextures.h"
#include "Bellows/Core/FileSystem.h"
#include "Bellows/Math/Math.h"
#include "Bellows/Renderer/CustomShader.h"
#include "Bellows/Renderer/HDROutput.h"
#include "Bellows/Renderer/RenderDevice.h"
#include "Bellows/Renderer/Renderer.h"
#include "Bellows/Renderer/SceneRenderer.h"
#include "Bellows/Renderer/ShaderParameters.h"
#include "Bellows/Scene/Components.h"
#include "Bellows/Scene/Entity.h"
#include "Bellows/Scene/Scene.h"
#include "Bellows/Scene/SceneSerializer.h"

#include <glm/gtc/matrix_transform.hpp>

#include <filesystem>
#include <string>
#include <vector>

using namespace Bellows;

namespace {

	constexpr uint32_t c_Width = 320;
	constexpr uint32_t c_Height = 180;

	Ref<CustomShader> ScreenShader(const char* name, const std::string& code)
	{
		const Ref<CustomShader> shader = CustomShader::FromSource(std::string(name) + ".bshader", code);
		INFO(name << ": " << (shader->GetErrors().empty() ? std::string() : shader->GetErrors().front()));
		REQUIRE(shader->IsReady());
		REQUIRE(shader->GetKind() == CustomShaderKind::Screen);
		return shader;
	}

	ShaderParameters ScreenEffectOf(const char* name, const std::string& code)
	{
		ShaderParameters effect(CustomShaderKind::Screen);
		effect.SetShader(ScreenShader(name, code));
		return effect;
	}

	RenderCamera FrontCamera()
	{
		RenderCamera camera;
		camera.Position = glm::vec3(2.5f, 2.0f, 3.5f);
		camera.View = glm::lookAt(camera.Position, glm::vec3(0.0f, 0.3f, 0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
		camera.NearClip = 0.1f;
		camera.FarClip = 200.0f;
		camera.Projection = Math::PerspectiveProjection(glm::radians(50.0f), static_cast<float>(c_Width) / static_cast<float>(c_Height),
			camera.NearClip, camera.FarClip);
		return camera;
	}

	// A red cube on a gray floor under the sun, with the effects over it. Two frames, so TAA and the
	// pipelines have settled.
	std::vector<glm::vec4> RenderWithEffects(SceneRenderer& renderer, const std::vector<ShaderParameters>& effects, const char* name)
	{
		renderer.SetViewportSize(c_Width, c_Height);
		renderer.GetSettings().Vignette = 0.0f;
		renderer.GetSettings().BloomEnabled = false;
		Ref<Material> red = CreateRef<Material>("Red");
		red->EditProperties().AlbedoColor = glm::vec4(0.8f, 0.1f, 0.1f, 1.0f);
		for (int frame = 0; frame < 2; frame++)
		{
			renderer.BeginScene(FrontCamera());
			renderer.SetScreenEffects(effects);
			DirectionalLightData sun;
			sun.Direction = glm::normalize(glm::vec3(-0.4f, -1.0f, -0.3f));
			sun.Intensity = 3.0f;
			renderer.SubmitDirectionalLight(sun);
			renderer.SubmitMesh(Renderer::GetPrimitiveMesh(PrimitiveMesh::Cube), glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.5f, 0.0f)), 7, red);
			renderer.SubmitMesh(Renderer::GetPrimitiveMesh(PrimitiveMesh::Plane), glm::scale(glm::mat4(1.0f), glm::vec3(10.0f)), 8);
			renderer.EndScene();
		}
		Renderer::ReadbackTexture(renderer.GetFinalImage()).SavePNG(BellowsTests::GetTestOutputDirectory() / (std::string("ScreenEffect_") + name + ".png"));
		return Renderer::ReadbackTextureFloat(renderer.GetFinalImage());
	}

	std::vector<glm::vec4> RenderWithEffects(const std::vector<ShaderParameters>& effects, const char* name)
	{
		SceneRenderer renderer;
		return RenderWithEffects(renderer, effects, name);
	}

	glm::vec4 At(const std::vector<glm::vec4>& picture, uint32_t x, uint32_t y)
	{
		return picture[static_cast<size_t>(y) * c_Width + x];
	}

	bool Near(const glm::vec4& color, const glm::vec3& expected, float tolerance = 0.01f)
	{
		return glm::length(glm::vec3(color) - expected) < tolerance;
	}

	std::string Show(const glm::vec4& color)
	{
		return "(" + std::to_string(color.r) + ", " + std::to_string(color.g) + ", " + std::to_string(color.b) + ")";
	}

	constexpr const char* c_Solid = "shader_type screen;\nvoid fragment() { COLOR = vec4(0.2, 0.4, 0.6, 1.0); }\n";
	constexpr const char* c_Swap = "shader_type screen;\nvoid fragment() { COLOR.rgb = COLOR.bgr; }\n";

}

TEST_CASE("A screen effect takes screen shaders only, and keeps its settings")
{
	REQUIRE(CustomShaders::HasCompiler());
	ShaderParameters effect(CustomShaderKind::Screen);
	effect.SetShader(CustomShader::FromSource("Surface.bshader", "shader_type surface;\nvoid surface() {}\n"));
	CHECK_FALSE(effect.HasReadyShader());

	effect.SetShader(ScreenShader("Tint", "shader_type screen;\nuniform vec3 tint : color = vec3(1.0);\nvoid fragment() { COLOR.rgb *= tint; }\n"));
	CHECK(effect.HasReadyShader());
	effect.SetValue("tint", glm::vec4(0.5f, 0.25f, 1.0f, 0.0f));
	CHECK(effect.GetValue("tint") == glm::vec4(0.5f, 0.25f, 1.0f, 0.0f));

	// A screen shader reads the picture, the depth and its own names, and has no surface().
	ScreenShader("Reads", R"(shader_type screen;
void fragment() {
	vec4 left = texture(SCREEN_TEXTURE, SCREEN_UV - vec2(SCREEN_PIXEL_SIZE.x, 0.0));
	float depth = texture(DEPTH_TEXTURE, SCREEN_UV).r;
	float meters = linear_depth(SCREEN_UV) / (CAMERA_FAR - CAMERA_NEAR);
	COLOR = mix(COLOR, left, 0.5) * (1.0 + 0.0 * (depth + meters + TIME));
}
)");
	const Ref<CustomShader> wrong = CustomShader::FromSource("Wrong.bshader", "shader_type screen;\nvoid surface() { ALBEDO = vec3(1.0); }\n");
	CHECK_FALSE(wrong->IsReady());

	// Compiled, it has the screen stage alone, and goes into the import cache's format and back as a screen shader.
	const Ref<CustomShader> solid = ScreenShader("Solid", "shader_type screen;\nvoid fragment() { COLOR = vec4(1.0); }\n");
	for (size_t stage = 0; stage < solid->GetSpirv().size(); stage++)
		CHECK(solid->GetSpirv()[stage].empty() == (static_cast<CustomShaderStage>(stage) != CustomShaderStage::ScreenFragment));
	const std::vector<uint8_t> bytes = CustomShader::SaveCompiled(CustomShaderKind::Screen, solid->GetSpirv());
	std::array<std::vector<uint32_t>, c_CustomShaderStageCount> loaded;
	CHECK(CustomShader::LoadCompiled(bytes, CustomShaderKind::Screen, loaded));
	CHECK(loaded == solid->GetSpirv());
	CHECK_FALSE(CustomShader::LoadCompiled(bytes, CustomShaderKind::Surface, loaded));
}

TEST_CASE("Screen Effects save and load their effects in order, with their shaders, settings and switches")
{
	const std::filesystem::path assets = BellowsTests::GetTestOutputDirectory() / "ScreenEffectFiles";
	std::filesystem::remove_all(assets);
	AssetManager::SetAssetDirectory(assets);
	REQUIRE(FileSystem::WriteTextFile(assets / "Shaders" / "Tint.bshader",
		"shader_type screen;\nuniform vec3 tint : color = vec3(1.0);\nvoid fragment() { COLOR.rgb *= tint; }\n"));
	REQUIRE(FileSystem::WriteTextFile(assets / "Shaders" / "Gray.bshader",
		"shader_type screen;\nuniform float amount : range(0.0, 1.0) = 1.0;\nvoid fragment() { COLOR.rgb = mix(COLOR.rgb, vec3(dot(COLOR.rgb, vec3(0.33))), amount); }\n"));

	Scene scene("Effects");
	Entity camera = scene.CreateEntity("Camera");
	camera.AddComponent<CameraComponent>();
	auto& component = camera.AddComponent<ScreenEffectsComponent>();
	ScreenEffect& tint = component.Effects.emplace_back();
	tint.Parameters.ShaderPath = "Shaders/Tint.bshader";
	tint.Parameters.SetShader(AssetManager::GetShader(tint.Parameters.ShaderPath));
	REQUIRE(tint.Parameters.HasReadyShader());
	tint.Parameters.SetValue("tint", glm::vec4(1.0f, 0.5f, 0.25f, 0.0f));
	ScreenEffect& gray = component.Effects.emplace_back();
	gray.Enabled = false;
	gray.Parameters.ShaderPath = "Shaders/Gray.bshader";
	gray.Parameters.SetShader(AssetManager::GetShader(gray.Parameters.ShaderPath));
	gray.Parameters.SetValue("amount", glm::vec4(0.3f, 0.0f, 0.0f, 0.0f));
	component.Effects.emplace_back();	// An effect with no shader yet

	const Json json = SceneSerializer::SerializeToJson(scene);
	Scene loaded("Loaded");
	REQUIRE(SceneSerializer::DeserializeFromJson(loaded, json));
	Entity loadedCamera = loaded.FindEntityByName("Camera");
	REQUIRE(loadedCamera);
	REQUIRE(loadedCamera.HasComponent<ScreenEffectsComponent>());
	const std::vector<ScreenEffect>& effects = loadedCamera.GetComponent<ScreenEffectsComponent>().Effects;
	REQUIRE(effects.size() == 3);
	CHECK(effects[0].Enabled);
	CHECK(effects[0].Parameters.ShaderPath == "Shaders/Tint.bshader");
	CHECK(effects[0].Parameters.HasReadyShader());
	CHECK(effects[0].Parameters.GetValue("tint") == glm::vec4(1.0f, 0.5f, 0.25f, 0.0f));
	CHECK_FALSE(effects[1].Enabled);
	CHECK(effects[1].Parameters.ShaderPath == "Shaders/Gray.bshader");
	CHECK(effects[1].Parameters.GetValue("amount")->x == doctest::Approx(0.3f));
	CHECK(effects[2].Parameters.ShaderPath.empty());
	CHECK(SceneSerializer::SerializeToJson(loaded).dump() == json.dump());

	// A file listing more effects than a camera holds keeps the first ones.
	Json crowded = json;
	for (Json& entity : crowded["Entities"])
	{
		if (!entity.contains("ScreenEffects"))
			continue;
		Json& list = entity["ScreenEffects"]["Effects"];
		while (list.size() < ScreenEffectsComponent::MaxEffects + 4)
			list.push_back(list[0]);
	}
	Scene full("Full");
	REQUIRE(SceneSerializer::DeserializeFromJson(full, crowded));
	CHECK(full.FindEntityByName("Camera").GetComponent<ScreenEffectsComponent>().Effects.size() == ScreenEffectsComponent::MaxEffects);
	AssetManager::SetAssetDirectory({});
}

TEST_CASE("[gpu] Screen effects run in order over the picture, read it, its depth and their settings, and reach the screenshot")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();

	const std::vector<glm::vec4> plain = RenderWithEffects({}, "Plain");
	const glm::vec4 cube = At(plain, 160, 90);
	INFO("cube " << Show(cube));
	REQUIRE(cube.r > cube.g * 2.0f);

	// One effect replaces every pixel; a second runs on what the first wrote, so their order matters.
	CHECK(Near(At(RenderWithEffects({ ScreenEffectOf("Solid", c_Solid) }, "Solid"), 160, 90), glm::vec3(0.2f, 0.4f, 0.6f)));
	CHECK(Near(At(RenderWithEffects({ ScreenEffectOf("Solid", c_Solid), ScreenEffectOf("Swap", c_Swap) }, "SolidThenSwap"), 10, 10), glm::vec3(0.6f, 0.4f, 0.2f)));
	CHECK(Near(At(RenderWithEffects({ ScreenEffectOf("Swap", c_Swap), ScreenEffectOf("Solid", c_Solid) }, "SwapThenSolid"), 10, 10), glm::vec3(0.2f, 0.4f, 0.6f)));

	// An effect with no ready shader is left out.
	ShaderParameters notReady(CustomShaderKind::Screen);
	notReady.SetShader(CustomShader::FromSource("Broken.bshader", "shader_type screen;\nvoid fragment() { COLOR = nothing; }\n"));
	CHECK(Near(At(RenderWithEffects({ notReady }, "NotReady"), 160, 90), glm::vec3(cube)));

	// COLOR starts as the picture: swapping red and blue turns the red cube blue.
	const glm::vec4 swapped = At(RenderWithEffects({ ScreenEffectOf("Swap", c_Swap) }, "Swap"), 160, 90);
	CHECK(Near(swapped, glm::vec3(cube.b, cube.g, cube.r)));

	// SCREEN_UV is (0, 0) at the top left and (1, 1) at the bottom right, at pixel centers.
	const std::vector<glm::vec4> uv = RenderWithEffects({ ScreenEffectOf("UV", "shader_type screen;\nvoid fragment() { COLOR = vec4(SCREEN_UV, 0.0, 1.0); }\n") }, "UV");
	CHECK(Near(At(uv, 0, 0), glm::vec3(0.5f / c_Width, 0.5f / c_Height, 0.0f), 0.002f));
	CHECK(Near(At(uv, c_Width - 1, c_Height - 1), glm::vec3(1.0f - 0.5f / c_Width, 1.0f - 0.5f / c_Height, 0.0f), 0.002f));

	// SCREEN_TEXTURE reads the picture anywhere: here 40 pixels to the right.
	const std::vector<glm::vec4> shifted = RenderWithEffects({ ScreenEffectOf("Shift",
		"shader_type screen;\nvoid fragment() { COLOR = texture(SCREEN_TEXTURE, SCREEN_UV + vec2(40.0 * SCREEN_PIXEL_SIZE.x, 0.0)); }\n") }, "Shift");
	CHECK(Near(At(shifted, 120, 90), glm::vec3(At(plain, 160, 90)), 0.02f));
	CHECK(Near(At(shifted, 100, 140), glm::vec3(At(plain, 140, 140)), 0.02f));

	// linear_depth gives meters from the camera: the cube's front a few meters away, the sky the far plane.
	const std::vector<glm::vec4> depth = RenderWithEffects({ ScreenEffectOf("Depth",
		"shader_type screen;\nvoid fragment() { COLOR = vec4(linear_depth(SCREEN_UV), CAMERA_NEAR, CAMERA_FAR, 1.0); }\n") }, "Depth");
	const glm::vec4 cubeDepth = At(depth, 160, 90);
	INFO("cube depth " << Show(cubeDepth) << ", sky " << Show(At(depth, 160, 2)));
	CHECK(cubeDepth.r > 3.0f);
	CHECK(cubeDepth.r < 4.7f);
	CHECK(cubeDepth.g == doctest::Approx(0.1f).epsilon(0.001));	// The final image holds half floats
	CHECK(cubeDepth.b == doctest::Approx(200.0f));
	CHECK(At(depth, 160, 2).r == doctest::Approx(200.0f).epsilon(0.01));
	const std::vector<glm::vec4> raw = RenderWithEffects({ ScreenEffectOf("RawDepth",
		"shader_type screen;\nvoid fragment() { COLOR = vec4(texture(DEPTH_TEXTURE, SCREEN_UV).r, 0.0, 0.0, 1.0); }\n") }, "RawDepth");
	CHECK(At(raw, 160, 90).r > 0.5f);
	CHECK(At(raw, 160, 90).r < 1.0f);
	CHECK(At(raw, 160, 2).r == doctest::Approx(1.0f));

	// Settings and texture settings, as the effect has them.
	ShaderParameters settings = ScreenEffectOf("Settings", R"(shader_type screen;
uniform vec3 tint : color = vec3(1.0);
uniform sampler2D overlay : black;
void fragment() { COLOR.rgb = tint * 0.5 + texture(overlay, SCREEN_UV).rgb * 0.25; }
)");
	settings.SetValue("tint", glm::vec4(1.0f, 0.0f, 0.0f, 0.0f));
	CHECK(Near(At(RenderWithEffects({ settings }, "Settings"), 160, 90), glm::vec3(0.5f, 0.0f, 0.0f)));
	settings.SetTexture("overlay", "Builtin/White", Renderer::GetWhiteTexture());
	CHECK(Near(At(RenderWithEffects({ settings }, "SettingsTexture"), 160, 90), glm::vec3(0.75f, 0.25f, 0.25f)));

	// A changed setting reaches the same renderer's next frame.
	SceneRenderer reused;
	settings.SetValue("tint", glm::vec4(0.0f, 1.0f, 0.0f, 0.0f));
	CHECK(Near(At(RenderWithEffects(reused, { settings }, "Reused1"), 160, 90), glm::vec3(0.25f, 0.75f, 0.25f)));
	settings.SetValue("tint", glm::vec4(0.0f, 0.0f, 1.0f, 0.0f));
	CHECK(Near(At(RenderWithEffects(reused, { settings }, "Reused2"), 160, 90), glm::vec3(0.25f, 0.25f, 0.75f)));

	// The same renderer follows a new order, and a list grown and shrunk again.
	SceneRenderer ordered;
	CHECK(Near(At(RenderWithEffects(ordered, { ScreenEffectOf("Solid", c_Solid), ScreenEffectOf("Swap", c_Swap) }, "Order1"), 10, 10), glm::vec3(0.6f, 0.4f, 0.2f)));
	CHECK(Near(At(RenderWithEffects(ordered, { ScreenEffectOf("Swap", c_Swap), ScreenEffectOf("Solid", c_Solid) }, "Order2"), 10, 10), glm::vec3(0.2f, 0.4f, 0.6f)));
	CHECK(Near(At(RenderWithEffects(ordered, { ScreenEffectOf("Swap", c_Swap) }, "Order3"), 160, 90), glm::vec3(cube.b, cube.g, cube.r)));
	CHECK(Near(At(RenderWithEffects(ordered, {}, "Order4"), 160, 90), glm::vec3(cube)));

	// With HDR output, the screenshot's SDR copy gets the effects too.
	HDR::DisplayOutput output;
	output.HDR = true;
	output.PeakNits = 1000.0f;
	output.UINits = 200.0f;
	SceneRenderer hdr;
	hdr.SetDisplayOutput(output);
	hdr.SetKeepSDRImage(true);
	RenderWithEffects(hdr, { ScreenEffectOf("Solid", c_Solid) }, "HDR");
	REQUIRE(hdr.GetScreenshotImage() != hdr.GetFinalImage());
	const std::vector<glm::vec4> shot = Renderer::ReadbackTextureFloat(hdr.GetScreenshotImage());
	CHECK(Near(shot[static_cast<size_t>(90) * c_Width + 160], glm::vec3(0.2f, 0.4f, 0.6f)));

	CHECK(RenderDevice::GetValidationErrorCount() == 0);
}

TEST_CASE("[gpu] A scene runs the primary camera's switched-on effects, in the editor's view too unless it hides them")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();

	Ref<Scene> scene = CreateRef<Scene>("Screen effects");
	scene->GetSettings().Rendering.Vignette = 0.0f;
	scene->GetSettings().Rendering.BloomEnabled = false;
	Entity box = scene->CreateEntity("Box");
	box.AddComponent<MeshRendererComponent>().MeshPath = "Builtin/Cube";
	Entity camera = scene->CreateEntity("Camera");
	camera.AddComponent<CameraComponent>().Primary = true;
	ScreenEffect& effect = camera.AddComponent<ScreenEffectsComponent>().Effects.emplace_back();
	effect.Parameters.SetShader(ScreenShader("Solid", c_Solid));

	SceneRenderer renderer;
	renderer.SetViewportSize(64, 64);
	RenderCamera view;
	view.Position = glm::vec3(0.0f, 0.0f, 4.0f);
	view.View = glm::lookAt(view.Position, glm::vec3(0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
	view.Projection = glm::perspective(glm::radians(45.0f), 1.0f, 0.1f, 50.0f);
	auto render = [&](bool editorView)
	{
		for (int frame = 0; frame < 2; frame++)
			scene->OnRender(renderer, view, {}, editorView);
		const std::vector<glm::vec4> picture = Renderer::ReadbackTextureFloat(renderer.GetFinalImage());
		return picture[static_cast<size_t>(32) * 64 + 32];
	};

	CHECK(Near(render(false), glm::vec3(0.2f, 0.4f, 0.6f)));
	CHECK(Near(render(true), glm::vec3(0.2f, 0.4f, 0.6f)));
	renderer.GetSettings().ShowScreenEffects = false;	// The editor's toggle; the scene's own settings don't reset it
	CHECK_FALSE(Near(render(true), glm::vec3(0.2f, 0.4f, 0.6f)));
	CHECK_FALSE(renderer.GetSettings().ShowScreenEffects);
	renderer.GetSettings().ShowScreenEffects = true;
	effect.Enabled = false;
	CHECK_FALSE(Near(render(false), glm::vec3(0.2f, 0.4f, 0.6f)));
	effect.Enabled = true;
	CHECK(Near(render(false), glm::vec3(0.2f, 0.4f, 0.6f)));
	scene->SetActive(camera, false);
	CHECK_FALSE(Near(render(false), glm::vec3(0.2f, 0.4f, 0.6f)));
	CHECK(RenderDevice::GetValidationErrorCount() == 0);
}

TEST_CASE("[gpu] A camera drawing into a texture runs its own effects there, not the game view's")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();

	Ref<Scene> scene = CreateRef<Scene>("Effects into a texture");
	scene->GetSettings().Rendering.Vignette = 0.0f;
	scene->GetSettings().Rendering.BloomEnabled = false;
	Entity box = scene->CreateEntity("Box");
	box.AddComponent<MeshRendererComponent>().MeshPath = "Builtin/Cube";
	std::string error;
	Ref<RuntimeTexture> texture = RuntimeTextures::Create("Monitor", 32, 32, glm::u8vec4(0), error);
	REQUIRE(texture);
	Entity monitor = scene->CreateEntity("Monitor Camera");
	monitor.GetTransform().Translation = { 0.0f, 0.0f, 4.0f };
	monitor.AddComponent<CameraComponent>().TargetTexture = "Monitor";
	monitor.AddComponent<ScreenEffectsComponent>().Effects.emplace_back().Parameters.SetShader(
		ScreenShader("Red", "shader_type screen;\nvoid fragment() { COLOR = vec4(1.0, 0.0, 0.0, 1.0); }\n"));
	Entity player = scene->CreateEntity("Player Camera");
	player.GetTransform().Translation = { 0.0f, 0.0f, 4.0f };
	player.AddComponent<CameraComponent>().Primary = true;
	player.AddComponent<ScreenEffectsComponent>().Effects.emplace_back().Parameters.SetShader(ScreenShader("Solid", c_Solid));

	scene->OnRuntimeStart();
	SceneRenderer renderer;
	renderer.SetViewportSize(64, 64);
	RenderCamera view;
	view.Position = glm::vec3(0.0f, 0.0f, 4.0f);
	view.View = glm::lookAt(view.Position, glm::vec3(0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
	view.Projection = glm::perspective(glm::radians(45.0f), 1.0f, 0.1f, 50.0f);
	for (int frame = 0; frame < 2; frame++)
		scene->OnRender(renderer, view);
	const glm::u8vec4 monitorPixel = texture->GetPixel(16, 16);
	CHECK(monitorPixel.r > 250);
	CHECK(monitorPixel.g < 5);
	CHECK(monitorPixel.b < 5);
	const std::vector<glm::vec4> game = Renderer::ReadbackTextureFloat(renderer.GetFinalImage());
	CHECK(Near(game[static_cast<size_t>(32) * 64 + 32], glm::vec3(0.2f, 0.4f, 0.6f)));

	scene->OnRuntimeStop();
	RuntimeTextures::Clear();
	CHECK(RenderDevice::GetValidationErrorCount() == 0);
}
