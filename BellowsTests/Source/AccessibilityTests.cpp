#include <doctest/doctest.h>

#include "TestUtilities.h"

#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Asset/RuntimeTextures.h"
#include "Bellows/Core/Application.h"
#include "Bellows/Core/FileSystem.h"
#include "Bellows/Renderer/ColorBlindFilter.h"
#include "Bellows/Renderer/Image.h"
#include "Bellows/Renderer/Material.h"
#include "Bellows/Renderer/RenderDevice.h"
#include "Bellows/Renderer/Renderer.h"
#include "Bellows/Renderer/SceneRenderer.h"
#include "Bellows/Scene/CameraShake.h"
#include "Bellows/Scene/Components.h"
#include "Bellows/Scene/Entity.h"
#include "Bellows/Scene/Scene.h"
#include "Bellows/Text/RichText.h"
#include "Bellows/UI/Accessibility.h"
#include "Bellows/UI/UITheme.h"

#include <glm/gtc/matrix_transform.hpp>

#include <cmath>
#include <filesystem>
#include <limits>

using namespace Bellows;

namespace {

	// Leaves the settings as the tests found them: the defaults, not playing.
	struct AccessibilityReset
	{
		~AccessibilityReset() { Accessibility::EndPlay({}); }
	};

}

TEST_CASE("Accessibility settings keep their ranges and read back from JSON")
{
	CHECK(ColorBlindModeFromString("Deuteranopia") == ColorBlindMode::Deuteranopia);
	CHECK(ColorBlindModeFromString("NONE") == ColorBlindMode::None);
	CHECK_FALSE(ColorBlindModeFromString("red").has_value());
	CHECK(std::string(ColorBlindModeToString(ColorBlindMode::Tritanopia)) == "tritanopia");

	AccessibilitySettings settings;
	settings.TextScale = 9.0f;
	settings.ColorBlindStrength = -1.0f;
	settings.SubtitleScale = std::numeric_limits<float>::quiet_NaN();
	settings.SubtitleBackground = 2.0f;
	settings.Clamp();
	CHECK(settings.TextScale == AccessibilitySettings::c_MaxTextScale);
	CHECK(settings.ColorBlindStrength == 0.0f);
	CHECK(settings.SubtitleScale == 1.0f);
	CHECK(settings.SubtitleBackground == 1.0f);

	AccessibilitySettings chosen;
	chosen.TextScale = 1.5f;
	chosen.ColorBlind = ColorBlindMode::Protanopia;
	chosen.ColorBlindStrength = 0.7f;
	chosen.ReduceMotion = true;
	chosen.HighContrast = true;
	chosen.Subtitles = false;
	chosen.SubtitleScale = 1.25f;
	chosen.SubtitleBackground = 0.2f;
	CHECK(AccessibilitySettings::FromJson(chosen.ToJson()) == chosen);

	// Missing or unreadable values keep the defaults given.
	AccessibilitySettings defaults;
	defaults.TextScale = 2.0f;
	const AccessibilitySettings partial = AccessibilitySettings::FromJson(Json::parse(R"({ "ReduceMotion": true, "ColorBlind": "purple", "TextScale": "big" })"), defaults);
	CHECK(partial.ReduceMotion);
	CHECK(partial.ColorBlind == ColorBlindMode::None);
	CHECK(partial.TextScale == 2.0f);
	CHECK(AccessibilitySettings::FromJson(Json::array(), defaults) == defaults);
}

