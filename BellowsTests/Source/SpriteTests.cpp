#include <doctest/doctest.h>

#include "TestUtilities.h"

#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Core/Application.h"
#include "Bellows/Math/Math.h"
#include "Bellows/Renderer/Image.h"
#include "Bellows/Renderer/RenderDevice.h"
#include "Bellows/Renderer/Renderer.h"
#include "Bellows/Renderer/SceneRenderer.h"
#include "Bellows/Scene/Components.h"
#include "Bellows/Scene/Entity.h"
#include "Bellows/Scene/Scene.h"
#include "Bellows/Scene/SceneSerializer.h"
#include "Bellows/Scene/SpriteSystem.h"

#include <glm/gtc/matrix_transform.hpp>

#include <cmath>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

using namespace Bellows;

namespace {

	bool Near(glm::vec2 a, glm::vec2 b, float tolerance = 1e-4f) { return glm::all(glm::lessThanEqual(glm::abs(a - b), glm::vec2(tolerance))); }
	bool Near(glm::vec3 a, glm::vec3 b, float tolerance = 1e-4f) { return glm::all(glm::lessThanEqual(glm::abs(a - b), glm::vec3(tolerance))); }

	std::vector<SpriteVertex> Build(const SpriteRendererComponent& sprite, glm::vec2 imageSize, const glm::mat4& world = glm::mat4(1.0f))
	{
		std::vector<SpriteVertex> vertices;
		SpriteSystem::BuildVertices(sprite, imageSize, world, 7, vertices);
		return vertices;
	}

}

TEST_CASE("Sprites and 2D cameras are saved and loaded")
{
	Scene scene("Sprites");
	Entity hero = scene.CreateEntity("Hero");
	SpriteRendererComponent& sprite = hero.AddComponent<SpriteRendererComponent>();
	sprite.TexturePath = "Sprites/Hero.png";
	sprite.Color = glm::vec4(0.5f, 0.25f, 1.0f, 0.75f);
	sprite.Region = glm::vec4(16.0f, 0.0f, 16.0f, 32.0f);
	sprite.Pivot = glm::vec2(0.5f, 0.0f);
	sprite.PixelsPerUnit = 16.0f;
	sprite.FlipX = true;
	sprite.Filter = TextureFilter::Nearest;
	sprite.SortingLayer = 2;
	sprite.OrderInLayer = -3;
	sprite.DrawMode = SpriteDrawMode::Sliced;
	sprite.Size = glm::vec2(3.0f, 2.0f);
	sprite.Border = glm::vec4(4.0f, 3.0f, 2.0f, 1.0f);
	sprite.Visible = false;

	Entity camera = scene.CreateEntity("Camera 2D");
	camera.AddComponent<CameraComponent>().OrthographicSize = 9.0f;
	Camera2DComponent& camera2D = camera.AddComponent<Camera2DComponent>();
	camera2D.Zoom = 2.0f;
	camera2D.PixelPerfect = true;
	camera2D.PixelsPerUnit = 16.0f;
	camera2D.Follow = hero.GetUUID();
	camera2D.FollowOffset = glm::vec2(1.0f, 2.0f);
	camera2D.FollowSmoothing = 0.25f;
	camera2D.UseLimits = true;
	camera2D.LimitMin = glm::vec2(-5.0f, -6.0f);
	camera2D.LimitMax = glm::vec2(7.0f, 8.0f);

	const Json json = SceneSerializer::SerializeToJson(scene);
	Scene loaded("Loaded");
	REQUIRE(SceneSerializer::DeserializeFromJson(loaded, json));
	Entity loadedHero = loaded.TryGetEntityByUUID(hero.GetUUID());
	REQUIRE(loadedHero);
	const SpriteRendererComponent& readSprite = loadedHero.GetComponent<SpriteRendererComponent>();
	CHECK(readSprite.TexturePath == "Sprites/Hero.png");
	CHECK(readSprite.Color == sprite.Color);
	CHECK(readSprite.Region == sprite.Region);
	CHECK(readSprite.Pivot == sprite.Pivot);
	CHECK(readSprite.PixelsPerUnit == 16.0f);
	CHECK(readSprite.FlipX);
	CHECK_FALSE(readSprite.FlipY);
	CHECK(readSprite.Filter == TextureFilter::Nearest);
	CHECK(readSprite.SortingLayer == 2);
	CHECK(readSprite.OrderInLayer == -3);
	CHECK(readSprite.DrawMode == SpriteDrawMode::Sliced);
	CHECK(readSprite.Size == sprite.Size);
	CHECK(readSprite.Border == sprite.Border);
	CHECK_FALSE(readSprite.Visible);
	Entity loadedCamera = loaded.TryGetEntityByUUID(camera.GetUUID());
	REQUIRE(loadedCamera);
	const Camera2DComponent& readCamera = loadedCamera.GetComponent<Camera2DComponent>();
	CHECK(readCamera.Zoom == 2.0f);
	CHECK(readCamera.PixelPerfect);
	CHECK(readCamera.PixelsPerUnit == 16.0f);
	CHECK(readCamera.Follow == hero.GetUUID());
	CHECK(readCamera.FollowOffset == camera2D.FollowOffset);
	CHECK(readCamera.FollowSmoothing == 0.25f);
	CHECK(readCamera.UseLimits);
	CHECK(readCamera.LimitMin == camera2D.LimitMin);
	CHECK(readCamera.LimitMax == camera2D.LimitMax);
	CHECK(SceneSerializer::SerializeToJson(loaded)["Entities"].dump() == json["Entities"].dump());

	// A file with a 2D camera but no Camera still gets one, and unknown names keep the defaults.
	Json partial = json;
	for (Json& entity : partial["Entities"])
	{
		entity.erase("Camera");
		if (entity.contains("SpriteRenderer"))
		{
			entity["SpriteRenderer"]["DrawMode"] = "Tiled";
			entity["SpriteRenderer"]["Filter"] = "Blurry";
		}
	}
	Scene partialScene("Partial");
	REQUIRE(SceneSerializer::DeserializeFromJson(partialScene, partial));
	CHECK(partialScene.TryGetEntityByUUID(camera.GetUUID()).HasComponent<CameraComponent>());
	Entity partialHero = partialScene.TryGetEntityByUUID(hero.GetUUID());
	REQUIRE(partialHero);
	const SpriteRendererComponent& defaults = partialHero.GetComponent<SpriteRendererComponent>();
	CHECK(defaults.DrawMode == SpriteDrawMode::Simple);
	CHECK(defaults.Filter == TextureFilter::Linear);
}

