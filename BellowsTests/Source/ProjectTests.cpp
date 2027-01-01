#include <doctest/doctest.h>

#include "TestUtilities.h"

#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Asset/AssetPack.h"
#include "Bellows/Asset/ImportCache.h"
#include "Bellows/Asset/MeshImporter.h"
#include "Bellows/Asset/ModelCache.h"
#include "Bellows/Asset/TextureImport.h"
#include "Bellows/Audio/AudioEngine.h"
#include "Bellows/Core/FileSystem.h"
#include "Bellows/Core/InputMap.h"
#include "Bellows/Core/Platform.h"
#include "Bellows/Physics/PhysicsWorld.h"
#include "Bellows/Renderer/CustomShader.h"
#include "Bellows/Renderer/Image.h"
#include "Bellows/Project/Project.h"
#include "Bellows/Project/ProjectExporter.h"
#include "Bellows/Scene/Components.h"
#include "Bellows/Scene/Entity.h"
#include "Bellows/Scene/SceneSerializer.h"
#include "Bellows/Scene/SpriteFrames.h"
#include "Bellows/Scene/TileSet.h"
#include "Bellows/Scripting/ScriptEngine.h"
#include "ShaderCompiler.h"

#include <stb_image.h>

#include <algorithm>
#include <cstdlib>
#include <set>
#include <vector>

#if !defined(_WIN32)
	#include <sys/wait.h>
#endif

using namespace Bellows;

