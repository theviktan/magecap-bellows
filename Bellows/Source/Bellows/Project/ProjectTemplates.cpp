#include "bwpch.h"
#include "Bellows/Project/ProjectTemplates.h"

#include "Bellows/Core/FileSystem.h"
#include "Bellows/Project/StarterArt.h"
#include "Bellows/Scene/Entity.h"
#include "Bellows/Scene/SceneSerializer.h"
#include "Bellows/Scene/TileMapSystem.h"

#include <glm/glm.hpp>

#include <string>
#include <vector>

namespace Bellows::ProjectTemplates {

	namespace {

		// A new project starts with a lit, framed scene so the first thing users see looks right.
		bool Write3DStarter(const std::filesystem::path& path)
		{
			Scene scene(path.stem().string());

			Entity camera = scene.CreateEntity("Main Camera");
			camera.AddComponent<CameraComponent>();
			camera.GetTransform().Translation = { 0.0f, 2.5f, 7.0f };
			camera.GetTransform().SetRotationEuler(glm::radians(glm::vec3(-15.0f, 0.0f, 0.0f)));

			Entity sun = scene.CreateEntity("Sun");
			sun.AddComponent<DirectionalLightComponent>();
			sun.GetTransform().SetRotationEuler(glm::radians(glm::vec3(-50.0f, 70.0f, 0.0f)));

			Entity sky = scene.CreateEntity("Sky");
			sky.AddComponent<SkyLightComponent>();

			Entity ground = scene.CreateEntity("Ground");
			ground.AddComponent<MeshRendererComponent>().MeshPath = "Builtin/Plane";
			ground.GetTransform().Scale = { 20.0f, 1.0f, 20.0f };
			ground.AddComponent<RigidBodyComponent>().Type = RigidBodyType::Static;
			// A meter thick with its top at 0, where the plane is: a thin box lets fast objects fall through,
			// and a ray cast from just under a player's feet would miss it.
			BoxColliderComponent& groundCollider = ground.AddComponent<BoxColliderComponent>();
			groundCollider.HalfExtents = { 0.5f, 0.5f, 0.5f };
			groundCollider.Offset = { 0.0f, -0.5f, 0.0f };

			Entity cube = scene.CreateEntity("Cube");
			cube.AddComponent<MeshRendererComponent>().MeshPath = "Builtin/Cube";
			cube.GetTransform().Translation = { 0.0f, 0.5f, 0.0f };

			return SceneSerializer::Serialize(scene, path);
		}


		// A new 2D project starts with a 2D camera, a ground strip and a pixel-art player above it, drawn
		// sharp (Nearest, pixel perfect at 16 pixels per unit), that falls onto the ground when it plays.
		bool Write2DStarter(const std::filesystem::path& path, const std::filesystem::path& assets)
		{
			Scene scene(path.stem().string());

			Entity camera = scene.CreateEntity("Main Camera");
			camera.AddComponent<CameraComponent>().OrthographicSize = 10.0f;
			Camera2DComponent& camera2D = camera.AddComponent<Camera2DComponent>();
			camera2D.PixelPerfect = true;
			camera2D.PixelsPerUnit = 16.0f;

			// The ground is a TileMap from the starter tileset, its top at y = -2: grass on dirt, a stone
			// ledge, a plank to jump up through and stand on, and a few plants (the flowers sway) and a rock
			// that don't collide.
			const char* tilesTexture = "Textures/Tiles.png";
			const char* tileSetPath = "Tiles/Starter.btileset";
			const TileSet tiles = StarterArt::MakeTileSet(tilesTexture);
			const bool haveTiles = StarterArt::MakeTiles().SavePNG(assets / tilesTexture)
				&& FileSystem::WriteTextFile(assets / tileSetPath, tiles.ToJson().dump(1, '\t'));
			if (!haveTiles)
				BW_CORE_WARN("Could not write the 2D starter's tileset; its ground has no tiles to show");
			Entity ground = scene.CreateEntity("Ground");
			ground.GetTransform().Translation = { -10.0f, -4.0f, 0.0f };
			TileMapComponent& groundTiles = ground.AddComponent<TileMapComponent>();
			groundTiles.TileSetPath = tileSetPath;
			// A strip of the Ground terrain two cells deep (its ends round off), a stone ledge on it, a plank
			// above, and plants and a rock on the grass.
			std::vector<glm::ivec2> strip;
			for (int y = 0; y <= 1; y++)
			{
				for (int x = 0; x <= 19; x++)
					strip.emplace_back(x, y);
			}
			TileMapSystem::PaintTerrain(groundTiles.Cells, tiles, strip, 0);
			TileMapSystem::Fill(groundTiles.Cells, { 15, 2 }, { 19, 3 }, StarterArt::StoneTile);
			TileMapSystem::Fill(groundTiles.Cells, { 12, 6 }, { 14, 6 }, StarterArt::PlankTile);
			groundTiles.Cells.Set({ 3, 2 }, StarterArt::FlowerTile);
			groundTiles.Cells.Set({ 6, 2 }, StarterArt::TuftTile);
			groundTiles.Cells.Set({ 7, 2 }, StarterArt::FlowerTile);
			groundTiles.Cells.Set({ 12, 2 }, StarterArt::RockTile);
			groundTiles.Cells.Set({ 16, 4 }, StarterArt::TuftTile);

			// The player is an animated sprite: its Idle clip plays; without the animator it shows cell 0.
			const char* playerTexture = "Textures/Player.png";
			const char* playerFrames = "Sprites/Player.bspriteframes";
			const bool havePlayerImage = StarterArt::MakePlayerSheet().SavePNG(assets / playerTexture);
			if (!havePlayerImage)
				BW_CORE_WARN("Could not write the 2D starter's player image; the player is a plain square");
			const bool havePlayerFrames = havePlayerImage
				&& FileSystem::WriteTextFile(assets / playerFrames, StarterArt::MakePlayerFrames(playerTexture, false).ToJson().dump(1, '\t'));
			if (havePlayerImage && !havePlayerFrames)
				BW_CORE_WARN("Could not write the 2D starter's player animation; the player stands still");
			Entity player = scene.CreateEntity("Player");
			player.GetTransform().Translation = { 0.0f, 0.0f, 0.0f };
			SpriteRendererComponent& playerSprite = player.AddComponent<SpriteRendererComponent>();
			if (havePlayerImage)
			{
				playerSprite.TexturePath = playerTexture;
				playerSprite.Region = { 0.0f, 0.0f, 16.0f, 16.0f };
			}
			playerSprite.PixelsPerUnit = 16.0f;
			playerSprite.Pivot = { 0.5f, 0.0f };	// Its feet on the ground
			playerSprite.Filter = TextureFilter::Nearest;
			playerSprite.OrderInLayer = 1;
			if (havePlayerFrames)
				player.AddComponent<SpriteAnimatorComponent>().FramesPath = playerFrames;
			player.AddComponent<RigidBody2DComponent>().FixedRotation = true;
			// Around the blob's pixels: columns 1 to 14 and rows 3 to 14 of 16 (from the top), so its outline
			// rests on the ground.
			BoxCollider2DComponent& playerCollider = player.AddComponent<BoxCollider2DComponent>();
			playerCollider.HalfExtents = { 7.0f / 16.0f, 6.0f / 16.0f };
			playerCollider.Offset = { 0.0f, 7.0f / 16.0f };

			return SceneSerializer::Serialize(scene, path);
		}


	}