TEST_CASE("A copied 2D camera follows the copy of an entity copied with it")
{
	Scene scene("Follow copies");
	Entity rig = scene.CreateEntity("Rig");
	Entity hero = scene.CreateChildEntity(rig, "Hero");
	Entity camera = scene.CreateChildEntity(rig, "Camera");
	camera.AddComponent<CameraComponent>();
	camera.AddComponent<Camera2DComponent>().Follow = hero.GetUUID();
	Entity outside = scene.CreateEntity("Outside");
	Entity watcher = scene.CreateChildEntity(rig, "Watcher");
	watcher.AddComponent<CameraComponent>();
	watcher.AddComponent<Camera2DComponent>().Follow = outside.GetUUID();

	auto check = [&](Entity copy)
	{
		REQUIRE(copy);
		Entity copiedHero, copiedCamera, copiedWatcher;
		for (Entity child : copy.GetChildren())
		{
			if (child.GetName() == "Hero") copiedHero = child;
			if (child.GetName() == "Camera") copiedCamera = child;
			if (child.GetName() == "Watcher") copiedWatcher = child;
		}
		REQUIRE(copiedHero);
		REQUIRE(copiedCamera);
		REQUIRE(copiedWatcher);
		CHECK(copiedHero != hero);
		CHECK(copiedCamera.GetComponent<Camera2DComponent>().Follow == copiedHero.GetUUID());
		CHECK(copiedWatcher.GetComponent<Camera2DComponent>().Follow == outside.GetUUID());
	};
	check(scene.DuplicateEntity(rig));
	check(SceneSerializer::DeserializeEntityTree(scene, SceneSerializer::SerializeEntityTree(rig), true));
}

TEST_CASE("A sprite's quad: its region at its pixels per unit, around its pivot, flipped")
{
	SpriteRendererComponent sprite;
	sprite.PixelsPerUnit = 16.0f;

	// The whole 32 x 16 image: 2 x 1 units around the middle, the image's top at the top.
	std::vector<SpriteVertex> quad = Build(sprite, { 32.0f, 16.0f });
	REQUIRE(quad.size() == 6);
	CHECK(Near(quad[0].Position, { -1.0f, -0.5f, 0.0f }));	// Bottom-left
	CHECK(Near(quad[0].TexCoord, { 0.0f, 1.0f }));
	CHECK(Near(quad[2].Position, { 1.0f, 0.5f, 0.0f }));	// Top-right
	CHECK(Near(quad[2].TexCoord, { 1.0f, 0.0f }));
	CHECK(Near(quad[5].Position, { -1.0f, 0.5f, 0.0f }));	// Top-left
	CHECK(quad[0].EntityID == 7);
	CHECK(quad[0].Color == glm::vec4(1.0f));
	CHECK(SpriteSystem::GetSize(sprite, { 32.0f, 16.0f }) == glm::vec2(2.0f, 1.0f));

	// A sprite sheet's cell, from the pivot at its bottom-left, mirrored left to right.
	sprite.Region = glm::vec4(8.0f, 0.0f, 8.0f, 16.0f);
	sprite.Pivot = glm::vec2(0.0f);
	sprite.FlipX = true;
	quad = Build(sprite, { 32.0f, 16.0f });
	REQUIRE(quad.size() == 6);
	CHECK(Near(quad[0].Position, { 0.0f, 0.0f, 0.0f }));
	CHECK(Near(quad[0].TexCoord, { 0.5f, 1.0f }));
	CHECK(Near(quad[2].Position, { 0.5f, 1.0f, 0.0f }));
	CHECK(Near(quad[2].TexCoord, { 0.25f, 0.0f }));

	// Upside down, moved and scaled with the entity.
	sprite.FlipX = false;
	sprite.FlipY = true;
	const glm::mat4 world = glm::scale(glm::translate(glm::mat4(1.0f), glm::vec3(5.0f, 0.0f, -2.0f)), glm::vec3(2.0f));
	quad = Build(sprite, { 32.0f, 16.0f }, world);
	CHECK(Near(quad[0].Position, { 5.0f, 0.0f, -2.0f }));
	CHECK(Near(quad[0].TexCoord, { 0.25f, 0.0f }));
	CHECK(Near(quad[2].Position, { 6.0f, 2.0f, -2.0f }));

	// A region past the image is kept inside it, and one with no size shows it all.
	sprite.Region = glm::vec4(24.0f, 8.0f, 100.0f, 100.0f);
	CHECK(SpriteSystem::GetRegion(sprite, { 32.0f, 16.0f }) == glm::vec4(24.0f, 8.0f, 8.0f, 8.0f));
	sprite.Region = glm::vec4(4.0f, 4.0f, 0.0f, 10.0f);
	CHECK(SpriteSystem::GetRegion(sprite, { 32.0f, 16.0f }) == glm::vec4(0.0f, 0.0f, 32.0f, 16.0f));
	sprite.Region = glm::vec4(std::nanf(""), 0.0f, 8.0f, 8.0f);
	CHECK(SpriteSystem::GetRegion(sprite, { 32.0f, 16.0f }) == glm::vec4(0.0f, 0.0f, 32.0f, 16.0f));

	// Without an image it's a one-unit square of its color, whatever its pixels per unit.
	SpriteRendererComponent plain;
	plain.PixelsPerUnit = 32.0f;
	plain.Color = glm::vec4(1.0f, 0.0f, 0.0f, 0.5f);
	quad = Build(plain, { 0.0f, 0.0f });
	REQUIRE(quad.size() == 6);
	CHECK(Near(quad[0].Position, { -0.5f, -0.5f, 0.0f }));
	CHECK(Near(quad[2].Position, { 0.5f, 0.5f, 0.0f }));
	CHECK(quad[0].Color == plain.Color);

	// Numbers that aren't numbers fall back to safe ones.
	plain.PixelsPerUnit = std::nanf("");
	plain.Pivot = glm::vec2(std::nanf(""));
	plain.Color = glm::vec4(std::nanf(""));
	quad = Build(plain, { 100.0f, 100.0f });
	REQUIRE(quad.size() == 6);
	CHECK(Near(quad[2].Position, { 0.5f, 0.5f, 0.0f }));
	CHECK(quad[0].Color == glm::vec4(1.0f));
}