TEST_CASE("A player's accessibility choices are loaded when play starts and saved as they change")
{
	AccessibilityReset reset;
	const std::filesystem::path folder = BellowsTests::GetTestOutputDirectory() / "AccessibilityPlayer";
	std::error_code error;
	std::filesystem::remove_all(folder, error);
	const std::filesystem::path file = Accessibility::GetPlayerFile(folder);
	CHECK(file == folder / "Settings" / "Accessibility.json");

	AccessibilitySettings defaults;
	defaults.TextScale = 1.25f;
	Accessibility::EndPlay(defaults);
	CHECK_FALSE(Accessibility::IsPlaying());
	CHECK(Accessibility::Get().TextScale == 1.25f);

	SUBCASE("A first play starts from the project's defaults, and a change is saved at once")
	{
		Accessibility::BeginPlay(defaults, file);
		CHECK(Accessibility::IsPlaying());
		CHECK(Accessibility::Get() == defaults);
		CHECK_FALSE(std::filesystem::exists(file));

		AccessibilitySettings changed = Accessibility::Get();
		changed.ReduceMotion = true;
		changed.TextScale = 2.0f;
		Accessibility::Set(changed);
		CHECK(Accessibility::Get() == changed);
		REQUIRE(std::filesystem::exists(file));

		// Play stops: the editor is back to the defaults, and the player's file stays as it was.
		Accessibility::EndPlay(defaults);
		CHECK(Accessibility::Get() == defaults);
		const AccessibilitySettings saved = AccessibilitySettings::FromJson(Json::parse(*FileSystem::ReadTextFile(file)));
		CHECK(saved.ReduceMotion);
		CHECK(saved.TextScale == 2.0f);

		// The next play starts with the player's choices.
		Accessibility::BeginPlay(defaults, file);
		CHECK(Accessibility::Get().ReduceMotion);
		CHECK(Accessibility::Get().TextScale == 2.0f);
	}
	SUBCASE("Changes outside play aren't saved for a player")
	{
		AccessibilitySettings changed = defaults;
		changed.HighContrast = true;
		Accessibility::Set(changed);
		CHECK(Accessibility::Get().HighContrast);
		CHECK_FALSE(std::filesystem::exists(file));
	}
	SUBCASE("A damaged file is moved aside and the defaults are used")
	{
		REQUIRE(FileSystem::WriteTextFile(file, "{ not json"));
		Accessibility::BeginPlay(defaults, file);
		CHECK(Accessibility::Get() == defaults);
		CHECK_FALSE(std::filesystem::exists(file));
		CHECK(std::filesystem::exists(folder / "Settings" / "Accessibility.damaged.json"));
	}
}

TEST_CASE("The color-blind filter leaves grays alone and makes red and green easier to tell apart")
{
	CHECK(ColorBlindFilter::GetCorrection(ColorBlindMode::None, 1.0f) == glm::mat3(1.0f));
	CHECK(ColorBlindFilter::GetCorrection(ColorBlindMode::Deuteranopia, 0.0f) == glm::mat3(1.0f));
	CHECK(ColorBlindFilter::GetCorrection(ColorBlindMode::Deuteranopia, std::numeric_limits<float>::quiet_NaN()) == glm::mat3(1.0f));

	const auto seenApart = [](ColorBlindMode mode, const glm::mat3& correction, glm::vec3 a, glm::vec3 b)
	{
		const glm::mat3 simulation = ColorBlindFilter::GetSimulation(mode);
		return glm::length(simulation * (correction * a) - simulation * (correction * b));
	};
	for (ColorBlindMode mode : { ColorBlindMode::Protanopia, ColorBlindMode::Deuteranopia, ColorBlindMode::Tritanopia })
	{
		CAPTURE(ColorBlindModeToString(mode));
		const glm::mat3 correction = ColorBlindFilter::GetCorrection(mode, 1.0f);
		// Grays, black and white come out as they went in.
		for (float gray : { 0.0f, 0.2f, 0.5f, 1.0f })
		{
			const glm::vec3 out = ColorBlindFilter::Apply(glm::vec3(gray), correction);
			CHECK(out.r == doctest::Approx(gray).epsilon(0.002));
			CHECK(out.g == doctest::Approx(gray).epsilon(0.002));
			CHECK(out.b == doctest::Approx(gray).epsilon(0.002));
		}
		// HDR highlights above 1 pass through the curve without being cut.
		CHECK(ColorBlindFilter::Apply(glm::vec3(1.5f), correction).r == doctest::Approx(1.5f).epsilon(0.002));
		// The pair this kind of color blindness confuses looks further apart after the correction.
		const glm::vec3 a = mode == ColorBlindMode::Tritanopia ? glm::vec3(0.1f, 0.3f, 0.8f) : glm::vec3(0.8f, 0.2f, 0.1f);
		const glm::vec3 b = mode == ColorBlindMode::Tritanopia ? glm::vec3(0.1f, 0.6f, 0.3f) : glm::vec3(0.3f, 0.6f, 0.1f);
		CHECK(seenApart(mode, correction, a, b) > seenApart(mode, glm::mat3(1.0f), a, b) * 1.2f);
		// Half strength is halfway between no change and the full correction.
		const glm::mat3 half = ColorBlindFilter::GetCorrection(mode, 0.5f);
		const glm::mat3 between = (glm::mat3(1.0f) + correction) * 0.5f;
		for (int column = 0; column < 3; column++)
		{
			for (int row = 0; row < 3; row++)
				CHECK(half[column][row] == doctest::Approx(between[column][row]).epsilon(1e-5));
		}
	}
}