	namespace Parts {

		bool WriteText(const std::filesystem::path& assets, const std::string& path, std::string_view text)
		{
			if (FileSystem::WriteTextFile(assets / path, std::string(text)))
				return true;
			BW_CORE_WARN("Could not write the new project's '{}'", path);
			return false;
		}

		bool WriteImage(const std::filesystem::path& assets, const std::string& path, const Image& image)
		{
			if (image.SavePNG(assets / path))
				return true;
			BW_CORE_WARN("Could not write the new project's '{}'", path);
			return false;
		}

		SpriteRendererComponent& AddSprite(Entity entity, const std::string& texture, glm::vec4 region, glm::vec2 pivot, int order)
		{
			SpriteRendererComponent& sprite = entity.AddComponent<SpriteRendererComponent>();
			sprite.TexturePath = texture;
			sprite.Region = region;
			sprite.Pivot = pivot;
			sprite.PixelsPerUnit = 16.0f;
			sprite.Filter = TextureFilter::Nearest;
			sprite.OrderInLayer = order;
			return sprite;
		}

		RigidBody2DComponent& AddBody(Entity entity, RigidBodyType type, bool trigger)
		{
			RigidBody2DComponent& body = entity.AddComponent<RigidBody2DComponent>();
			body.Type = type;
			body.IsTrigger = trigger;
			return body;
		}

		Entity AddRect(Scene& scene, Entity canvas, const std::string& name, glm::vec2 anchor, glm::vec2 pivot, glm::vec2 size,
			glm::vec2 offset)
		{
			Entity entity = scene.CreateChildEntity(canvas, name);
			UIRectComponent& rect = entity.AddComponent<UIRectComponent>();
			rect.AnchorMin = anchor;
			rect.AnchorMax = anchor;
			rect.Pivot = pivot;
			rect.OffsetMin = offset - pivot * size;
			rect.OffsetMax = rect.OffsetMin + size;
			rect.Interactable = false;
			return entity;
		}

		Entity AddLabel(Scene& scene, Entity canvas, const std::string& name, const std::string& text, float size,
			glm::vec2 anchor, glm::vec2 pivot, glm::vec2 boxSize, glm::vec2 offset, TextAlignment alignment)
		{
			Entity label = AddRect(scene, canvas, name, anchor, pivot, boxSize, offset);
			TextComponent& textComponent = label.AddComponent<TextComponent>();
			textComponent.Text = text;
			textComponent.Size = size;
			textComponent.Alignment = alignment;
			textComponent.OutlineWidth = 0.08f;
			textComponent.OutlineColor = { 0.08f, 0.06f, 0.12f, 1.0f };
			return label;
		}

	}

	bool WriteStartScene(ProjectTemplate kind, ProjectDimension dimension, const std::filesystem::path& startScene,
		const std::filesystem::path& assets)
	{
		switch (kind)
		{
			case ProjectTemplate::Starter:
				return dimension == ProjectDimension::TwoD ? Write2DStarter(startScene, assets) : Write3DStarter(startScene);
			case ProjectTemplate::Empty:
			{
				Scene scene(startScene.stem().string());
				return SceneSerializer::Serialize(scene, startScene);
			}
			case ProjectTemplate::Platformer:
				return WritePlatformer(startScene, assets);
			case ProjectTemplate::TopDown:
				return WriteTopDown(startScene, assets);
			case ProjectTemplate::Puzzle:
				return WritePuzzle(startScene, assets);
		}
		return false;
	}

}