TEST_CASE("A sliced sprite keeps its border's size and stretches its middle")
{
	SpriteRendererComponent panel;
	panel.DrawMode = SpriteDrawMode::Sliced;
	panel.PixelsPerUnit = 10.0f;
	panel.Border = glm::vec4(10.0f);
	panel.Size = glm::vec2(5.0f, 3.0f);

	std::vector<SpriteVertex> quads = Build(panel, { 30.0f, 30.0f });
	REQUIRE(quads.size() == 9 * 6);
	CHECK(SpriteSystem::GetSize(panel, { 30.0f, 30.0f }) == glm::vec2(5.0f, 3.0f));
	// The bottom-left corner: one unit square, the image's bottom-left 10 pixels.
	CHECK(Near(quads[0].Position, { -2.5f, -1.5f, 0.0f }));
	CHECK(Near(quads[0].TexCoord, { 0.0f, 1.0f }));
	CHECK(Near(quads[2].Position, { -1.5f, -0.5f, 0.0f }));
	CHECK(Near(quads[2].TexCoord, { 1.0f / 3.0f, 2.0f / 3.0f }));
	// The middle: stretched over what's left, the image's middle 10 pixels.
	CHECK(Near(quads[4 * 6].Position, { -1.5f, -0.5f, 0.0f }));
	CHECK(Near(quads[4 * 6 + 2].Position, { 1.5f, 0.5f, 0.0f }));
	CHECK(Near(quads[4 * 6].TexCoord, { 1.0f / 3.0f, 2.0f / 3.0f }));
	CHECK(Near(quads[4 * 6 + 2].TexCoord, { 2.0f / 3.0f, 1.0f / 3.0f }));
	// The top-right corner.
	CHECK(Near(quads[8 * 6 + 2].Position, { 2.5f, 1.5f, 0.0f }));
	CHECK(Near(quads[8 * 6 + 2].TexCoord, { 1.0f, 0.0f }));

	// Too small for its border: the border shrinks to fit and the middle goes.
	panel.Size = glm::vec2(1.0f);
	quads = Build(panel, { 30.0f, 30.0f });
	REQUIRE(quads.size() == 4 * 6);
	CHECK(Near(quads[0].Position, { -0.5f, -0.5f, 0.0f }));
	CHECK(Near(quads[2].Position, { 0.0f, 0.0f, 0.0f }));

	// Mirrored: the left of the panel shows the image's right border, mirrored.
	panel.Border = glm::vec4(10.0f, 0.0f, 5.0f, 0.0f);
	panel.Size = glm::vec2(4.0f, 1.0f);
	panel.Pivot = glm::vec2(0.0f);
	panel.FlipX = true;
	quads = Build(panel, { 30.0f, 30.0f });
	REQUIRE(quads.size() == 3 * 6);
	CHECK(Near(quads[0].Position, { 0.0f, 0.0f, 0.0f }));
	CHECK(Near(quads[1].Position, { 0.5f, 0.0f, 0.0f }));
	CHECK(quads[0].TexCoord.x == doctest::Approx(1.0f));
	CHECK(quads[1].TexCoord.x == doctest::Approx(25.0f / 30.0f));
	CHECK(Near(quads[2 * 6 + 1].Position, { 4.0f, 0.0f, 0.0f }));
	CHECK(quads[2 * 6].TexCoord.x == doctest::Approx(10.0f / 30.0f));
	CHECK(quads[2 * 6 + 1].TexCoord.x == doctest::Approx(0.0f));
	CHECK(SpriteDrawModeFromString("Sliced") == SpriteDrawMode::Sliced);
	CHECK_FALSE(SpriteDrawModeFromString("sliced").has_value());
	CHECK(std::string(SpriteDrawModeToString(SpriteDrawMode::Simple)) == "Simple");
}