TEST_CASE("A 2D project starts with a 2D camera, tiled ground and an animated pixel-art player, and says it's 2D")
{
	const std::filesystem::path directory = BellowsTests::GetTestOutputDirectory() / "Projects" / "Flat";
	Ref<Project> project = Project::Create(directory, "Flat Game", ProjectDimension::TwoD);
	REQUIRE(project);
	CHECK(project->GetConfig().Dimension == ProjectDimension::TwoD);

	// The player's sheet: four 16 x 16 cells (rest, squashed, stretched, blinking), each with clear pixels
	// around an opaque body standing on the same bottom row.
	const std::filesystem::path playerPath = directory / "Assets" / "Textures" / "Player.png";
	REQUIRE(FileSystem::Exists(playerPath));
	int width = 0, height = 0, channels = 0;
	stbi_uc* pixels = stbi_load(playerPath.string().c_str(), &width, &height, &channels, 4);
	REQUIRE(pixels);
	CHECK(width == 64);
	CHECK(height == 16);
	const auto alpha = [&](int cell, int x, int y) { return pixels[(y * 64 + cell * 16 + x) * 4 + 3]; };
	const auto topRow = [&](int cell)
	{
		for (int y = 0; y < 16; y++)
		{
			for (int x = 0; x < 16; x++)
			{
				if (alpha(cell, x, y) != 0)
					return y;
			}
		}
		return -1;
	};
	for (int cell = 0; cell < 4; cell++)
	{
		CAPTURE(cell);
		CHECK(alpha(cell, 0, 0) == 0);			// Top-left corner: clear
		CHECK(alpha(cell, 8, 9) == 255);		// Middle of the body: opaque
		CHECK(alpha(cell, 8, 14) == 255);		// Its bottom outline, the same in every cell
		CHECK(alpha(cell, 8, 15) == 0);
	}
	CHECK(topRow(1) == topRow(0) + 1);			// Squashed
	CHECK(topRow(2) == topRow(0) - 1);			// Stretched
	CHECK(topRow(3) == topRow(0));
	stbi_image_free(pixels);

	Scene scene("Loaded");
	REQUIRE(SceneSerializer::Deserialize(scene, directory / "Assets" / "Scenes" / "Main.bscene"));
	Entity camera = scene.FindEntityByName("Main Camera");
	Entity player = scene.FindEntityByName("Player");
	Entity ground = scene.FindEntityByName("Ground");
	REQUIRE(camera);
	REQUIRE(player);
	REQUIRE(ground);
	CHECK(camera.HasComponent<CameraComponent>());
	CHECK(camera.GetComponent<Camera2DComponent>().PixelPerfect);
	CHECK(scene.GetPrimaryCameraEntity() == camera);
	const SpriteRendererComponent& playerSprite = player.GetComponent<SpriteRendererComponent>();
	CHECK(playerSprite.TexturePath == "Textures/Player.png");
	CHECK(playerSprite.Filter == TextureFilter::Nearest);
	CHECK(playerSprite.PixelsPerUnit == 16.0f);
	CHECK(playerSprite.Region == glm::vec4(0.0f, 0.0f, 16.0f, 16.0f));
	// It plays its Idle clip, which loops through all four cells.
	const SpriteAnimatorComponent& playerAnimator = player.GetComponent<SpriteAnimatorComponent>();
	CHECK(playerAnimator.FramesPath == "Sprites/Player.bspriteframes");
	CHECK(playerAnimator.PlayOnStart);
	const Ref<SpriteFrames> playerFrames = SpriteFrames::FromJson(Json::parse(*FileSystem::ReadTextFile(directory / "Assets" / "Sprites" / "Player.bspriteframes")));
	REQUIRE(playerFrames);
	REQUIRE(playerFrames->GetClips().size() == 1);
	const SpriteClip& idle = playerFrames->GetClips()[0];
	CHECK(idle.Name == "Idle");
	CHECK(idle.Texture == "Textures/Player.png");
	CHECK(idle.Loop);
	std::set<int> cells;
	for (const SpriteFrame& frame : idle.Frames)
		cells.insert(frame.Cell);
	CHECK(cells == std::set<int> { 0, 1, 2, 3 });

	// The ground: a TileMap from the starter tileset (its image 4 x 7 tiles of 16 pixels), solid where it
	// should be, with decorations that aren't.
	const TileMapComponent& groundTiles = ground.GetComponent<TileMapComponent>();
	CHECK(groundTiles.TileSetPath == "Tiles/Starter.btileset");
	CHECK(groundTiles.Collision);
	CHECK(groundTiles.Cells.Count() > 40);
	const Ref<TileSet> tiles = TileSet::FromJson(Json::parse(*FileSystem::ReadTextFile(directory / "Assets" / "Tiles" / "Starter.btileset")));
	REQUIRE(tiles);
	CHECK(tiles->GetTexturePath() == "Textures/Tiles.png");
	CHECK(tiles->GetTileSize() == glm::ivec2(16, 16));
	CHECK(tiles->GetFilter() == TextureFilter::Nearest);
	CHECK(tiles->GetCollisions().size() == 5 + 16);
	CHECK(tiles->GetCollision(groundTiles.Cells.Get({ 10, 1 })) == TileCollision::Solid);	// Grass under the player
	CHECK(tiles->GetCollision(groundTiles.Cells.Get({ 3, 2 })) == TileCollision::None);		// A flower
	CHECK(tiles->GetCollision(groundTiles.Cells.Get({ 13, 6 })) == TileCollision::Platform);	// The plank
	// The strip is the Ground terrain, painted: each cell's tile is 8 + the sides it joins (N 1, E 2, S 4,
	// W 8), so its ends and its top and bottom rows each have their own.
	REQUIRE(tiles->GetTerrains().size() == 1);
	CHECK(tiles->GetTerrains()[0].Name == "Ground");
	CHECK(tiles->GetAllTerrainBits().size() == 16);
	CHECK(groundTiles.Cells.Get({ 10, 1 }) == 8 + 2 + 4 + 8);	// Top: joins east, south and west
	CHECK(groundTiles.Cells.Get({ 10, 0 }) == 8 + 1 + 2 + 8);	// Bottom
	CHECK(groundTiles.Cells.Get({ 0, 1 }) == 8 + 2 + 4);		// Top-left end
	CHECK(groundTiles.Cells.Get({ 19, 0 }) == 8 + 1 + 8);		// Bottom-right end
	// The flowers sway: 5, leaning right (24), 5, leaning left (25).
	const TileAnimation* sway = tiles->GetAnimation(5);
	REQUIRE(sway);
	CHECK(sway->Frames == std::vector<int> { 5, 24, 5, 25 });
	stbi_uc* tilePixels = stbi_load((directory / "Assets" / "Textures" / "Tiles.png").string().c_str(), &width, &height, &channels, 4);
	REQUIRE(tilePixels);
	CHECK(width == 64);
	CHECK(height == 112);
	const auto tileAlpha = [&](int x, int y) { return tilePixels[(y * 64 + x) * 4 + 3]; };
	CHECK(tileAlpha(8, 8) == 255);			// Inside the grass tile: opaque
	CHECK(tileAlpha(16 * 3, 16) == 0);		// The rock tile's top-left: clear
	// A lone Ground tile (8, joining nothing) has rounded corners; one joining all four sides (23) is solid to them.
	CHECK(tileAlpha(0, 32) == 0);
	CHECK(tileAlpha(1, 32) == 255);
	CHECK(tileAlpha(48, 32 + 3 * 16) == 255);
	CHECK(tileAlpha(48 + 15, 32 + 3 * 16 + 15) == 255);
	stbi_image_free(tilePixels);
	CHECK(FileSystem::Exists(directory / "Assets" / "Tiles"));
	// No 3D lighting: a 2D starter has nothing lit to light.
	CHECK_FALSE(scene.FindEntityByName("Sun"));

	// Played, the player falls onto the ground and stands on it upright: its outline on the ground's top.
	CHECK(player.GetComponent<RigidBody2DComponent>().FixedRotation);
	scene.OnRuntimeStart();
	for (int frame = 0; frame < 180; frame++)
		scene.OnUpdateRuntime(1.0f / 60.0f);
	CHECK(player.GetTransform().Translation.y == doctest::Approx(-2.0f - 1.0f / 16.0f).epsilon(0.005));
	CHECK(player.GetTransform().Translation.x == doctest::Approx(0.0f));
	CHECK(player.GetTransform().GetRotation() == glm::quat(1.0f, 0.0f, 0.0f, 0.0f));
	scene.OnRuntimeStop();

	Ref<Project> loaded = Project::Load(directory);
	REQUIRE(loaded);
	CHECK(loaded->GetConfig().Dimension == ProjectDimension::TwoD);

	// A project file from before 0.8.0 has no Dimension: it's 3D. A wrong one is 3D too, with a warning.
	const std::filesystem::path file = loaded->GetProjectFilePath();
	Json json = Json::parse(*FileSystem::ReadTextFile(file));
	json.erase("Dimension");
	REQUIRE(FileSystem::WriteTextFile(file, json.dump()));
	CHECK(Project::Load(directory)->GetConfig().Dimension == ProjectDimension::ThreeD);
	json["Dimension"] = "4D";
	REQUIRE(FileSystem::WriteTextFile(file, json.dump()));
	CHECK(Project::Load(directory)->GetConfig().Dimension == ProjectDimension::ThreeD);
	CHECK(ProjectDimensionFromString("2D") == ProjectDimension::TwoD);
	CHECK_FALSE(ProjectDimensionFromString("2d").has_value());
	Project::SetActive(nullptr);
}

