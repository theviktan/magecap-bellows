#include "bwpch.h"
#include "Bellows/Project/Project.h"

#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Audio/AudioEngine.h"
#include "Bellows/Core/FileSystem.h"
#include "Bellows/Core/InputMap.h"
#include "Bellows/Project/ProjectExporter.h"
#include "Bellows/Renderer/Image.h"
#include "Bellows/Scene/Entity.h"
#include "Bellows/Scene/SceneSerializer.h"
#include "Bellows/Scene/TileMapSystem.h"
#include "Bellows/Scene/TileSet.h"
#include "Bellows/Serialization/JsonUtils.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <array>
#include <string>
#include <utility>
#include <vector>

namespace Bellows {

	Ref<Project> Project::s_ActiveProject;

	namespace {

		// A new project starts with a lit, framed scene so the first thing users see looks right.
		void WriteDefaultScene(const std::filesystem::path& path)
		{
			Scene scene("Main");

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

			SceneSerializer::Serialize(scene, path);
		}

		// The 2D starter's player: an original 16 x 16 pixel-art blob (one character per pixel, '.' clear).
		constexpr const char* c_PlayerPixels[16] = {
			"................",
			"................",
			"................",
			"......oooo......",
			"....oohhbboo....",
			"...ohhbbbbbbo...",
			"..ohbbbbbbbbbo..",
			"..obbwkbbwkbbo..",
			".obbbwkbbwkbbbo.",
			".obbbbbbbbbbbbo.",
			".obbbbbsssbbbbo.",
			".osbbbbbbbbbbso.",
			".ossbbbbbbbbsso.",
			"..ossssssssssoo.",
			"...ooooooooooo..",
			"................",
		};

		// The player's idle sheet: four 16 x 16 cells side by side: 0 at rest, 1 squashed (its top a pixel
		// lower), 2 stretched (a pixel higher), 3 blinking. Squash and stretch take a row out of, or add one
		// to, its plain middle (row 9), so its feet never move.
		constexpr int c_PlayerFrames = 4;
		constexpr int c_PlayerPlainRow = 9;

		std::array<std::string, 16> PlayerFrame(int frame)
		{
			std::array<std::string, 16> rows;
			for (size_t row = 0; row < rows.size(); row++)
				rows[row] = c_PlayerPixels[row];
			if (frame == 1)
			{
				rows[c_PlayerPlainRow].clear();
				std::rotate(rows.begin(), rows.begin() + c_PlayerPlainRow, rows.begin() + c_PlayerPlainRow + 1);
				rows[0] = std::string(16, '.');
			}
			else if (frame == 2)
			{
				std::rotate(rows.begin(), rows.begin() + 1, rows.begin() + c_PlayerPlainRow + 1);
				rows[c_PlayerPlainRow] = rows[c_PlayerPlainRow - 1];
			}
			else if (frame == 3)
			{
				// Eyes shut: the whites go, and a dark line is left where the pupils were.
				for (int row : { 7, 8 })
				{
					for (char& pixel : rows[row])
						pixel = pixel == 'w' ? (row == 8 ? 'k' : 'b') : pixel == 'k' && row == 7 ? 'b' : pixel;
				}
			}
			return rows;
		}

		Image MakePlayerSheet()
		{
			Image image;
			image.Width = 16 * c_PlayerFrames;
			image.Height = 16;
			image.Pixels.resize(static_cast<size_t>(image.Width) * image.Height * 4, 0);
			for (int frame = 0; frame < c_PlayerFrames; frame++)
			{
				const std::array<std::string, 16> rows = PlayerFrame(frame);
				for (int y = 0; y < 16; y++)
				{
					for (int x = 0; x < 16; x++)
					{
						glm::u8vec4 color(0);
						switch (rows[y][x])
						{
							case 'o': color = { 52, 30, 26, 255 }; break;	// Outline
							case 'b': color = { 240, 140, 52, 255 }; break;	// Body
							case 'h': color = { 255, 204, 128, 255 }; break;	// Highlight
							case 's': color = { 186, 92, 36, 255 }; break;	// Shade and mouth
							case 'w': color = { 255, 250, 240, 255 }; break;	// Eye
							case 'k': color = { 28, 20, 24, 255 }; break;	// Pupil
							default: break;
						}
						const size_t index = (static_cast<size_t>(y) * image.Width + static_cast<size_t>(frame * 16 + x)) * 4;
						image.Pixels[index + 0] = color.r;
						image.Pixels[index + 1] = color.g;
						image.Pixels[index + 2] = color.b;
						image.Pixels[index + 3] = color.a;
					}
				}
			}
			return image;
		}