TEST_CASE("A 2D camera's view: zoom, whole-pixel sizes, limits and following")
{
	CameraComponent camera;
	camera.OrthographicSize = 10.0f;
	Camera2DComponent camera2D;

	SUBCASE("zoom divides the height; the width follows the viewport")
	{
		camera2D.Zoom = 2.0f;
		const SpriteSystem::CameraView view = SpriteSystem::ComputeView(camera, camera2D, { 3.0f, 4.0f }, { 1600.0f, 900.0f });
		CHECK(Near(view.HalfSize, { 2.5f * 16.0f / 9.0f, 2.5f }));
		CHECK(Near(view.Center, { 3.0f, 4.0f }));
		CHECK(view.PixelScale == 0.0f);
		camera2D.Zoom = std::nanf("");
		CHECK(SpriteSystem::ComputeView(camera, camera2D, {}, { 100.0f, 100.0f }).HalfSize.y == doctest::Approx(5.0f));
	}

	SUBCASE("pixel perfect: the largest whole scale that shows the height, on the screen's pixel grid")
	{
		camera2D.PixelPerfect = true;
		camera2D.PixelsPerUnit = 16.0f;
		// 720 / (10 * 16) = 4.5, so each sprite pixel is 4 screen pixels and the view is 720 / 64 high.
		SpriteSystem::CameraView view = SpriteSystem::ComputeView(camera, camera2D, { 0.01f, 0.0f }, { 1280.0f, 720.0f });
		CHECK(view.PixelScale == 4.0f);
		CHECK(Near(view.HalfSize, { 10.0f, 5.625f }));
		const glm::vec2 corner = (view.Center - view.HalfSize) * 64.0f;
		CHECK(corner.x == doctest::Approx(std::round(corner.x)));
		CHECK(corner.y == doctest::Approx(std::round(corner.y)));
		CHECK(std::abs(view.Center.x - 0.01f) <= 0.5f / 64.0f);
		// A viewport too small for the height still draws sprite pixels one screen pixel big.
		view = SpriteSystem::ComputeView(camera, camera2D, {}, { 100.0f, 100.0f });
		CHECK(view.PixelScale == 1.0f);
		CHECK(view.HalfSize.y == doctest::Approx(100.0f / 16.0f * 0.5f));
	}

	SUBCASE("limits keep the view inside them, centered when it's wider than they are")
	{
		camera2D.UseLimits = true;
		camera2D.LimitMin = { -10.0f, -10.0f };
		camera2D.LimitMax = { 10.0f, 10.0f };
		SpriteSystem::CameraView view = SpriteSystem::ComputeView(camera, camera2D, { 100.0f, -100.0f }, { 1600.0f, 900.0f });
		CHECK(Near(view.Center, { 10.0f - 5.0f * 16.0f / 9.0f, -5.0f }));
		camera2D.LimitMin = { 2.0f, 0.0f };
		camera2D.LimitMax = { 0.0f, 20.0f };	// Corners given the wrong way round still make the rectangle
		view = SpriteSystem::ComputeView(camera, camera2D, { 100.0f, 3.0f }, { 1600.0f, 900.0f });
		CHECK(Near(view.Center, { 1.0f, 5.0f }));
	}

	SUBCASE("following closes the same share of the gap in the same time at any frame rate")
	{
		CHECK(SpriteSystem::Follow({ 0.0f, 0.0f }, { 4.0f, 2.0f }, 0.0f, 0.016f) == glm::vec2(4.0f, 2.0f));
		const glm::vec2 once = SpriteSystem::Follow({ 0.0f, 0.0f }, { 4.0f, 0.0f }, 1.0f, 1.0f);
		CHECK(once.x == doctest::Approx(4.0f * (1.0f - std::exp(-1.0f))));
		const glm::vec2 twice = SpriteSystem::Follow(SpriteSystem::Follow({ 0.0f, 0.0f }, { 4.0f, 0.0f }, 1.0f, 0.5f), { 4.0f, 0.0f }, 1.0f, 0.5f);
		CHECK(twice.x == doctest::Approx(once.x));
		CHECK(SpriteSystem::Follow({ 1.0f, 1.0f }, { std::nanf(""), 0.0f }, 0.5f, 0.1f) == glm::vec2(1.0f, 1.0f));
	}
}