TEST_CASE("Projects are created, saved and loaded")
{
	const std::filesystem::path directory = BellowsTests::GetTestOutputDirectory() / "Projects" / "Created";
	Ref<Project> project = Project::Create(directory, "Created Game");
	REQUIRE(project);
	CHECK(Project::GetActive() == project);
	CHECK(FileSystem::Exists(directory / "Created Game.bproject"));
	CHECK(FileSystem::Exists(directory / "Assets" / "Scenes" / "Main.bscene"));
	CHECK(FileSystem::Exists(directory / "Assets" / "Scripts"));
	CHECK(project->GetConfig().Dimension == ProjectDimension::ThreeD);
	CHECK_FALSE(FileSystem::Exists(directory / "Assets" / "Textures" / "Player.png"));
	CHECK_FALSE(FileSystem::Exists(directory / "Assets" / "Tiles"));
	CHECK_FALSE(FileSystem::Exists(directory / "Assets" / "Sprites"));
	CHECK(AssetManager::GetAssetDirectory() == std::filesystem::absolute(directory / "Assets"));

	project->GetConfig().WindowWidth = 1024;
	project->GetConfig().Fullscreen = true;
	CHECK(project->GetConfig().FullscreenShortcut);	// On unless a project turns it off
	project->GetConfig().FullscreenShortcut = false;
	CHECK_FALSE(project->GetConfig().HDR);	// Off unless a project turns it on
	project->GetConfig().HDR = true;
	project->GetConfig().HDRPeakBrightness = 1500.0f;
	project->GetConfig().HDRUIBrightness = 240.0f;
	project->GetConfig().Mixer.Find("Music")->Volume = 0.3f;
	CHECK(project->GetConfig().UITheme.empty());	// The built-in MageCap look unless a project picks one
	project->GetConfig().UITheme = "Builtin/Dark.btheme";
	CHECK(project->GetConfig().AccessibilityDefaults == AccessibilitySettings {});
	project->GetConfig().AccessibilityDefaults.TextScale = 1.5f;
	project->GetConfig().AccessibilityDefaults.ColorBlind = ColorBlindMode::Deuteranopia;
	project->GetConfig().AccessibilityDefaults.Subtitles = false;
	// New projects start with the default input actions.
	CHECK(project->GetConfig().InputActions == InputMap::GetDefaultActions());
	project->GetConfig().InputActions["dash"] = { InputBinding::Key(KeyCode::LeftShift), InputBinding::Gamepad(GamepadButton::RightBumper) };
	project->GetConfig().InputActions.erase("pause");
	REQUIRE(project->Save());

	Ref<Project> loaded = Project::Load(directory);
	REQUIRE(loaded);
	CHECK(loaded->GetConfig().Name == "Created Game");
	CHECK(loaded->GetConfig().WindowWidth == 1024);
	CHECK(loaded->GetConfig().Fullscreen);
	CHECK_FALSE(loaded->GetConfig().FullscreenShortcut);
	CHECK(loaded->GetConfig().HDR);
	CHECK(loaded->GetConfig().HDRPeakBrightness == doctest::Approx(1500.0f));
	CHECK(loaded->GetConfig().HDRUIBrightness == doctest::Approx(240.0f));
	CHECK(loaded->GetConfig().Mixer.Find("Music")->Volume == doctest::Approx(0.3f));
	CHECK(loaded->GetConfig().UITheme == "Builtin/Dark.btheme");
	CHECK(loaded->GetConfig().AccessibilityDefaults.TextScale == 1.5f);
	CHECK(loaded->GetConfig().AccessibilityDefaults.ColorBlind == ColorBlindMode::Deuteranopia);
	CHECK_FALSE(loaded->GetConfig().AccessibilityDefaults.Subtitles);
	// Opening a project puts its defaults in force until a game plays.
	CHECK(Accessibility::Get().TextScale == 1.5f);
	Accessibility::EndPlay({});		// Later tests start from the defaults
	CHECK(loaded->GetConfig().Mixer.Find("Effects")->Volume == doctest::Approx(1.0f));
	CHECK(loaded->GetConfig().InputActions == project->GetConfig().InputActions);
	loaded->ApplyInputSettings();
	CHECK(InputMap::HasAction("dash"));
	CHECK_FALSE(InputMap::HasAction("pause"));
	InputMap::SetActions({});

	// Game and play start use the project's mixer, unmuted.
	AudioEngine::SetBusMuted("Music", true);
	loaded->ApplyAudioSettings();
	CHECK(AudioEngine::GetBusVolume("Music") == doctest::Approx(0.3f));
	CHECK_FALSE(AudioEngine::IsBusMuted("Music"));
	AudioEngine::SetBusVolume("Music", 1.0f);

	Ref<Scene> scene = CreateRef<Scene>();
	REQUIRE(SceneSerializer::Deserialize(*scene, loaded->GetAssetDirectory() / loaded->GetConfig().StartScene));
	CHECK(scene->FindEntityByName("Main Camera"));
	CHECK(scene->FindEntityByName("Sun"));

	// The Ground's collider is a meter thick with its top at 0: a ray from just under the surface, or one
	// from above, finds it at the top.
	Entity ground = scene->FindEntityByName("Ground");
	REQUIRE(ground);
	const BoxColliderComponent& collider = ground.GetComponent<BoxColliderComponent>();
	CHECK(collider.Offset.y + collider.HalfExtents.y == doctest::Approx(0.0f));
	CHECK(collider.HalfExtents.y * 2.0f == doctest::Approx(1.0f));
	scene->OnRuntimeStart();
	RaycastHit hit;
	REQUIRE(scene->GetPhysicsWorld()->Raycast({ 3.0f, 5.0f, 2.0f }, { 0.0f, -1.0f, 0.0f }, 10.0f, hit));
	CHECK(hit.Point.y == doctest::Approx(0.0f).epsilon(0.01));
	CHECK(scene->GetPhysicsWorld()->Raycast({ 3.0f, -0.05f, 2.0f }, { 0.0f, -1.0f, 0.0f }, 0.2f, hit));
	scene->OnRuntimeStop();

	CHECK_FALSE(Project::Load(directory / "Missing.bproject"));
	Project::SetActive(nullptr);
}