		// The player's Idle clip: it rests, breathes (squash, rest, stretch), rests, and blinks; 1.5 s at 8 fps.
		SpriteFrames MakePlayerFrames(const char* sheet)
		{
			SpriteClip idle;
			idle.Name = "Idle";
			idle.Texture = sheet;
			idle.Grid.CellSize = { 16, 16 };
			idle.Fps = 8.0f;
			for (const auto& [cell, duration] : { std::pair(0, 4.0f), std::pair(1, 1.0f), std::pair(0, 1.0f), std::pair(2, 1.0f),
				std::pair(0, 4.0f), std::pair(3, 1.0f) })
				idle.Frames.push_back({ "", cell, duration });
			SpriteFrames frames;
			frames.AddClip(std::move(idle));
			return frames;
		}

		// The 2D starter's tileset: original 16 x 16 pixel-art tiles, four across and seven down. The top
		// row is solid: 0 grass on dirt, 1 dirt, 2 stone, 3 bricks; 4, a wooden plank, is a one-way
		// platform; then decoration: 5 a flower, 6 a grass tuft, 7 a rock. 8 to 23 are the Ground terrain, solid: dirt
		// with grass on top where nothing joins above, a darker rim on the other open sides and rounded
		// outer corners; tile 8 + the sides it joins (N 1, E 2, S 4, W 8). 24 and 25 are the flower
		// leaning right and left, the frames of its sway.
		constexpr int c_StarterSolidTiles = 4;
		enum StarterTile : int { GrassTile = 0, DirtTile, StoneTile, BrickTile, PlankTile, FlowerTile, TuftTile, RockTile,
			GroundTerrainTiles = 8, FlowerRightTile = 24, FlowerLeftTile = 25 };
		constexpr int c_StarterTileRows = 7;