TEST_CASE("Reduce motion skips theme fades, calms camera shake and stills moving letters")
{
	AccessibilityReset reset;
	AccessibilitySettings calm;
	calm.ReduceMotion = true;

	SUBCASE("A theme switch with a fade happens at once")
	{
		Scene::ResetGameUITheme();
		Accessibility::Set(calm);
		Scene::SetGameUITheme(c_DarkUIThemePath, 2.0f);
		CHECK(WriteUITheme(*Scene::ResolveCanvasTheme("")) == WriteUITheme(*GetBuiltinUITheme(c_DarkUIThemePath)));
		Scene::ResetGameUITheme();
	}
	SUBCASE("Camera shake moves the view a quarter as far")
	{
		CameraShake shake;
		shake.Start(1.0f, 1.0f);
		shake.Update(0.1f);
		const glm::vec3 full(shake.GetOffset()[3]);
		const glm::vec3 calmed(shake.GetOffset(CameraShake::c_ReducedMotionScale)[3]);
		REQUIRE(glm::length(full) > 0.0f);
		CHECK(glm::length(calmed) == doctest::Approx(glm::length(full) * 0.25f).epsilon(0.01));
	}
	SUBCASE("Wave, shake and tornado letters stay in place, and rainbow colors hold")
	{
		const RichText text = ParseRichText("[wave]a[/wave][shake]b[/shake][tornado]c[/tornado][rainbow]d[/rainbow]");
		RichTextGlyph glyph;
		for (uint32_t i = 0; i < 4; i++)
		{
			glyph.Character = i;
			glyph.Style = text.CharacterStyles[i];
			glyph.Size = 32.0f;
			glyph.Quad.Min.x = 20.0f * static_cast<float>(i);
			for (float time : { 0.3f, 1.7f })
			{
				const RichTextCharacterLook look = GetRichTextCharacterLook(text, glyph, glm::vec4(1.0f), time, -1, true);
				CHECK(look.Offset == glm::vec2(0.0f));
				CHECK(look.Color == GetRichTextCharacterLook(text, glyph, glm::vec4(1.0f), 0.0f, -1, true).Color);
			}
		}
	}
}

TEST_CASE("Subtitles show for their time, the newest at the bottom, three at most, and go when play stops")
{
	Ref<Scene> scene = CreateRef<Scene>("Subtitles");
	scene->OnRuntimeStart();
	scene->ShowSubtitle("First line", 1.0f, "Old Dan");
	scene->ShowSubtitle("", 1.0f);		// Nothing to show: ignored
	scene->ShowSubtitle("Second", 0.0f);	// No time: ignored
	REQUIRE(scene->GetSubtitles().size() == 1);
	CHECK(scene->GetSubtitles()[0].Speaker == "Old Dan");
	scene->ShowSubtitle("Second", 3.0f);
	scene->ShowSubtitle("Third", 3.0f);
	scene->ShowSubtitle("Fourth", 3.0f);
	REQUIRE(scene->GetSubtitles().size() == Scene::c_MaxSubtitles);
	CHECK(scene->GetSubtitles().front().Text == "Second");
	CHECK(scene->GetSubtitles().back().Text == "Fourth");

	// Game time runs them down; a paused game holds them.
	scene->OnUpdateRuntime(Timestep(1.5f));
	CHECK(scene->GetSubtitles().size() == 3);
	scene->SetGamePaused(true);
	scene->OnUpdateRuntime(Timestep(5.0f));
	CHECK(scene->GetSubtitles().size() == 3);
	scene->SetGamePaused(false);
	scene->OnUpdateRuntime(Timestep(2.0f));
	CHECK(scene->GetSubtitles().empty());

	scene->ShowSubtitle("Again", 10.0f);
	scene->OnRuntimeStop();
	CHECK(scene->GetSubtitles().empty());
}