TEST_CASE("A minimal project file with only a name and an asset folder loads")
{
	// MageCap Forge writes such a project to probe `BellowsEditor --check-script`; keep accepting it.
	const std::filesystem::path folder = BellowsTests::GetTestOutputDirectory() / "MinimalProject";
	REQUIRE(FileSystem::WriteTextFile(folder / "Probe.bproject", R"({ "Name": "Probe", "AssetDirectory": "Content" })"));
	Ref<Project> project = Project::Load(folder / "Probe.bproject");
	REQUIRE(project);
	CHECK(project->GetConfig().Name == "Probe");
	CHECK(project->GetAssetDirectory() == std::filesystem::absolute(folder) / "Content");
	CHECK(AssetManager::GetAssetDirectory() == project->GetAssetDirectory());
	// A project with no input settings still gets the actions the game UI navigates with, and nothing else.
	CHECK(project->GetConfig().InputActions == InputMap::GetDefaultUIActions());
	Project::SetActive(nullptr);
}

TEST_CASE("Saving a project writes the file it was loaded from, whatever the project's name")
{
	// Regression: Save used to write '<Name>.bproject', leaving a second project file next to the first.
	const std::filesystem::path folder = BellowsTests::GetTestOutputDirectory() / "RenamedProject";
	REQUIRE(FileSystem::WriteTextFile(folder / "Game.bproject", R"({ "Name": "My Great Game" })"));
	Ref<Project> project = Project::Load(folder / "Game.bproject");
	REQUIRE(project);
	CHECK(project->GetProjectFilePath() == std::filesystem::absolute(folder) / "Game.bproject");
	project->GetConfig().Name = "Renamed";
	REQUIRE(project->Save());
	CHECK_FALSE(FileSystem::Exists(folder / "My Great Game.bproject"));
	CHECK_FALSE(FileSystem::Exists(folder / "Renamed.bproject"));
	Ref<Project> reloaded = Project::Load(folder);
	REQUIRE(reloaded);
	CHECK(reloaded->GetConfig().Name == "Renamed");
	Project::SetActive(nullptr);
}