		Image MakeStarterTiles()
		{
			Image image;
			image.Width = 64;
			image.Height = 16 * c_StarterTileRows;
			image.Pixels.resize(static_cast<size_t>(image.Width) * image.Height * 4, 0);
			// A little fixed noise per pixel (0 to 3), so flat colors look painted rather than filled.
			auto grain = [](int x, int y) { return static_cast<int>(((static_cast<uint32_t>(x) * 73856093u) ^ (static_cast<uint32_t>(y) * 19349663u)) >> 7) & 3; };
			auto shade = [](glm::ivec3 color, int amount) { return glm::u8vec4(glm::clamp(color + amount, glm::ivec3(0), glm::ivec3(255)), 255); };
			const glm::ivec3 dirt(124, 84, 52), grass(86, 172, 70), stone(124, 128, 136), brick(168, 82, 62), wood(170, 118, 66);

			const int width = static_cast<int>(image.Width), height = static_cast<int>(image.Height);
			for (int y = 0; y < height; y++)
			{
				for (int x = 0; x < width; x++)
				{
					const int tile = x / 16 + (y / 16) * 4;
					const int lx = x % 16, ly = y % 16, n = grain(x, y);
					glm::u8vec4 color(0);
					switch (tile)
					{
						case GrassTile:
						{
							// Grass a few pixels deep with blades hanging into the dirt, and a darker edge under it.
							const int depth = 3 + ((lx * 7) % 5 == 0 ? 2 : (lx % 3 == 0 ? 1 : 0));
							if (ly < depth)
								color = shade(grass, (ly == 0 ? 24 : 0) + n * 6);
							else if (ly == depth)
								color = shade(dirt, -34);
							else
								color = shade(dirt, n * 7 - 6);
							break;
						}
						case DirtTile:
							color = shade(dirt, n * 7 - 6 + ((lx * 5 + ly * 3) % 11 == 0 ? -30 : 0));
							break;
						case StoneTile:
						{
							// Blocks of 8 x 8 pixels, every other row shifted by half a block, with dark gaps and
							// each block lit from the top-left. 16 is a whole number of blocks, so tiles join seamlessly.
							const int row = ly / 8, offset = (row % 2) * 4;
							const bool gap = ly % 8 == 7 || (lx + offset) % 8 == 7;
							const bool lit = ly % 8 == 0 || (lx + offset) % 8 == 0;
							color = gap ? shade(stone, -58) : shade(stone, (lit ? 18 : 0) + n * 5);
							break;
						}
						case BrickTile:
						{
							const int row = ly / 4, offset = (row % 2) * 4;
							const bool mortar = ly % 4 == 3 || (lx + offset) % 8 == 7;
							color = mortar ? glm::u8vec4(206, 196, 180, 255) : shade(brick, (ly % 4 == 0 ? 16 : 0) + n * 6 - 6);
							break;
						}
						case PlankTile:
						{
							// Two boards with dark seams and nails at their ends.
							const bool seam = ly == 7 || ly == 15 || ly == 0;
							const bool nail = (lx == 2 || lx == 13) && (ly == 3 || ly == 11);
							color = seam ? shade(wood, -64) : nail ? glm::u8vec4(60, 52, 48, 255) : shade(wood, (ly % 8 == 1 ? 20 : 0) + n * 5 - (lx % 7 == 0 ? 14 : 0));
							break;
						}
						case FlowerTile:
						case FlowerRightTile:
						case FlowerLeftTile:
						{
							// Its head leans a pixel to one side in the sway's frames, the stem bending above the leaf.
							const int lean = tile == FlowerRightTile ? 1 : tile == FlowerLeftTile ? -1 : 0;
							const int dx = lx - 8 - lean, dy = ly - 6;
							const int stemX = ly >= 12 ? 8 : 8 + lean;
							if (dx * dx + dy * dy <= 2)
								color = { 252, 216, 68, 255 };
							else if (dx * dx + dy * dy <= 9)
								color = { 232, 92, 146, 255 };
							else if ((lx == stemX && ly >= 9) || (ly == 12 && (lx == 9 || lx == 10)))
								color = { 62, 146, 60, 255 };
							break;
						}
						case TuftTile:
						{
							// Blades leaning out from the bottom middle.
							for (int blade = -3; blade <= 3; blade++)
							{
								const int bladeHeight = 8 - std::abs(blade);
								const int bladeX = 8 + blade * 2 + (blade * (15 - ly)) / 6;
								if (lx == bladeX && ly >= 16 - bladeHeight * 2 + 2)
									color = shade(grass, (blade % 2 == 0 ? 14 : -10));
							}
							break;
						}
						case RockTile:
						{
							const float dx = (static_cast<float>(lx) - 7.5f) / 6.5f, dy = (static_cast<float>(ly) - 12.0f) / 4.5f;
							if (dx * dx + dy * dy <= 1.0f && ly <= 15)
								color = shade(stone, (dy < -0.3f && dx < 0.2f) ? 26 : (dy > 0.5f ? -30 : n * 5));
							break;
						}
						default:
						{
							if (tile < GroundTerrainTiles || tile >= GroundTerrainTiles + 16)
								break;
							// Ground: the sides it doesn't join are open.
							const int joins = tile - GroundTerrainTiles;
							const bool openN = !(joins & 1), openE = !(joins & 2), openS = !(joins & 4), openW = !(joins & 8);
							const bool corner = (openN && openW && lx == 0 && ly == 0) || (openN && openE && lx == 15 && ly == 0)
								|| (openS && openW && lx == 0 && ly == 15) || (openS && openE && lx == 15 && ly == 15);
							if (corner)
								break;
							const int depth = 3 + ((lx * 7) % 5 == 0 ? 2 : (lx % 3 == 0 ? 1 : 0));
							const bool rim = (openW && lx == 0) || (openE && lx == 15) || (openS && ly == 15);
							const bool nearRim = (openW && lx == 1) || (openE && lx == 14) || (openS && ly == 14);
							const int edge = rim ? -40 : nearRim ? -16 : 0;
							if (openN && ly < depth)
								color = shade(grass, (ly == 0 ? 24 : 0) + n * 6 + edge);
							else if (openN && ly == depth)
								color = shade(dirt, -34 + edge / 2);
							else
								color = shade(dirt, n * 7 - 6 + edge + ((lx * 5 + ly * 3) % 11 == 0 ? -30 : 0));
							break;
						}
					}
					const size_t index = (static_cast<size_t>(y) * image.Width + static_cast<size_t>(x)) * 4;
					image.Pixels[index + 0] = color.r;
					image.Pixels[index + 1] = color.g;
					image.Pixels[index + 2] = color.b;
					image.Pixels[index + 3] = color.a;
				}
			}
			return image;
		}