TEST_CASE("The scene sees through a 2D camera, which follows its entity during play")
{
	Ref<Scene> scene = CreateRef<Scene>("2D camera");
	scene->OnViewportResize(200, 100);
	Entity hero = scene->CreateEntity("Hero");
	hero.GetTransform().Translation = glm::vec3(5.0f, 6.0f, 0.0f);
	Entity camera = scene->CreateEntity("Camera");
	camera.GetTransform().Translation = glm::vec3(3.0f, 4.0f, 0.0f);
	camera.GetTransform().SetRotationEuler(glm::radians(glm::vec3(0.0f, 40.0f, 0.0f)));	// Left out: 2D cameras look down -Z
	CameraComponent& lens = camera.AddComponent<CameraComponent>();
	lens.OrthographicSize = 10.0f;
	lens.FarClip = 100.0f;
	Camera2DComponent& camera2D = camera.AddComponent<Camera2DComponent>();

	RenderCamera view;
	REQUIRE(scene->GetPrimaryCamera(2.0f, view));
	auto project = [&](const glm::vec3& point)
	{
		const glm::vec4 clip = view.Projection * view.View * glm::vec4(point, 1.0f);
		return glm::vec3(clip) / clip.w;
	};
	CHECK(Near(project({ 3.0f, 4.0f, 0.0f }), { 0.0f, 0.0f, 0.5f }, 1e-3f));
	CHECK(Near(glm::vec2(project({ 13.0f, 9.0f, 0.0f })), { 1.0f, 1.0f }, 1e-4f));
	// Sprites in front of and behind the camera's own Z are inside its depth range.
	CHECK(project({ 3.0f, 4.0f, 40.0f }).z > 0.0f);
	CHECK(project({ 3.0f, 4.0f, -40.0f }).z < 1.0f);
	CHECK(view.NearClip > 0.0f);

	camera2D.Follow = hero.GetUUID();
	camera2D.FollowOffset = glm::vec2(1.0f, 0.0f);
	CHECK(camera.GetTransform().Translation.x == 3.0f);	// Only during play
	scene->OnRuntimeStart();
	scene->OnUpdateRuntime(1.0f / 60.0f);
	CHECK(Near(camera.GetTransform().Translation, { 6.0f, 6.0f, 0.0f }));
	camera2D.FollowSmoothing = 0.5f;
	hero.GetTransform().Translation.x = 16.0f;
	scene->OnUpdateRuntime(0.5f);
	CHECK(camera.GetTransform().Translation.x == doctest::Approx(6.0f + 11.0f * (1.0f - std::exp(-1.0f))).epsilon(1e-4));
	scene->OnRuntimeStop();
}

namespace {

	constexpr uint32_t c_Size = 64;