TEST_CASE("Project input actions skip bindings they cannot read")
{
	const std::filesystem::path folder = BellowsTests::GetTestOutputDirectory() / "InputProject";
	REQUIRE(FileSystem::WriteTextFile(folder / "Input.bproject", R"({
		"Name": "Input",
		"Input": { "Actions": { "jump": ["Key:Space", "Key:NoSuchKey", 7, "gamepad:a"], "broken": "Key:W" } }
	})"));
	Ref<Project> project = Project::Load(folder / "Input.bproject");
	REQUIRE(project);
	const InputActionMap& actions = project->GetConfig().InputActions;
	REQUIRE(actions.count("jump") == 1);
	CHECK(actions.at("jump") == std::vector<InputBinding> { InputBinding::Key(KeyCode::Space), InputBinding::Gamepad(GamepadButton::A) });
	// An action whose inputs are not a list is kept, with no inputs, so it can be fixed in Project Settings.
	CHECK(actions.at("broken").empty());
	// UI actions saved before they existed are added; a UI action the project rebound keeps its inputs.
	CHECK(actions.at("ui_accept") == InputMap::GetDefaultUIActions().at("ui_accept"));
	Project::SetActive(nullptr);

	REQUIRE(FileSystem::WriteTextFile(folder / "Input.bproject", R"({
		"Name": "Input",
		"Input": { "Actions": { "ui_accept": ["Key:Space"] } }
	})"));
	project = Project::Load(folder / "Input.bproject");
	REQUIRE(project);
	CHECK(project->GetConfig().InputActions.at("ui_accept") == std::vector<InputBinding> { InputBinding::Key(KeyCode::Space) });
	CHECK(project->GetConfig().InputActions.count("ui_cancel") == 1);
	Project::SetActive(nullptr);
}

TEST_CASE("Export sanitizes names and refuses unsafe output folders")
{
	CHECK(ProjectExporter::SanitizeName("My Game!") == "My Game");
	CHECK(ProjectExporter::SanitizeName("../../evil") == "evil");
	CHECK(ProjectExporter::SanitizeName("???") == "Game");
	// Accented letters become plain ones instead of disappearing, and other characters still go.
	CHECK(ProjectExporter::SanitizeName("T\xC3\xABst") == "Test");
	CHECK(ProjectExporter::SanitizeName("Stra\xC3\x9F" "e \xC5\x81\xC3\xB3" "d\xC5\xBA") == "Strasse Lodz");
	CHECK(ProjectExporter::SanitizeName("\xF0\x9F\x8E\xAE Arcade") == "Arcade");
	CHECK(ProjectExporter::SanitizeName("Bad\xFF\xC3") == "Bad");
	// Windows' device names can't be folders or programs there.
	CHECK(ProjectExporter::SanitizeName("CON") == "CON Game");
	CHECK(ProjectExporter::SanitizeName("lpt1") == "lpt1 Game");
	CHECK(ProjectExporter::SanitizeName("Console") == "Console");

	const std::filesystem::path directory = BellowsTests::GetTestOutputDirectory() / "Projects" / "Unsafe";
	Ref<Project> project = Project::Create(directory, "Unsafe");
	REQUIRE(project);
	ExportOptions options;
	options.OutputDirectory = directory / "Assets" / "Build";
	CHECK_FALSE(ProjectExporter::Export(*project, options).Success);
	options.OutputDirectory = directory;
	CHECK_FALSE(ProjectExporter::Export(*project, options).Success);
	Project::SetActive(nullptr);
}

TEST_CASE("A new project's file is named after its cleaned name and stays in its folder")
{
	const std::filesystem::path root = BellowsTests::GetTestOutputDirectory() / "Projects" / "FileNames";
	std::error_code error;
	std::filesystem::remove_all(root, error);
	const std::filesystem::path directory = root / "A" / "B";

	Ref<Project> project = Project::Create(directory, "../../Escape");
	REQUIRE(project);
	CHECK(project->GetConfig().Name == "../../Escape");
	CHECK(project->GetProjectFilePath() == std::filesystem::absolute(directory) / "Escape.bproject");
	CHECK(std::filesystem::is_regular_file(directory / "Escape.bproject"));
	CHECK_FALSE(std::filesystem::exists(root / "Escape.bproject"));

	project = Project::Create(root / "Accents", "T\xC3\xABst: Part 2?");
	REQUIRE(project);
	CHECK(project->GetProjectFilePath().filename() == "Test Part 2.bproject");
	Project::SetActive(nullptr);
}