		// A new 2D project starts with a 2D camera, a ground strip and a pixel-art player above it, drawn
		// sharp (Nearest, pixel perfect at 16 pixels per unit), that falls onto the ground when it plays.
		void WriteDefault2DScene(const std::filesystem::path& path, const std::filesystem::path& assets)
		{
			Scene scene("Main");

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
			TileSet tiles;
			tiles.SetTexturePath(tilesTexture);
			for (int tile = 0; tile < c_StarterSolidTiles; tile++)
				tiles.SetCollision(tile, TileCollision::Solid);
			tiles.SetCollision(PlankTile, TileCollision::Platform);
			// The Ground terrain: painting it picks the tile that fits each cell's neighbors.
			TileTerrain groundTerrain;
			groundTerrain.Name = "Ground";
			groundTerrain.Mode = TerrainMode::Sides;
			groundTerrain.Color = { 0.45f, 0.72f, 0.33f };
			tiles.AddTerrain(groundTerrain);
			for (int joins = 0; joins < 16; joins++)
			{
				const uint8_t bits = static_cast<uint8_t>(((joins & 1) ? TerrainBits::N : 0) | ((joins & 2) ? TerrainBits::E : 0)
					| ((joins & 4) ? TerrainBits::S : 0) | ((joins & 8) ? TerrainBits::W : 0));
				tiles.SetTerrainBits(GroundTerrainTiles + joins, { 0, bits });
				tiles.SetCollision(GroundTerrainTiles + joins, TileCollision::Solid);
			}
			// The flowers sway.
			tiles.SetAnimation(FlowerTile, { { FlowerTile, FlowerRightTile, FlowerTile, FlowerLeftTile }, 3.0f });
			const bool haveTiles = MakeStarterTiles().SavePNG(assets / tilesTexture)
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
			TileMapSystem::Fill(groundTiles.Cells, { 15, 2 }, { 19, 3 }, StoneTile);
			TileMapSystem::Fill(groundTiles.Cells, { 12, 6 }, { 14, 6 }, PlankTile);
			groundTiles.Cells.Set({ 3, 2 }, FlowerTile);
			groundTiles.Cells.Set({ 6, 2 }, TuftTile);
			groundTiles.Cells.Set({ 7, 2 }, FlowerTile);
			groundTiles.Cells.Set({ 12, 2 }, RockTile);
			groundTiles.Cells.Set({ 16, 4 }, TuftTile);

			// The player is an animated sprite: its Idle clip plays; without the animator it shows cell 0.
			const char* playerTexture = "Textures/Player.png";
			const char* playerFrames = "Sprites/Player.bspriteframes";
			const bool havePlayerImage = MakePlayerSheet().SavePNG(assets / playerTexture);
			if (!havePlayerImage)
				BW_CORE_WARN("Could not write the 2D starter's player image; the player is a plain square");
			const bool havePlayerFrames = havePlayerImage
				&& FileSystem::WriteTextFile(assets / playerFrames, MakePlayerFrames(playerTexture).ToJson().dump(1, '\t'));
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

			SceneSerializer::Serialize(scene, path);
		}

	}

	const char* ProjectDimensionToString(ProjectDimension dimension)
	{
		return dimension == ProjectDimension::TwoD ? "2D" : "3D";
	}

	std::optional<ProjectDimension> ProjectDimensionFromString(std::string_view text)
	{
		if (text == "3D")
			return ProjectDimension::ThreeD;
		if (text == "2D")
			return ProjectDimension::TwoD;
		return std::nullopt;
	}