	// Straight down -Z at 16 screen pixels per unit: (0, 0) is the middle of the image.
	RenderCamera FlatCamera()
	{
		RenderCamera camera;
		camera.Position = glm::vec3(0.0f, 0.0f, 5.0f);
		camera.View = glm::lookAt(camera.Position, glm::vec3(0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
		camera.Projection = Math::OrthographicProjection(-2.0f, 2.0f, -2.0f, 2.0f, 0.1f, 10.0f);
		camera.NearClip = 0.1f;
		camera.FarClip = 10.0f;
		return camera;
	}

	void PlainSettings(SceneRendererSettings& settings)
	{
		settings.BloomEnabled = false;
		settings.SSAOEnabled = false;
		settings.FXAAEnabled = false;
		settings.ShadowsEnabled = false;
		settings.Vignette = 0.0f;
	}

	struct SpriteDraw
	{
		SpriteRendererComponent Sprite;
		glm::vec3 Position { 0.0f };
		Ref<Texture2D> Image;
		uint32_t EntityID = 1;
	};

	Image Draw(SceneRenderer& renderer, const std::vector<SpriteDraw>& draws, const std::function<void(SceneRenderer&)>& extras = {})
	{
		PlainSettings(renderer.GetSettings());
		for (int frame = 0; frame < 2; frame++)
		{
			renderer.BeginScene(FlatCamera());
			if (extras)
				extras(renderer);
			for (const SpriteDraw& draw : draws)
			{
				std::vector<SpriteVertex> vertices;
				const glm::vec2 size = draw.Image ? glm::vec2(draw.Image->GetWidth(), draw.Image->GetHeight()) : glm::vec2(0.0f);
				SpriteSystem::BuildVertices(draw.Sprite, size, glm::translate(glm::mat4(1.0f), draw.Position), draw.EntityID, vertices);
				renderer.SubmitSprites(vertices.data(), vertices.size(), draw.Image, draw.Sprite.Filter, draw.Sprite.SortingLayer, draw.Sprite.OrderInLayer);
			}
			renderer.EndScene();
		}
		return Renderer::ReadbackTexture(renderer.GetFinalImage());
	}

	bool Within(const glm::u8vec4& pixel, const glm::u8vec4& expected, int tolerance)
	{
		for (int i = 0; i < 4; i++)
		{
			if (std::abs(int(pixel[i]) - int(expected[i])) > tolerance)
				return false;
		}
		return true;
	}

	SpriteDraw Square(const glm::vec4& color, int layer = 0, int order = 0, uint32_t id = 1, glm::vec3 position = glm::vec3(0.0f))
	{
		SpriteDraw draw;
		draw.Sprite.Color = color;
		draw.Sprite.SortingLayer = layer;
		draw.Sprite.OrderInLayer = order;
		draw.EntityID = id;
		draw.Position = position;
		return draw;
	}

}

TEST_CASE("[gpu] Sprites show their image's own colors, sorted by layer, order and depth, and can be picked")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();

	SceneRenderer renderer;
	renderer.SetViewportSize(c_Size, c_Size);
	// Two pixels side by side, read as the bytes they are (as sprites load them).
	const uint8_t pixels[] = { 200, 100, 50, 255, 10, 220, 30, 255 };
	const Ref<Texture2D> image = Texture2D::CreateFromRGBA8(2, 1, pixels, TextureColorSpace::Linear, "SpriteTestImage");
	SpriteDraw pair;
	pair.Image = image;
	pair.Sprite.PixelsPerUnit = 1.0f;	// 2 x 1 units: 32 x 16 screen pixels in the middle
	pair.Sprite.Filter = TextureFilter::Nearest;
	pair.EntityID = 42;

	SUBCASE("exact colors, tinted and faded by Color, and blended between pixels when smooth")
	{
		Image drawn = Draw(renderer, { pair });
		CHECK(renderer.GetStatistics().Sprites == 1);
		CHECK(drawn.GetPixel(24, 32) == glm::u8vec4(200, 100, 50, 255));
		CHECK(drawn.GetPixel(40, 32) == glm::u8vec4(10, 220, 30, 255));
		CHECK(drawn.GetPixel(24, 20) != glm::u8vec4(200, 100, 50, 255));	// Above the sprite
		drawn.SavePNG(BellowsTests::GetTestOutputDirectory() / "Sprites_Colors.png");
		CHECK(renderer.ReadEntityID(24, 32) == 42u);
		CHECK(renderer.ReadEntityID(4, 4) == 0u);

		SpriteDraw tinted = pair;
		tinted.Sprite.Color = glm::vec4(0.5f, 1.0f, 1.0f, 1.0f);
		CHECK(Within(Draw(renderer, { tinted }).GetPixel(24, 32), glm::u8vec4(100, 100, 50, 255), 1));
		tinted.Sprite.Color = glm::vec4(1.0f, 1.0f, 1.0f, 0.5f);
		const glm::u8vec4 background = Draw(renderer, {}).GetPixel(24, 32);	// The sky behind it
		const glm::u8vec4 faded = Draw(renderer, { tinted }).GetPixel(24, 32);
		CHECK(Within(faded, glm::u8vec4((200 + background.r) / 2, (100 + background.g) / 2, (50 + background.b) / 2, faded.a), 1));

		SpriteDraw smooth = pair;
		smooth.Sprite.Filter = TextureFilter::Linear;
		const glm::u8vec4 middle = Draw(renderer, { smooth }).GetPixel(32, 32);
		CHECK(middle.r > 20);
		CHECK(middle.r < 190);
	}

	SUBCASE("a see-through pixel shows what's behind it and can't be picked")
	{
		const uint8_t holed[] = { 200, 100, 50, 255, 255, 255, 255, 0 };
		SpriteDraw draw = pair;
		draw.Image = Texture2D::CreateFromRGBA8(2, 1, holed, TextureColorSpace::Linear, "SpriteTestHole");
		const Image empty = Draw(renderer, {});
		const Image drawn = Draw(renderer, { draw });
		CHECK(drawn.GetPixel(40, 32) == empty.GetPixel(40, 32));
		CHECK(renderer.ReadEntityID(40, 32) == 0u);
		CHECK(renderer.ReadEntityID(24, 32) == 42u);
	}

	SUBCASE("higher layers, then higher orders, then nearer sprites, then later ones are on top")
	{
		const glm::vec4 red(1.0f, 0.0f, 0.0f, 1.0f), blue(0.0f, 0.0f, 1.0f, 1.0f);
		auto top = [&](const std::vector<SpriteDraw>& draws) { return Draw(renderer, draws).GetPixel(32, 32); };
		CHECK(top({ Square(red, 1), Square(blue, 0) }) == glm::u8vec4(255, 0, 0, 255));
		CHECK(top({ Square(blue, 0, 5), Square(red, 0, 9) }) == glm::u8vec4(255, 0, 0, 255));
		CHECK(top({ Square(red, 0, 0, 1, { 0.0f, 0.0f, 0.5f }), Square(blue, 0, 0, 2, { 0.0f, 0.0f, -1.0f }) }) == glm::u8vec4(255, 0, 0, 255));
		// A higher layer wins over a nearer sprite, in color and in picking.
		CHECK(top({ Square(red, 1, 0, 1, { 0.0f, 0.0f, -1.0f }), Square(blue, 0, 0, 2, { 0.0f, 0.0f, 0.5f }) }) == glm::u8vec4(255, 0, 0, 255));
		CHECK(renderer.ReadEntityID(32, 32) == 1u);
		CHECK(top({ Square(red), Square(blue) }) == glm::u8vec4(0, 0, 255, 255));
		CHECK(renderer.ReadEntityID(32, 32) == 1u);
		CHECK(renderer.GetStatistics().Sprites == 2);
	}

	SUBCASE("lines drawn after the sprites are hidden behind them, and show in front of them")
	{
		const glm::vec4 red(1.0f, 0.0f, 0.0f, 1.0f), green(0.0f, 1.0f, 0.0f, 1.0f);
		const Image behind = Draw(renderer, { Square(red) }, [&](SceneRenderer& r) { r.SubmitLine({ -2.0f, 0.0f, -1.0f }, { 2.0f, 0.0f, -1.0f }, green); });
		for (uint32_t y = 30; y <= 34; y++)
			CHECK(behind.GetPixel(32, y) == glm::u8vec4(255, 0, 0, 255));
		const Image front = Draw(renderer, { Square(red) }, [&](SceneRenderer& r) { r.SubmitLine({ -2.0f, 0.0f, 1.0f }, { 2.0f, 0.0f, 1.0f }, green); });
		bool lineShows = false;
		for (uint32_t y = 30; y <= 34; y++)
			lineShows = lineShows || front.GetPixel(32, y).g > 200;
		CHECK(lineShows);
	}

	SUBCASE("the 3D scene in front of a sprite hides it")
	{
		SpriteDraw wall = Square(glm::vec4(1.0f), 0, 0, 7);
		wall.Sprite.Size = glm::vec2(3.0f);
		wall.Sprite.DrawMode = SpriteDrawMode::Sliced;
		const glm::mat4 cube = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.0f, 1.0f));
		const Image drawn = Draw(renderer, { wall }, [&](SceneRenderer& r) { r.SubmitMesh(Renderer::GetPrimitiveMesh(PrimitiveMesh::Cube), cube, 9); });
		CHECK(drawn.GetPixel(10, 32) == glm::u8vec4(255, 255, 255, 255));
		CHECK(drawn.GetPixel(32, 32) != glm::u8vec4(255, 255, 255, 255));
		CHECK(renderer.ReadEntityID(32, 32) == 9u);
		CHECK(renderer.ReadEntityID(10, 32) == 7u);
	}

	CHECK(RenderDevice::GetValidationErrorCount() == 0);
}