TEST_CASE("[gpu] Exported games run standalone from their pack with a bundled Python runtime")
{
	BellowsTests::GetTestApplication();

	const std::filesystem::path directory = BellowsTests::GetTestOutputDirectory() / "Projects" / "Exported";
	std::filesystem::remove_all(directory);
	Ref<Project> project = Project::Create(directory, "Export Test");
	REQUIRE(project);
	// A project being worked on: it has editor data, so its import cache is on, as in the editor.
	REQUIRE(FileSystem::CreateDirectories(project->GetEditorDataDirectory()));
	project->ApplyImportSettings();
	REQUIRE(ImportCache::IsEnabled());
	const std::filesystem::path assets = project->GetAssetDirectory();

	// Everything a game reads from its assets, which a packed game reads from its pack: a ForgeScript entity
	// script with a module and a worker, a Python package import, a data file, a material's texture and a
	// textured model.
	REQUIRE(FileSystem::WriteTextFile(assets / "Scripts" / "Helpers.forge", "function double(n)\n\treturn n * 2\nend\n"));
	REQUIRE(FileSystem::WriteTextFile(assets / "Scripts" / "Planner.forge", "when plan with n\n\treply planned with n * 3\nend\n"));
	REQUIRE(FileSystem::WriteTextFile(assets / "Scripts" / "Packed.forge", R"FORGE(use "Scripts/Helpers"
set planner to start worker "Scripts/Planner.forge"

when created
	tell planner plan with double(7)
end

when planner says planned with value
	set level to the data in "Data/Level.json"
	trigger "forge ready" with value, level["name"]
end
)FORGE"));
	REQUIRE(FileSystem::WriteTextFile(assets / "Scripts" / "Helper.py", "def greet():\n    return 'hi from the pack'\n"));
	REQUIRE(FileSystem::WriteTextFile(assets / "Data" / "Level.json", R"({ "name": "Packed" })"));
	Image crate;
	crate.Width = 32;
	crate.Height = 32;
	crate.Pixels.assign(32 * 32 * 4, 200);
	REQUIRE(crate.SavePNG(assets / "Textures" / "Crate.png"));
	REQUIRE(FileSystem::WriteTextFile(assets / "Materials" / "Crate.bmat", R"({ "Name": "Crate", "AlbedoMap": "Textures/Crate.png" })"));
	std::filesystem::create_directories(assets / "Models");
	std::filesystem::copy_file(BellowsTests::GetSourceDirectory() / "BellowsTests" / "Data" / "FoundryStarterHouse.glb", assets / "Models" / "House.glb");

	// A script that moves the cube, checks the rest and quits with a status code.
	REQUIRE(FileSystem::WriteTextFile(assets / "Scripts" / "Checker.py", R"PY(
import bellows
from Scripts import Helper

class Checker(bellows.Script):
    def on_create(self):
        self.frames = 0
        self.cube = bellows.find_entity("Cube")
        self.forge = None

    def on_event(self, name, *values):
        if name == "forge ready":
            self.forge = values

    def on_update(self, dt):
        self.frames += 1
        self.cube.rotate((0.0, 90.0 * dt, 0.0))
        if self.frames == 20:
            import json, math
            ok = self.cube is not None and bellows.scene_name() == "Main" and math.isclose(dt, 1.0 / 60.0, rel_tol=1e-4)
            if not ok:
                bellows.quit(3)
            if Helper.greet() != "hi from the pack" or bellows.load_json("Data/Level.json")["name"] != "Packed":
                bellows.quit(4)
            if bellows.find_entity("House") is None:
                bellows.quit(5)
        if self.frames >= 20 and self.forge is not None:
            bellows.quit(0 if self.forge == (42.0, "Packed") else 6)
        if self.frames == 90:
            bellows.quit(7)
)PY"));

	Ref<Scene> scene = CreateRef<Scene>();
	const std::filesystem::path scenePath = assets / project->GetConfig().StartScene;
	REQUIRE(SceneSerializer::Deserialize(*scene, scenePath));
	scene->CreateEntity("Checker").AddComponent<ScriptComponent>().ScriptPath = "Scripts/Checker.py";
	scene->CreateEntity("Forge").AddComponent<ScriptComponent>().ScriptPath = "Scripts/Packed.forge";
	scene->CreateEntity("Title").AddComponent<TextComponent>().Text = "Exported";
	Entity house = scene->CreateEntity("House");
	house.AddComponent<MeshRendererComponent>().MeshPath = "Models/House.glb";
	Entity crateBox = scene->CreateEntity("Crate");
	MeshRendererComponent& crateRenderer = crateBox.AddComponent<MeshRendererComponent>();
	crateRenderer.MeshPath = "Builtin/Cube";
	crateRenderer.MaterialPath = "Materials/Crate.bmat";
	// Effects: a particle emitter in the scene and a decal in an effect file, each with its own picture.
	REQUIRE(crate.SavePNG(assets / "Textures" / "Spark.png"));
	REQUIRE(crate.SavePNG(assets / "Textures" / "Scorch.png"));
	scene->CreateEntity("Sparks").AddComponent<ParticleEmitterComponent>().TexturePath = "Textures/Spark.png";
	std::filesystem::create_directories(assets / "Effects");
	REQUIRE(FileSystem::WriteTextFile(assets / "Effects" / "Hit.beffect",
		R"({ "Effect": 1, "Length": 1.0, "Entities": [ { "ID": 7, "Name": "Scorch", "Parent": 0, "Decal": { "Texture": "Textures/Scorch.png" } } ] })"));
	// And a placed prefab's overrides in another scene: a changed emitter picture and an added decal.
	REQUIRE(crate.SavePNG(assets / "Textures" / "Override.png"));
	REQUIRE(crate.SavePNG(assets / "Textures" / "Added.png"));
	REQUIRE(FileSystem::WriteTextFile(assets / "Scenes" / "Overrides.bscene", R"({ "Scene": "Overrides", "Entities": [ { "ID": 9, "Name": "Placed",
		"Instance": { "Prefab": "Prefabs/Sparks.bprefab", "Overrides": [
			{ "Target": [], "Component": "ParticleEmitter", "Key": "Texture", "Value": "Textures/Override.png" },
			{ "Target": [], "AddComponent": "Decal", "Value": { "Texture": "Textures/Added.png" } } ] } } ] })"));
	REQUIRE(SceneSerializer::Serialize(*scene, scenePath));
	// Custom shaders: one that compiles is packed compiled; one with a mistake is packed as text only, with a warning.
	REQUIRE(FileSystem::WriteTextFile(assets / "Shaders" / "Glow.bshader", "shader_type surface;\nuniform vec3 glow : color;\nvoid surface() { EMISSION += glow; }\n"));
	REQUIRE(FileSystem::WriteTextFile(assets / "Shaders" / "Broken.bshader", "shader_type surface;\nvoid surface() { ALBEDO = 1; }\n"));

	ExportOptions options;
	options.OutputDirectory = BellowsTests::GetTestOutputDirectory() / "Exports" / "ExportTest";
	const ExportResult result = ProjectExporter::Export(*project, options);
	for (const std::string& message : result.Messages)
		MESSAGE(message);
	REQUIRE(result.Success);
	CHECK(FileSystem::Exists(result.ExecutablePath));
	CHECK(FileSystem::Exists(options.OutputDirectory / "Export Test.bproject"));
	// The assets are one pack, with the imports of the material's texture and the model.
	CHECK_FALSE(FileSystem::Exists(options.OutputDirectory / "Assets"));
	const std::filesystem::path packFile = options.OutputDirectory / "Assets.bpak";
	REQUIRE(FileSystem::Exists(packFile));
	std::string packError;
	{
		const Scope<AssetPackReader> pack = AssetPackReader::Open(packFile, packError);
		REQUIRE(pack);
		CHECK(pack->Find("Scripts/Checker.py"));
		CHECK(pack->Find("Scripts/Packed.forge"));
		CHECK(pack->Find("Models/House.glb"));
		CHECK(pack->Find(ImportCache::GetPackedPath("Models/House.glb", "model", ModelCache::c_Version,
			MeshImporter::GetCacheDetails(AssetManager::GetMeshImportSettings("Models/House.glb")), ".bmodel")));
		CHECK(pack->Find(ImportCache::GetPackedPath("Textures/Crate.png", "texture", TextureImport::c_Version,
			TextureImport::GetCacheDetails(std::nullopt, MaterialTextureUse::Color), ".btex")));
		// The effects' pictures are packed compressed too, from the scene, the effect file and a placed prefab's overrides.
		for (const char* effectPicture : { "Textures/Spark.png", "Textures/Scorch.png", "Textures/Override.png", "Textures/Added.png" })
		{
			CAPTURE(effectPicture);
			CHECK(pack->Find(ImportCache::GetPackedPath(effectPicture, "texture", TextureImport::c_Version,
				TextureImport::GetCacheDetails(std::nullopt, MaterialTextureUse::Effect), ".btex")));
		}
		CHECK(pack->Find("Shaders/Glow.bshader"));
		CHECK(pack->Find(ImportCache::GetPackedPath("Shaders/Glow.bshader", "shader", CustomShaders::c_ImportVersion, CustomShader::GetCacheDetails(), ".bshaderc")));
		CHECK_FALSE(pack->Find(ImportCache::GetPackedPath("Shaders/Broken.bshader", "shader", CustomShaders::c_ImportVersion, CustomShader::GetCacheDetails(), ".bshaderc")));
	}
	CHECK(std::any_of(result.Messages.begin(), result.Messages.end(),
		[](const std::string& message) { return message.find("Warning: the shader 'Shaders/Broken.bshader'") != std::string::npos && message.find("Broken.bshader:2:") != std::string::npos; }));

	// The exported game's project, opened here, reads its pack: the texture and the model come from the
	// imports it carries, though the game has no import cache of its own.
	{
		Ref<Project> game = Project::Load(options.OutputDirectory / "Export Test.bproject");
		REQUIRE(game);
		game->ApplyImportSettings();
		CHECK(FileSystem::HasMountedPacks());
		CHECK_FALSE(ImportCache::IsEnabled());
		const std::filesystem::path gameAssets = game->GetAssetDirectory();
		CHECK(FileSystem::Exists(gameAssets / "Data" / "Level.json"));
		CHECK(FileSystem::ReadTextFile(gameAssets / "Data" / "Level.json") == R"({ "name": "Packed" })");
		const Buffer picture = FileSystem::ReadBinaryFile(gameAssets / "Textures" / "Crate.png");
		REQUIRE(picture);
		const TextureImport::ImportedImage packedTexture = TextureImport::ImportImage(picture.Data(), static_cast<size_t>(picture.Size()),
			gameAssets / "Textures" / "Crate.png", std::nullopt, MaterialTextureUse::Color, "Crate");
		CHECK(packedTexture.Compressed);
		const Ref<Mesh> packedHouse = MeshImporter::ImportGLTF(gameAssets / "Models" / "House.glb");
		REQUIRE(packedHouse);
		bool textured = false;
		for (const Ref<Material>& material : packedHouse->GetMaterials())
			textured = textured || material->GetAlbedoMap();
		CHECK(textured);
		CHECK(TextureImport::LoadCached(gameAssets / "Models" / "House.glb", 0, MaterialTextureUse::Color));
		// A game has no shader compiler: its shaders come compiled from the pack, and one that wasn't packed says so.
		CustomShaders::SetCompiler(nullptr);
		CHECK(CustomShader::Load("Shaders/Glow.bshader", gameAssets / "Shaders" / "Glow.bshader")->IsReady());
		const Ref<CustomShader> broken = CustomShader::Load("Shaders/Broken.bshader", gameAssets / "Shaders" / "Broken.bshader");
		CHECK_FALSE(broken->IsReady());
		CHECK_FALSE(broken->GetErrors().empty());
		ShaderCompiler::Register();
		Project::SetActive(nullptr);
		CHECK_FALSE(FileSystem::HasMountedPacks());
	}
	Project::SetActive(project);
	CHECK(FileSystem::Exists(options.OutputDirectory / "Shaders" / "PBR.frag.spv"));
	CHECK(FileSystem::Exists(options.OutputDirectory / "ThirdPartyNotices.md"));
	CHECK(FileSystem::ReadTextFile(options.OutputDirectory / "Bellows-LICENSE.txt").value_or("").find("Apache License") != std::string::npos);
	CHECK(FileSystem::ReadTextFile(options.OutputDirectory / "Bellows-NOTICE.txt").value_or("").find("Copyright 2026 MageCap Games") != std::string::npos);
	CHECK(FileSystem::Exists(options.OutputDirectory / "Resources" / "Fonts" / "Inter" / "Inter-Regular.ttf"));
	CHECK(FileSystem::Exists(options.OutputDirectory / "Resources" / "Fonts" / "Inter" / "OFL.txt"));
	CHECK(FileSystem::Exists(options.OutputDirectory / "Python" / "bellows" / "__init__.py"));
	CHECK(FileSystem::Exists(options.OutputDirectory / ScriptEngine::BundledRuntimeFolder));
	Project::SetActive(nullptr);

	// Run the exported game in its own process, without access to the build's Python.
	const std::filesystem::path screenshot = options.OutputDirectory / "Screenshot.png";
	const std::string command = "\"" + result.ExecutablePath.string() + "\" --headless --width 320 --height 180 --frames 120 --screenshot \""
		+ screenshot.string() + "\"";
	const int status = std::system(command.c_str());
#if defined(BW_PLATFORM_WINDOWS)
	const int exitCode = status;
#else
	const int exitCode = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
#endif
	CHECK(exitCode == 0);

	// The game quit itself after 20 frames, so it never reached the screenshot frame.
	CHECK_FALSE(FileSystem::Exists(screenshot));

	// A second export without the checker script renders and saves a screenshot.
	Project::SetActive(project);
	project->ApplyImportSettings();
	std::filesystem::remove(assets / "Scripts" / "Checker.py");
	REQUIRE(ProjectExporter::Export(*project, options).Success);
	Project::SetActive(nullptr);
	const int secondStatus = std::system(command.c_str());
#if defined(BW_PLATFORM_WINDOWS)
	CHECK(secondStatus == 2);	// The scene still references the deleted script: reported as a script error
#else
	CHECK((WIFEXITED(secondStatus) ? WEXITSTATUS(secondStatus) : -1) == 2);
#endif
	REQUIRE(FileSystem::Exists(screenshot));
	int width = 0, height = 0, channels = 0;
	stbi_uc* pixels = stbi_load(screenshot.string().c_str(), &width, &height, &channels, 4);
	REQUIRE(pixels);
	CHECK(width == 320);
	CHECK(height == 180);
	stbi_image_free(pixels);
}