	void Project::SetActive(const Ref<Project>& project)
	{
		s_ActiveProject = project;
		AssetManager::SetAssetDirectory(project ? project->GetAssetDirectory() : std::filesystem::path());
	}

	std::filesystem::path Project::GetAssetDirectory() const
	{
		return m_ProjectDirectory / m_Config.AssetDirectory;
	}

	Ref<Project> Project::Create(const std::filesystem::path& directory, const std::string& name, ProjectDimension dimension)
	{
		if (name.empty())
		{
			BW_CORE_ERROR("A project needs a name");
			return nullptr;
		}

		Ref<Project> project = CreateRef<Project>();
		project->m_ProjectDirectory = std::filesystem::absolute(directory);
		project->m_Config.Name = name;
		project->m_Config.Dimension = dimension;
		// The file is named after the cleaned name: the name itself may hold anything ("../../Escape",
		// "Tëst?"), and a file named after it could land outside the folder or not be allowed at all.
		project->m_ProjectFileName = ProjectExporter::SanitizeName(name) + FileExtension;
		project->m_Config.InputActions = InputMap::GetDefaultActions();
		// New projects turn +Z-front models (Blender's and glTF's convention) to face forward; projects
		// made before 0.5.0 have no setting and keep -Z, so nothing already placed turns around.
		project->m_Config.ModelFrontFaces = ModelFront::PositiveZ;

		const std::filesystem::path assets = project->GetAssetDirectory();
		std::vector<const char*> folders = { "Scenes", "Scripts", "Models", "Materials", "Textures", "Environments", "Audio", "Prefabs" };
		if (dimension == ProjectDimension::TwoD)
		{
			folders.push_back("Tiles");
			folders.push_back("Sprites");
		}
		for (const char* folder : folders)
		{
			if (!FileSystem::CreateDirectories(assets / folder))
			{
				BW_CORE_ERROR("Could not create project folder '{}'", (assets / folder).string());
				return nullptr;
			}
		}

		const std::filesystem::path startScene = assets / project->m_Config.StartScene;
		if (!FileSystem::Exists(startScene))
		{
			if (dimension == ProjectDimension::TwoD)
				WriteDefault2DScene(startScene, assets);
			else
				WriteDefaultScene(startScene);
		}

		if (!project->Save())
			return nullptr;
		SetActive(project);
		return project;
	}