TEST_CASE("[gpu] The color-blind filter corrects the game's view as its C++ copy does, once, and leaves camera textures true")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();
	RuntimeTextures::Clear();
	AssetManager::SetAssetDirectory(BellowsTests::GetTestOutputDirectory() / "ColorFilterRender");
	const AccessibilitySettings before = Accessibility::Get();

	Ref<Scene> scene = CreateRef<Scene>("Color filter");
	SceneRendererSettings& settings = scene->GetSettings().Rendering;
	settings.BloomEnabled = false;
	settings.FXAAEnabled = false;
	settings.Vignette = 0.0f;

	// A green panel over the view, and far off a red cube that a camera draws into a texture.
	Entity canvas = scene->CreateEntity("Canvas");
	canvas.AddComponent<UICanvasComponent>().ScaleMode = UIScaleMode::ConstantPixels;
	Entity panel = scene->CreateEntity("Panel");
	scene->SetParent(panel, canvas);
	auto& rect = panel.AddComponent<UIRectComponent>();
	rect.AnchorMin = rect.AnchorMax = glm::vec2(0.0f);
	rect.OffsetMin = glm::vec2(10.0f);
	rect.OffsetMax = glm::vec2(60.0f);
	const glm::vec4 green(0.3f, 0.7f, 0.2f, 1.0f);
	panel.AddComponent<UIImageComponent>().Color = green;

	Ref<Material> red = CreateRef<Material>("Red");
	red->EditProperties().Unlit = true;
	red->EditProperties().AlbedoColor = glm::vec4(0.9f, 0.1f, 0.1f, 1.0f);
	AssetManager::RegisterMaterial("Materials/Red.bmat", red);
	Entity cube = scene->CreateEntity("Red Cube");
	cube.GetTransform().Translation = { 100.0f, 0.0f, 0.0f };
	cube.GetTransform().Scale = glm::vec3(4.0f);
	auto& cubeRenderer = cube.AddComponent<MeshRendererComponent>();
	cubeRenderer.MeshPath = "Builtin/Cube";
	cubeRenderer.MaterialPath = "Materials/Red.bmat";
	std::string error;
	Ref<RuntimeTexture> texture = RuntimeTextures::Create("Mirror", 32, 32, glm::u8vec4(0), error);
	REQUIRE(texture);
	Entity mirror = scene->CreateEntity("Mirror Camera");
	mirror.GetTransform().Translation = { 100.0f, 0.0f, 4.0f };
	mirror.AddComponent<CameraComponent>().TargetTexture = "Mirror";

	scene->OnRuntimeStart();
	SceneRenderer renderer;
	renderer.SetViewportSize(96, 96);
	RenderCamera camera;
	camera.Position = glm::vec3(0.0f, 0.0f, 5.0f);
	camera.View = glm::lookAt(camera.Position, glm::vec3(0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
	camera.Projection = glm::perspective(glm::radians(45.0f), 1.0f, 0.1f, 500.0f);
	const auto render = [&](ColorBlindMode mode, glm::u8vec4& cameraPixel)
	{
		AccessibilitySettings chosen = before;
		chosen.ColorBlind = mode;
		chosen.ColorBlindStrength = 1.0f;
		Accessibility::Set(chosen);
		for (int frame = 0; frame < 2; frame++)
			scene->OnRender(renderer, camera);
		cameraPixel = texture->GetPixel(16, 16);
		return Renderer::ReadbackTexture(renderer.GetFinalImage());
	};

	glm::u8vec4 trueCamera, filteredCamera;
	const Image plain = render(ColorBlindMode::None, trueCamera);
	const Image filtered = render(ColorBlindMode::Deuteranopia, filteredCamera);
	Accessibility::Set(before);
	REQUIRE(plain.IsValid());
	REQUIRE(filtered.IsValid());
	filtered.SavePNG(BellowsTests::GetTestOutputDirectory() / "ColorFilter.png");

	// The panel's pixel is what the C++ copy makes of the unfiltered one.
	const glm::u8vec4 source = plain.GetPixel(35, 35);
	const glm::vec3 expected = ColorBlindFilter::Apply(glm::vec3(source) / 255.0f,
		ColorBlindFilter::GetCorrection(ColorBlindMode::Deuteranopia, 1.0f));
	const glm::u8vec4 result = filtered.GetPixel(35, 35);
	INFO("source ", int(source.r), " ", int(source.g), " ", int(source.b), " result ", int(result.r), " ", int(result.g), " ", int(result.b));
	for (int channel = 0; channel < 3; channel++)
		CHECK(std::abs(static_cast<int>(result[channel]) - static_cast<int>(std::round(std::clamp(expected[channel], 0.0f, 1.0f) * 255.0f))) <= 2);
	CHECK(result != source);

	// A camera's texture is part of the game's view, which is corrected once as a whole.
	CHECK(trueCamera.r > 150);
	CHECK(filteredCamera == trueCamera);

	scene->OnRuntimeStop();
	RuntimeTextures::Clear();
	AssetManager::SetAssetDirectory({});
	CHECK(RenderDevice::GetValidationErrorCount() == 0);
}