TEST_CASE("[gpu] A pixel-perfect 2D camera draws each sprite pixel as the same whole block of screen pixels")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();

	// A 4 x 4 checker image in the assets.
	const std::filesystem::path assets = BellowsTests::GetTestOutputDirectory() / "SpriteAssets";
	std::filesystem::create_directories(assets);
	Image checker;
	checker.Width = 4;
	checker.Height = 4;
	for (uint32_t y = 0; y < 4; y++)
	{
		for (uint32_t x = 0; x < 4; x++)
		{
			const bool light = (x + y) % 2 == 0;
			const uint8_t pixel[] = { static_cast<uint8_t>(light ? 200 : 10), static_cast<uint8_t>(light ? 100 : 220), static_cast<uint8_t>(light ? 50 : 30), 255 };
			checker.Pixels.insert(checker.Pixels.end(), pixel, pixel + 4);
		}
	}
	REQUIRE(checker.SavePNG(assets / "Checker.png"));
	AssetManager::SetAssetDirectory(assets);

	constexpr uint32_t width = 160, height = 120;
	Ref<Scene> scene = CreateRef<Scene>("Pixel perfect");
	PlainSettings(scene->GetSettings().Rendering);
	scene->OnViewportResize(width, height);
	Entity tile = scene->CreateEntity("Checker");
	SpriteRendererComponent& sprite = tile.AddComponent<SpriteRendererComponent>();
	sprite.TexturePath = "Checker.png";
	sprite.PixelsPerUnit = 16.0f;
	sprite.Filter = TextureFilter::Nearest;
	Entity camera = scene->CreateEntity("Camera");
	camera.GetTransform().Translation = glm::vec3(0.013f, 0.007f, 0.0f);	// Off the pixel grid
	camera.AddComponent<CameraComponent>().OrthographicSize = 2.0f;
	Camera2DComponent& camera2D = camera.AddComponent<Camera2DComponent>();
	camera2D.PixelPerfect = true;
	camera2D.PixelsPerUnit = 16.0f;

	SceneRenderer renderer;
	renderer.SetViewportSize(width, height);
	RenderCamera view;
	REQUIRE(scene->GetPrimaryCamera(static_cast<float>(width) / height, view));
	for (int frame = 0; frame < 2; frame++)
		scene->OnRender(renderer, view);
	const Image drawn = Renderer::ReadbackTexture(renderer.GetFinalImage());
	drawn.SavePNG(BellowsTests::GetTestOutputDirectory() / "Sprites_PixelPerfect.png");

	// 120 / (2 * 16) = 3.75: each image pixel is 3 x 3 screen pixels, so the image is 12 x 12. Find
	// it along the middle row and column, and check every run of one color is 3 long.
	const glm::u8vec4 light(200, 100, 50, 255), dark(10, 220, 30, 255);
	auto runs = [&](bool horizontal)
	{
		std::vector<int> lengths;
		glm::u8vec4 previous(0);
		for (uint32_t i = 0; i < (horizontal ? width : height); i++)
		{
			const glm::u8vec4 pixel = horizontal ? drawn.GetPixel(i, height / 2) : drawn.GetPixel(width / 2, i);
			const bool inside = pixel == light || pixel == dark;
			if (inside && !lengths.empty() && pixel == previous)
				lengths.back()++;
			else if (inside)
				lengths.push_back(1);
			previous = pixel;
		}
		return lengths;
	};
	for (bool horizontal : { true, false })
	{
		const std::vector<int> lengths = runs(horizontal);
		CHECK(lengths == std::vector<int>(4, 3));
	}
	CHECK(renderer.ReadEntityID(width / 2, height / 2) == tile.GetRenderID());

	scene.reset();
	AssetManager::SetAssetDirectory({});
	CHECK(RenderDevice::GetValidationErrorCount() == 0);
}