	Ref<Project> Project::Load(const std::filesystem::path& path)
	{
		std::filesystem::path projectFile = path;
		std::error_code error;
		if (std::filesystem::is_directory(path, error))
		{
			projectFile.clear();
			for (const auto& entry : std::filesystem::directory_iterator(path, error))
			{
				if (entry.path().extension() == FileExtension)
				{
					projectFile = entry.path();
					break;
				}
			}
			if (projectFile.empty())
			{
				BW_CORE_ERROR("No {} file in '{}'", FileExtension, path.string());
				return nullptr;
			}
		}

		const std::optional<std::string> text = FileSystem::ReadTextFile(projectFile);
		if (!text)
		{
			BW_CORE_ERROR("Project file '{}' could not be read", projectFile.string());
			return nullptr;
		}
		const Json json = ParseJson(*text);
		if (json.is_discarded() || !json.is_object())
		{
			BW_CORE_ERROR("Project file '{}' is not valid JSON", projectFile.string());
			return nullptr;
		}

		Ref<Project> project = CreateRef<Project>();
		project->m_ProjectDirectory = std::filesystem::absolute(projectFile).parent_path();
		project->m_ProjectFileName = projectFile.filename();
		ProjectConfig& config = project->m_Config;
		config.Name = projectFile.stem().string();
		JsonRead(json, "Name", config.Name);
		JsonRead(json, "StartScene", config.StartScene);
		if (auto it = json.find("Dimension"); it != json.end())
		{
			const std::string value = it->is_string() ? it->get<std::string>() : std::string();
			if (const std::optional<ProjectDimension> dimension = ProjectDimensionFromString(value))
				config.Dimension = *dimension;
			else
				BW_CORE_WARN("Project '{}': Dimension is {}; it must be \"2D\" or \"3D\"", config.Name, it->dump());
		}
		JsonRead(json, "AssetDirectory", config.AssetDirectory);
		if (auto it = json.find("Runtime"); it != json.end())
		{
			JsonRead(*it, "WindowWidth", config.WindowWidth);
			JsonRead(*it, "WindowHeight", config.WindowHeight);
			JsonRead(*it, "Fullscreen", config.Fullscreen);
			JsonRead(*it, "VSync", config.VSync);
		}
		if (auto it = json.find("Audio"); it != json.end())
		{
			for (const std::string& bus : AudioEngine::GetBusNames())
				JsonRead(*it, bus.c_str(), config.BusVolumes[bus]);
		}
		if (auto input = json.find("Input"); input != json.end())
		{
			if (auto actions = input->find("Actions"); actions != input->end() && actions->is_object())
			{
				for (const auto& [action, bindings] : actions->items())
				{
					std::vector<InputBinding>& list = config.InputActions[action];
					if (!bindings.is_array())
						continue;
					for (const Json& binding : bindings)
					{
						std::optional<InputBinding> parsed = binding.is_string() ? InputBinding::Parse(binding.get<std::string>()) : std::nullopt;
						if (parsed)
							list.push_back(*parsed);
						else
							BW_CORE_WARN("Project '{}': input action '{}' has an unknown binding {}", config.Name, action, binding.dump());
					}
				}
			}
		}
		if (auto it = json.find("Import"); it != json.end())
		{
			std::string front = ModelFrontToString(config.ModelFrontFaces);
			JsonRead(*it, "ModelFrontFaces", front);
			if (const std::optional<ModelFront> parsed = ModelFrontFromString(front))
				config.ModelFrontFaces = *parsed;
			else
				BW_CORE_WARN("Project '{}': ModelFrontFaces is \"{}\"; it must be \"-Z\" or \"+Z\"", config.Name, front);
		}
		// The game UI navigates with these, so every project has them.
		InputMap::AddMissingUIActions(config.InputActions);

		SetActive(project);
		BW_CORE_INFO("Opened project '{}' ({})", config.Name, project->m_ProjectDirectory.string());
		return project;
	}

	void Project::ApplyAudioSettings() const
	{
		for (const std::string& bus : AudioEngine::GetBusNames())
		{
			auto it = m_Config.BusVolumes.find(bus);
			AudioEngine::SetBusVolume(bus, it != m_Config.BusVolumes.end() ? it->second : 1.0f);
			AudioEngine::SetBusMuted(bus, false);
		}
	}

	void Project::ApplyInputSettings() const
	{
		InputMap::SetActions(m_Config.InputActions);
	}

	void Project::ApplyImportSettings() const
	{
		AssetManager::SetDefaultModelFront(m_Config.ModelFrontFaces);
	}

	bool Project::Save()
	{
		Json json;
		json["Name"] = m_Config.Name;
		json["Engine"] = "MageCap Bellows " BW_VERSION;
		json["Dimension"] = ProjectDimensionToString(m_Config.Dimension);
		json["StartScene"] = m_Config.StartScene;
		json["AssetDirectory"] = m_Config.AssetDirectory;
		Json& runtime = json["Runtime"];
		runtime["WindowWidth"] = m_Config.WindowWidth;
		runtime["WindowHeight"] = m_Config.WindowHeight;
		runtime["Fullscreen"] = m_Config.Fullscreen;
		runtime["VSync"] = m_Config.VSync;
		Json& audio = json["Audio"];
		for (const auto& [bus, volume] : m_Config.BusVolumes)
			audio[bus] = volume;
		json["Import"]["ModelFrontFaces"] = ModelFrontToString(m_Config.ModelFrontFaces);
		Json& actions = json["Input"]["Actions"];
		actions = Json::object();
		for (const auto& [action, bindings] : m_Config.InputActions)
		{
			Json& list = actions[action];
			list = Json::array();
			for (const InputBinding& binding : bindings)
				list.push_back(binding.ToString());
		}

		if (!FileSystem::WriteTextFile(GetProjectFilePath(), json.dump(1, '\t')))
		{
			BW_CORE_ERROR("Failed to save project '{}'", GetProjectFilePath().string());
			return false;
		}
		return true;
	}

}