TEST_CASE("[gpu] The 2D view's grid lies on the X-Y plane, behind sprites, with its axes in red and green")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();

	SceneRenderer renderer;
	renderer.SetViewportSize(c_Size, c_Size);
	PlainSettings(renderer.GetSettings());
	renderer.GetSettings().ShowGrid = true;
	renderer.GetSettings().GridOnXY = true;
	// An orthographic view 4 units across, from far in front, as the editor's 2D view has it.
	RenderCamera camera;
	camera.Position = glm::vec3(0.0f, 0.0f, 500.0f);
	camera.View = glm::lookAt(camera.Position, glm::vec3(0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
	camera.Projection = Math::OrthographicProjection(-2.0f, 2.0f, -2.0f, 2.0f, 0.01f, 1000.0f);
	camera.NearClip = 0.01f;
	camera.FarClip = 1000.0f;
	auto draw = [&](bool withSprite)
	{
		for (int frame = 0; frame < 2; frame++)
		{
			renderer.BeginScene(camera);
			if (withSprite)
			{
				SpriteRendererComponent sprite;
				sprite.Color = glm::vec4(1.0f, 1.0f, 1.0f, 1.0f);
				std::vector<SpriteVertex> vertices;
				SpriteSystem::BuildVertices(sprite, glm::vec2(0.0f), glm::translate(glm::mat4(1.0f), glm::vec3(1.0f, 1.0f, 0.0f)), 1, vertices);
				renderer.SubmitSprites(vertices.data(), vertices.size(), nullptr, TextureFilter::Linear, 0, 0);
			}
			renderer.EndScene();
		}
		return Renderer::ReadbackTexture(renderer.GetFinalImage());
	};

	const Image grid = draw(false);
	grid.SavePNG(BellowsTests::GetTestOutputDirectory() / "Grid_2D.png");
	// The X axis (y = 0) runs across the middle in red, the Y axis (x = 0) down it in green.
	bool red = false, green = false;
	for (uint32_t i = 30; i <= 33; i++)
	{
		const glm::u8vec4 onX = grid.GetPixel(10, i), onY = grid.GetPixel(i, 10);
		red = red || (onX.r > onX.g + 40 && onX.r > onX.b + 40);
		green = green || (onY.g > onY.r + 30 && onY.g > onY.b + 30);
	}
	CHECK(red);
	CHECK(green);
	// The sprite at (1, 1) (rows and columns 8 to 24 from the top right) covers the grid: white, with no line through it.
	const Image covered = draw(true);
	for (uint32_t y = 10; y <= 22; y += 4)
		CHECK(covered.GetPixel(48, y) == glm::u8vec4(255, 255, 255, 255));

	// The heavier lines come every GridMajorEvery cells: on a quarter-unit grid with one every 4 cells
	// (a whole unit), the line at x = 1 (columns 47 and 48) is a heavy one; with one every 10 it's a light
	// one. Averaged down the image (the dither varies pixel by pixel), against the columns beside it, with
	// the sky darkened (the grid is drawn after exposure) so the lines show as they do in the editor.
	renderer.GetSettings().GridCellSize = 0.25f;
	renderer.GetSettings().Exposure = 0.1f;
	auto lineContrast = [&](int majorEvery)
	{
		renderer.GetSettings().GridMajorEvery = majorEvery;
		const Image image = draw(false);
		const auto column = [&](uint32_t x)
		{
			double total = 0.0;
			for (uint32_t y = 0; y < c_Size; y++)
			{
				const glm::u8vec4 pixel = image.GetPixel(x, y);
				total += pixel.r + pixel.g + pixel.b;
			}
			return total / c_Size;
		};
		const double line = (column(47) + column(48)) * 0.5, beside = (column(45) + column(46) + column(49) + column(50)) * 0.25;
		return line - beside;
	};
	const double heavy = lineContrast(4), light = lineContrast(10);
	CHECK(heavy > light + 30.0);
	renderer.GetSettings().GridCellSize = 1.0f;
	renderer.GetSettings().GridMajorEvery = 10;
	renderer.GetSettings().Exposure = 1.0f;

	// Drawn through a scene, as the editor does: the scene's own settings keep the editor's 2D grid.
	// (A frame without the grid first, so a red line below can only come from the scene's frames.)
	renderer.GetSettings().ShowGrid = false;
	draw(false);
	Scene scene("Grid scene");
	PlainSettings(scene.GetSettings().Rendering);
	for (int frame = 0; frame < 2; frame++)
	{
		renderer.GetSettings().ShowGrid = true;
		renderer.GetSettings().GridOnXY = true;
		scene.OnRender(renderer, camera);
	}
	CHECK(renderer.GetSettings().GridOnXY);
	const Image throughScene = Renderer::ReadbackTexture(renderer.GetFinalImage());
	bool sceneRed = false;
	for (uint32_t i = 30; i <= 33; i++)
	{
		const glm::u8vec4 onX = throughScene.GetPixel(10, i);
		sceneRed = sceneRed || (onX.r > onX.g + 40 && onX.r > onX.b + 40);
	}
	CHECK(sceneRed);
	CHECK(RenderDevice::GetValidationErrorCount() == 0);
}
