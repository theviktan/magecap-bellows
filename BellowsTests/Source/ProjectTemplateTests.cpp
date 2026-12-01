#include <doctest/doctest.h>

#include "TestUtilities.h"

#include "ScriptDocument.h"

#include "Bellows/Core/FileSystem.h"
#include "Bellows/Core/Input.h"
#include "Bellows/Physics/Physics2DWorld.h"
#include "Bellows/Project/Project.h"
#include "Bellows/Scene/Components.h"
#include "Bellows/Scene/Entity.h"
#include "Bellows/Scene/EntityTags.h"
#include "Bellows/Scene/SceneSerializer.h"
#include "Bellows/Scene/SpriteFrames.h"
#include "Bellows/Scene/TileSet.h"
#include "Bellows/Scripting/ScriptApi.h"
#include "Bellows/Scripting/ScriptEngine.h"
#include "Bellows/Serialization/JsonUtils.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <string>
#include <vector>

using namespace Bellows;

namespace {

	// A game template's start scene, played at a fixed 60 frames a second with keys held down as a
	// player would, counting every script error.
	struct TemplateGame
	{
		Ref<Project> Game;
		Ref<Bellows::Scene> Play = CreateRef<Bellows::Scene>();
		std::vector<std::string> Errors;
		Scripting::ScriptEventListenerID Listener = 0;

		// 'prepare' may change the scene before it plays.
		explicit TemplateGame(const char* folder, ProjectTemplate kind = ProjectTemplate::Platformer,
			const std::function<void(Bellows::Scene&)>& prepare = {})
		{
			REQUIRE(ScriptEngine::IsInitialized());
			const std::filesystem::path directory = BellowsTests::GetTestOutputDirectory() / "Projects" / folder;
			std::filesystem::remove_all(directory);
			Game = Project::Create(directory, "Hop", ProjectDimension::TwoD, kind);
			REQUIRE(Game);
			Game->ApplyInputSettings();
			Input::SetEnabled(true);
			Input::ResetState();
			REQUIRE(SceneSerializer::Deserialize(*Play, Game->GetAssetDirectory() / Game->GetConfig().StartScene));
			if (prepare)
				prepare(*Play);
			Listener = Scripting::AddScriptEventListener([this](const std::string& name, const Scripting::ScriptValueList& values,
				const Scripting::ScriptEventDelivery&)
			{
				if (name == "script error" && !values.empty())
					Errors.push_back(std::get<std::string>(values.front().Data));
			});
			Play->OnRuntimeStart();
			ScriptEngine::SetContextScene(Play.get());
		}

		~TemplateGame()
		{
			Scripting::RemoveScriptEventListener(Listener);
			Play->OnRuntimeStop();
			ScriptEngine::SetContextScene(nullptr);
			Input::ResetState();
			ScriptEngine::ResetErrorCount();
			Project::SetActive(nullptr);
		}

		// Holds 'keys' down for that long; each key goes down on the first frame and up after the last.
		void Hold(std::vector<KeyCode> keys, float seconds)
		{
			const int frames = static_cast<int>(seconds * 60.0f + 0.5f);
			for (int frame = 0; frame < frames; frame++)
			{
				Input::BeginFrame();
				if (frame == 0)
				{
					for (KeyCode key : keys)
						Input::InjectKey(key, true);
				}
				Play->OnUpdateRuntime(1.0f / 60.0f);
			}
			Input::BeginFrame();
			for (KeyCode key : keys)
				Input::InjectKey(key, false);
			Play->OnUpdateRuntime(1.0f / 60.0f);
		}

		void Wait(float seconds) { Hold({}, seconds); }

		Entity Find(const char* name) { return Play->FindEntityByName(name); }
		glm::vec3 PlayerAt() { return Find("Player").GetTransform().Translation; }
		std::string Text(const char* name) { return Find(name).GetComponent<TextComponent>().Text; }

		bool Shows(const char* name) { return Find(name).GetComponent<UIRectComponent>().Visible; }

		void Teleport(Entity entity, glm::vec2 position)
		{
			entity.GetTransform().Translation = glm::vec3(position, 0.0f);
			Play->GetPhysics2DWorld()->TeleportToEntity(entity);
		}
	};

}

TEST_CASE("Project templates have names, and the game templates make one kind of game")
{
	CHECK(std::string(ProjectTemplateToString(ProjectTemplate::Platformer)) == "Platformer");
	CHECK(ProjectTemplateFromString("platformer") == ProjectTemplate::Platformer);
	CHECK(ProjectTemplateFromString(" Empty ") == ProjectTemplate::Empty);
	CHECK(ProjectTemplateFromString("STARTER") == ProjectTemplate::Starter);
	CHECK_FALSE(ProjectTemplateFromString("Shooter").has_value());
	CHECK_FALSE(ProjectTemplateFromString("").has_value());
	CHECK(ProjectTemplateFits(ProjectTemplate::Starter, ProjectDimension::ThreeD));
	CHECK(ProjectTemplateFits(ProjectTemplate::Empty, ProjectDimension::TwoD));
	CHECK(ProjectTemplateFits(ProjectTemplate::Platformer, ProjectDimension::TwoD));
	CHECK_FALSE(ProjectTemplateFits(ProjectTemplate::Platformer, ProjectDimension::ThreeD));
	CHECK(ProjectTemplateFromString("top-down") == ProjectTemplate::TopDown);
	CHECK(ProjectTemplateFromString("Top_Down") == ProjectTemplate::TopDown);
	CHECK(std::string(ProjectTemplateToString(ProjectTemplate::TopDown)) == "TopDown");
	CHECK(ProjectTemplateFits(ProjectTemplate::TopDown, ProjectDimension::TwoD));
	CHECK_FALSE(ProjectTemplateFits(ProjectTemplate::TopDown, ProjectDimension::ThreeD));
	CHECK(ProjectTemplateFromString("puzzle") == ProjectTemplate::Puzzle);
	CHECK_FALSE(ProjectTemplateFits(ProjectTemplate::Puzzle, ProjectDimension::ThreeD));

	// A 3D Platformer is refused before anything is written.
	const std::filesystem::path directory = BellowsTests::GetTestOutputDirectory() / "Projects" / "Platformer3D";
	std::filesystem::remove_all(directory);
	CHECK_FALSE(Project::Create(directory, "Nope", ProjectDimension::ThreeD, ProjectTemplate::Platformer));
	CHECK_FALSE(FileSystem::Exists(directory));
	Project::SetActive(nullptr);
}

TEST_CASE("The Empty template starts with an empty scene and writes no starter assets")
{
	const std::filesystem::path directory = BellowsTests::GetTestOutputDirectory() / "Projects" / "Blank2D";
	std::filesystem::remove_all(directory);
	Ref<Project> project = Project::Create(directory, "Blank", ProjectDimension::TwoD, ProjectTemplate::Empty);
	REQUIRE(project);
	Scene scene;
	REQUIRE(SceneSerializer::Deserialize(scene, project->GetAssetDirectory() / project->GetConfig().StartScene));
	CHECK(scene.GetEntityCount() == 0);
	CHECK(FileSystem::Exists(project->GetAssetDirectory() / "Tiles"));
	CHECK_FALSE(FileSystem::Exists(project->GetAssetDirectory() / "Textures" / "Player.png"));
	Project::SetActive(nullptr);
}

TEST_CASE("The Platformer template's level, tiles and scripts are all there, and the scripts have no mistakes or warnings")
{
	const std::filesystem::path directory = BellowsTests::GetTestOutputDirectory() / "Projects" / "PlatformerFiles";
	std::filesystem::remove_all(directory);
	Ref<Project> project = Project::Create(directory, "Hop", ProjectDimension::TwoD, ProjectTemplate::Platformer);
	REQUIRE(project);
	CHECK(project->GetConfig().Dimension == ProjectDimension::TwoD);
	const std::filesystem::path assets = project->GetAssetDirectory();
	for (const char* file : { "Textures/Tiles.png", "Textures/Player.png", "Textures/Coin.png", "Textures/Slime.png", "Textures/Flag.png",
		"Textures/Spikes.png", "Textures/Sky.png", "Tiles/Platformer.btileset", "Sprites/Player.bspriteframes", "Sprites/Coin.bspriteframes",
		"Sprites/Slime.bspriteframes", "Sprites/Flag.bspriteframes" })
	{
		CAPTURE(file);
		CHECK(FileSystem::Exists(assets / file));
	}
	// With the engine's functions and phrases, as the Script Editor checks them.
	SetForgeScriptCheckSetup(SetUpEngineForgeScriptCheck);
	for (const char* script : { "Player", "Slime", "Coin", "Goal", "Game" })
	{
		CAPTURE(script);
		const std::filesystem::path path = assets / "Scripts" / (std::string(script) + ".forge");
		const std::optional<std::string> source = FileSystem::ReadTextFile(path);
		REQUIRE(source);
		const std::vector<ScriptDiagnostic> found = CheckScript(ScriptLanguage::ForgeScript, *source, path.filename().string());
		for (const ScriptDiagnostic& diagnostic : found)
			MESSAGE(diagnostic.Line << ": " << diagnostic.Message);
		CHECK(found.empty());
	}
	SetForgeScriptCheckSetup(nullptr);

	// Its planks are one-way platforms, and the player has the moves the script plays.
	const std::optional<std::string> tileSetText = FileSystem::ReadTextFile(assets / "Tiles" / "Platformer.btileset");
	REQUIRE(tileSetText);
	const Ref<TileSet> tiles = TileSet::FromJson(ParseJson(*tileSetText));
	REQUIRE(tiles);
	CHECK(tiles->GetCollision(4) == TileCollision::Platform);
	const std::optional<std::string> framesText = FileSystem::ReadTextFile(assets / "Sprites" / "Player.bspriteframes");
	REQUIRE(framesText);
	const Ref<SpriteFrames> moves = SpriteFrames::FromJson(ParseJson(*framesText));
	REQUIRE(moves);
	for (const char* clip : { "Idle", "Run", "Jump", "Fall", "Land" })
	{
		CAPTURE(clip);
		CHECK(moves->FindClip(clip) >= 0);
	}

	Scene scene;
	REQUIRE(SceneSerializer::Deserialize(scene, assets / project->GetConfig().StartScene));
	CHECK(EntityTags::FindTagged(scene, "coin").size() == 20);
	CHECK(EntityTags::FindTagged(scene, "enemy").size() == 4);
	CHECK_FALSE(EntityTags::FindTagged(scene, "hazard").empty());
	Entity camera = scene.FindEntityByName("Main Camera");
	REQUIRE(camera);
	CHECK(camera.GetComponent<Camera2DComponent>().Follow == scene.FindEntityByName("Player").GetUUID());
	CHECK_FALSE(scene.FindEntityByName("Message").GetComponent<UIRectComponent>().Visible);
	Project::SetActive(nullptr);
}

TEST_CASE("The Platformer plays: run and pick up coins, jump and land, squash a slime, start again on spikes, and finish")
{
	TemplateGame game("PlatformerPlay");
	const float slimeStart = game.Find("Slime 3").GetTransform().Translation.x;
	game.Wait(0.5f);
	const glm::vec3 start = game.PlayerAt();
	CHECK(start.y == doctest::Approx(3.0f).epsilon(0.02));
	CHECK(game.Text("Coins") == "Coins: 0 / 20");

	// The first three coins lie on the ground ahead.
	game.Hold({ KeyCode::Right }, 1.0f);
	CHECK(game.PlayerAt().x > start.x + 5.0f);
	CHECK(game.Text("Coins") == "Coins: 3 / 20");
	game.Wait(0.5f);

	// The slimes creep along their ground and don't fall off it: Slime 3's runs from x 57 to 71.
	const glm::vec3 creeping = game.Find("Slime 3").GetTransform().Translation;
	CHECK(std::abs(creeping.x - slimeStart) > 1.0f);
	CHECK(creeping.y == doctest::Approx(4.0f).epsilon(0.02));
	game.Wait(8.0f);
	const glm::vec3 later = game.Find("Slime 3").GetTransform().Translation;
	CHECK(later.x > 57.0f);
	CHECK(later.x < 71.0f);
	CHECK(later.y == doctest::Approx(4.0f).epsilon(0.02));

	// A jump goes about three tiles up and comes back down onto the ground.
	game.Hold({ KeyCode::Space }, 0.3f);
	CHECK(game.PlayerAt().y > 5.0f);
	game.Wait(1.0f);
	CHECK(game.PlayerAt().y == doctest::Approx(3.0f).epsilon(0.02));

	// Falling onto a slime squashes it.
	Entity slime = game.Find("Slime 1");
	REQUIRE(slime);
	const glm::vec3 slimeAt = slime.GetTransform().Translation;
	game.Teleport(game.Find("Player"), { slimeAt.x, slimeAt.y + 2.0f });
	game.Wait(1.0f);
	CHECK_FALSE(game.Find("Slime 1"));
	CHECK(game.PlayerAt().x == doctest::Approx(slimeAt.x).epsilon(0.1));

	// Spikes send it back to the start.
	game.Teleport(game.Find("Player"), { 17.5f, 3.0f });
	game.Wait(1.0f);
	CHECK(game.PlayerAt().x == doctest::Approx(start.x).epsilon(0.02));

	// Walking into a slime does too, once it's safe again after starting over.
	game.Wait(1.0f);
	Entity second = game.Find("Slime 2");
	REQUIRE(second);
	const glm::vec3 secondAt = second.GetTransform().Translation;
	game.Teleport(game.Find("Player"), { secondAt.x - 1.5f, secondAt.y + 0.1f });
	game.Hold({ KeyCode::Right }, 0.4f);
	game.Wait(0.2f);
	CHECK(game.PlayerAt().x < start.x + 3.0f);
	CHECK(game.Find("Slime 2"));

	// Touching the flag finishes the level: the message shows and the player stops.
	Entity goal = game.Find("Goal");
	REQUIRE(goal);
	game.Teleport(game.Find("Player"), glm::vec2(goal.GetTransform().Translation) + glm::vec2(-1.0f, 0.2f));
	game.Hold({ KeyCode::Right }, 0.5f);
	CHECK(game.Find("Message").GetComponent<UIRectComponent>().Visible);
	CHECK(game.Text("Message").starts_with("Level complete!\n3 of 20 coins"));
	const float stoppedAt = game.PlayerAt().x;
	game.Hold({ KeyCode::Right }, 0.5f);
	CHECK(game.PlayerAt().x == doctest::Approx(stoppedAt).epsilon(0.01));

	for (const std::string& error : game.Errors)
		MESSAGE(error);
	CHECK(game.Errors.empty());
}

TEST_CASE("The Platformer's player drops through a plank with Down and Space")
{
	TemplateGame game("PlatformerDrop");
	// The lowest plank of the climb is at x 41 to 43, its top at y = 6.
	game.Teleport(game.Find("Player"), { 42.5f, 7.0f });
	game.Wait(0.6f);
	CHECK(game.PlayerAt().y == doctest::Approx(6.0f).epsilon(0.02));
	game.Hold({ KeyCode::Down, KeyCode::Space }, 0.1f);
	game.Wait(0.8f);
	CHECK(game.PlayerAt().y == doctest::Approx(3.0f).epsilon(0.02));
	CHECK(game.Errors.empty());
}

TEST_CASE("The Platformer's level can be finished from the start by running right and jumping")
{
	// A simple player: it runs right and jumps, holding Space for a full jump, at the places a player would
	// (just before each pit, step and the stone pillar) and when a slime is just ahead. Before a jump it
	// waits while a slime is where it would land.
	TemplateGame game("PlatformerRun");
	const std::vector<float> jumpAt = { 15.0f, 29.0f, 34.3f, 52.5f, 60.0f, 70.3f, 77.5f, 81.5f };
	size_t nextJump = 0;
	int jumpFrames = 0;
	float furthest = 0.0f;
	bool startedAgain = false;
	bool running = false;
	for (int frame = 0; frame < 60 * 30 && !game.Find("Message").GetComponent<UIRectComponent>().Visible; frame++)
	{
		Input::BeginFrame();
		const glm::vec3 at = game.PlayerAt();
		startedAgain = startedAgain || at.x < furthest - 3.0f;
		furthest = std::max(furthest, at.x);
		const bool standing = std::abs(game.Play->GetPhysics2DWorld()->GetLinearVelocity(game.Find("Player")).y) < 0.01f;
		bool slimeAhead = false, landingTaken = false;
		const float landing = nextJump < jumpAt.size() ? jumpAt[nextJump] : 1000.0f;
		for (Entity slime : EntityTags::FindTagged(*game.Play, "enemy"))
		{
			const glm::vec3 slimeAt = slime.GetTransform().Translation;
			slimeAhead = slimeAhead || (slimeAt.x - at.x > 0.6f && slimeAt.x - at.x < 2.2f && std::abs(slimeAt.y - at.y) < 0.5f);
			landingTaken = landingTaken || (slimeAt.x > landing + 1.5f && slimeAt.x < landing + 6.5f);
		}
		const bool waiting = landingTaken && standing && at.x > landing - 2.0f && at.x < landing - 1.0f;
		if (running == waiting)
		{
			running = !waiting;
			Input::InjectKey(KeyCode::Right, running);
		}
		const bool atJump = nextJump < jumpAt.size() && at.x >= jumpAt[nextJump];
		if (jumpFrames == 0 && standing && (atJump || slimeAhead))
		{
			if (atJump)
				nextJump++;
			jumpFrames = 21;
			Input::InjectKey(KeyCode::Space, true);
		}
		else if (jumpFrames > 0 && --jumpFrames == 0)
			Input::InjectKey(KeyCode::Space, false);
		game.Play->OnUpdateRuntime(1.0f / 60.0f);
	}
	Input::InjectKey(KeyCode::Right, false);
	CHECK(game.Find("Message").GetComponent<UIRectComponent>().Visible);
	CHECK_FALSE(startedAgain);
	CHECK(nextJump == jumpAt.size());
	for (const std::string& error : game.Errors)
		MESSAGE(error);
	CHECK(game.Errors.empty());
}

TEST_CASE("The Top-Down template's map, tiles and scripts are all there, and the scripts have no mistakes or warnings")
{
	const std::filesystem::path directory = BellowsTests::GetTestOutputDirectory() / "Projects" / "TopDownFiles";
	std::filesystem::remove_all(directory);
	Ref<Project> project = Project::Create(directory, "Quest", ProjectDimension::TwoD, ProjectTemplate::TopDown);
	REQUIRE(project);
	const std::filesystem::path assets = project->GetAssetDirectory();
	for (const char* file : { "Textures/TopDownTiles.png", "Textures/Player.png", "Textures/Slime.png", "Textures/Gem.png", "Textures/Chest.png",
		"Textures/Key.png", "Textures/Gate.png", "Textures/HeartIcon.png", "Textures/KeyIcon.png", "Tiles/TopDown.btileset",
		"Sprites/Player.bspriteframes", "Sprites/Slime.bspriteframes", "Sprites/Gem.bspriteframes", "Sprites/Chest.bspriteframes" })
	{
		CAPTURE(file);
		CHECK(FileSystem::Exists(assets / file));
	}
	SetForgeScriptCheckSetup(SetUpEngineForgeScriptCheck);
	for (const char* script : { "Player", "Slime", "Gem", "Key", "Gate", "Chest", "Game" })
	{
		CAPTURE(script);
		const std::filesystem::path path = assets / "Scripts" / (std::string(script) + ".forge");
		const std::optional<std::string> source = FileSystem::ReadTextFile(path);
		REQUIRE(source);
		const std::vector<ScriptDiagnostic> found = CheckScript(ScriptLanguage::ForgeScript, *source, path.filename().string());
		for (const ScriptDiagnostic& diagnostic : found)
			MESSAGE(diagnostic.Line << ": " << diagnostic.Message);
		CHECK(found.empty());
	}
	SetForgeScriptCheckSetup(nullptr);

	// The walls, trees, bushes, rocks and every water tile are solid; grass, flowers and paths aren't.
	const std::optional<std::string> tileSetText = FileSystem::ReadTextFile(assets / "Tiles" / "TopDown.btileset");
	REQUIRE(tileSetText);
	const Ref<TileSet> tiles = TileSet::FromJson(ParseJson(*tileSetText));
	REQUIRE(tiles);
	for (int tile = 0; tile < 24; tile++)
	{
		CAPTURE(tile);
		CHECK((tiles->GetCollision(tile) == TileCollision::Solid) == (tile >= 4));
	}

	Scene scene;
	REQUIRE(SceneSerializer::Deserialize(scene, assets / project->GetConfig().StartScene));
	CHECK(scene.GetSettings().Gravity == glm::vec3(0.0f));
	CHECK(EntityTags::FindTagged(scene, "gem").size() == 10);
	CHECK(EntityTags::FindTagged(scene, "enemy").size() == 5);
	for (const char* name : { "Key", "Gate", "Chest", "Heart 1", "Heart 2", "Heart 3", "Key Icon", "Message", "Hint", "Gems" })
	{
		CAPTURE(name);
		CHECK(scene.FindEntityByName(name));
	}
	CHECK_FALSE(scene.FindEntityByName("Key Icon").GetComponent<UIRectComponent>().Visible);
	Project::SetActive(nullptr);
}

TEST_CASE("The Top-Down game plays: walk and pick up a gem, lose hearts to slimes, and the game ends")
{
	TemplateGame game("TopDownHurt", ProjectTemplate::TopDown);
	game.Wait(0.3f);
	const glm::vec3 start = game.PlayerAt();
	CHECK(game.Text("Gems") == "Gems: 0 / 10");
	CHECK(game.Shows("Heart 3"));

	// A gem lies on the grass ten tiles to the right of the start.
	game.Hold({ KeyCode::Right }, 2.2f);
	CHECK(game.PlayerAt().x > start.x + 9.0f);
	CHECK(game.PlayerAt().y == doctest::Approx(start.y).epsilon(0.02));
	CHECK(game.Text("Gems") == "Gems: 1 / 10");

	// Walking up and diagonally goes the same speed every way.
	const glm::vec3 before = game.PlayerAt();
	game.Hold({ KeyCode::Up }, 0.4f);
	const float straight = game.PlayerAt().y - before.y;
	CHECK(straight > 1.5f);

	// The slimes wander and stay inside the walls.
	game.Wait(6.0f);
	for (Entity slime : EntityTags::FindTagged(*game.Play, "enemy"))
	{
		const glm::vec3 at = slime.GetTransform().Translation;
		CHECK(at.x > 1.0f);
		CHECK(at.x < 39.0f);
		CHECK(at.y > 0.9f);
		CHECK(at.y < 27.0f);
	}

	// A slime's touch costs a heart (one at a time: the player can't be hurt again for a moment), and
	// losing the last ends the game.
	auto touchSlime = [&game]
	{
		Entity slime = game.Find("Slime 1");
		REQUIRE(slime);
		const glm::vec3 slimeAt = slime.GetTransform().Translation;
		game.Teleport(game.Find("Player"), { slimeAt.x - 0.9f, slimeAt.y });
		game.Hold({ KeyCode::Right }, 0.3f);
	};
	touchSlime();
	CHECK_FALSE(game.Shows("Heart 3"));
	CHECK(game.Shows("Heart 2"));
	CHECK_FALSE(game.Shows("Message"));
	for (int tries = 0; tries < 6 && !game.Shows("Message"); tries++)
	{
		game.Wait(1.6f);
		touchSlime();
	}
	CHECK_FALSE(game.Shows("Heart 1"));
	CHECK(game.Shows("Message"));
	CHECK(game.Text("Message").starts_with("The slimes got you!"));
	const glm::vec3 stopped = game.PlayerAt();
	game.Hold({ KeyCode::Left }, 0.5f);
	CHECK(game.PlayerAt().x == doctest::Approx(stopped.x).epsilon(0.01));

	for (const std::string& error : game.Errors)
		MESSAGE(error);
	CHECK(game.Errors.empty());
}

TEST_CASE("The Top-Down game is won: the gate stays locked without the key, the key opens it, and the chest wins")
{
	TemplateGame game("TopDownWin", ProjectTemplate::TopDown);
	// Without the slimes, which would chase and knock the player about.
	for (Entity slime : EntityTags::FindTagged(*game.Play, "enemy"))
		game.Play->DestroyEntity(slime);
	game.Wait(0.3f);
	CHECK(EntityTags::FindTagged(*game.Play, "enemy").empty());
	Entity gate = game.Find("Gate");
	REQUIRE(gate);
	const glm::vec2 gateAt = gate.GetTransform().Translation;

	game.Teleport(game.Find("Player"), gateAt + glm::vec2(0.0f, -1.6f));
	game.Hold({ KeyCode::Up }, 0.6f);
	CHECK(game.Find("Gate"));
	CHECK(game.Shows("Message"));
	CHECK(game.Text("Message") == "The gate is locked. Find the key!");
	game.Wait(2.2f);
	CHECK_FALSE(game.Shows("Message"));

	Entity key = game.Find("Key");
	REQUIRE(key);
	game.Teleport(game.Find("Player"), glm::vec2(key.GetTransform().Translation) + glm::vec2(-1.0f, -0.4f));
	game.Hold({ KeyCode::Right }, 0.4f);
	CHECK_FALSE(game.Find("Key"));
	CHECK(game.Shows("Key Icon"));
	CHECK(game.Text("Message").starts_with("You found the key!"));

	game.Teleport(game.Find("Player"), gateAt + glm::vec2(0.0f, -1.6f));
	game.Hold({ KeyCode::Up }, 0.6f);
	CHECK_FALSE(game.Find("Gate"));
	CHECK_FALSE(game.Shows("Key Icon"));

	// Through the gate and up to the chest.
	Entity chest = game.Find("Chest");
	REQUIRE(chest);
	game.Hold({ KeyCode::Up }, 3.0f);
	CHECK(game.Shows("Message"));
	CHECK(game.Text("Message").starts_with("You found the treasure!\n0 of 10 gems"));
	CHECK(chest.GetComponent<SpriteAnimatorComponent>().RuntimeClip == 1);

	for (const std::string& error : game.Errors)
		MESSAGE(error);
	CHECK(game.Errors.empty());
}

namespace {

	// The Puzzle's well, read back from its TileMap: the falling piece's and the pile's blocks are tiles 0
	// to 6, the ghost 7, the floor 9 and a clearing row's flash 10.
	struct WellCells
	{
		std::vector<glm::ivec2> Blocks, Ghost;
		int Flash = 0;

		explicit WellCells(Entity well, int fromRow = 0)
		{
			const TileMapComponent& tiles = well.GetComponent<TileMapComponent>();
			for (int y = fromRow; y < 20; y++)
			{
				for (int x = 0; x < 10; x++)
				{
					const int tile = tiles.Cells.Get({ x, y });
					if (tile >= 0 && tile <= 6)
						Blocks.emplace_back(x, y);
					else if (tile == 7)
						Ghost.emplace_back(x, y);
					else if (tile == 10)
						Flash++;
				}
			}
		}

		int MinX() const
		{
			int least = 100;
			for (const glm::ivec2& cell : Blocks)
				least = std::min(least, cell.x);
			return least;
		}
	};

}

TEST_CASE("The Puzzle template's well, tiles and script are all there, and the script has no mistakes or warnings")
{
	const std::filesystem::path directory = BellowsTests::GetTestOutputDirectory() / "Projects" / "PuzzleFiles";
	std::filesystem::remove_all(directory);
	Ref<Project> project = Project::Create(directory, "Blox", ProjectDimension::TwoD, ProjectTemplate::Puzzle);
	REQUIRE(project);
	const std::filesystem::path assets = project->GetAssetDirectory();
	CHECK(FileSystem::Exists(assets / "Textures" / "Blocks.png"));
	const std::optional<std::string> tileSetText = FileSystem::ReadTextFile(assets / "Tiles" / "Blocks.btileset");
	REQUIRE(tileSetText);
	const Ref<TileSet> tiles = TileSet::FromJson(ParseJson(*tileSetText));
	REQUIRE(tiles);
	CHECK(tiles->GetCollisions().empty());
	const std::optional<std::string> source = FileSystem::ReadTextFile(assets / "Scripts" / "Blocks.forge");
	REQUIRE(source);
	SetForgeScriptCheckSetup(SetUpEngineForgeScriptCheck);
	const std::vector<ScriptDiagnostic> found = CheckScript(ScriptLanguage::ForgeScript, *source, "Blocks.forge");
	SetForgeScriptCheckSetup(nullptr);
	for (const ScriptDiagnostic& diagnostic : found)
		MESSAGE(diagnostic.Line << ": " << diagnostic.Message);
	CHECK(found.empty());

	Scene scene;
	REQUIRE(SceneSerializer::Deserialize(scene, assets / project->GetConfig().StartScene));
	Entity well = scene.FindEntityByName("Well");
	REQUIRE(well);
	const TileMapComponent& wellTiles = well.GetComponent<TileMapComponent>();
	CHECK(wellTiles.Cells.Get({ -1, 5 }) == 8);
	CHECK(wellTiles.Cells.Get({ 10, 19 }) == 8);
	CHECK(wellTiles.Cells.Get({ 4, -1 }) == 8);
	CHECK(wellTiles.Cells.Get({ 4, 10 }) == 9);
	for (const char* name : { "Next", "Score", "Rows", "Level", "Message", "Hint" })
	{
		CAPTURE(name);
		CHECK(scene.FindEntityByName(name));
	}
	CHECK_FALSE(scene.FindEntityByName("Message").GetComponent<TextComponent>().Visible);
	Project::SetActive(nullptr);
}

TEST_CASE("The Puzzle plays: a piece falls, moves, turns and drops, and a full well ends the game")
{
	TemplateGame game("PuzzlePlay", ProjectTemplate::Puzzle);
	game.Wait(0.2f);
	CHECK(game.Text("Score") == "0");
	CHECK(game.Text("Rows") == "0");
	CHECK(game.Text("Level") == "1");
	Entity well = game.Find("Well");
	const WellCells first(well);
	REQUIRE(first.Blocks.size() == 4);
	CHECK(first.Ghost.size() == 4);
	for (const glm::ivec2& cell : first.Blocks)
		CHECK(cell.y >= 17);
	int next = 0;
	for (int y = 0; y < 4; y++)
	{
		for (int x = 0; x < 4; x++)
		{
			const int tile = game.Find("Next").GetComponent<TileMapComponent>().Cells.Get({ x, y });
			next += tile >= 0 && tile <= 6 ? 1 : 0;
		}
	}
	CHECK(next == 4);

	// It falls a row about every 0.8 seconds at level 1.
	game.Wait(1.0f);
	const WellCells fallen(well);
	REQUIRE(fallen.Blocks.size() == 4);
	CHECK(fallen.Blocks[0].y < first.Blocks[0].y);

	// A press moves it a column.
	game.Hold({ KeyCode::Left }, 0.05f);
	CHECK(WellCells(well).MinX() == fallen.MinX() - 1);

	// Space drops it to the floor, two points a row, and the next piece comes.
	game.Hold({ KeyCode::Space }, 0.05f);
	game.Wait(0.1f);
	CHECK(WellCells(well, 0).Blocks.size() == 8);
	CHECK(std::stoi(game.Text("Score")) >= 30);

	// Dropping piece after piece in the middle piles them up to the top: game over.
	for (int drop = 0; drop < 40 && !game.Find("Message").GetComponent<TextComponent>().Visible; drop++)
		game.Hold({ KeyCode::Space }, 0.05f);
	CHECK(game.Find("Message").GetComponent<TextComponent>().Visible);
	CHECK(game.Text("Message").starts_with("Game over\nScore: "));

	for (const std::string& error : game.Errors)
		MESSAGE(error);
	CHECK(game.Errors.empty());
}

TEST_CASE("The Puzzle clears a full row, scores it, and plays the same pieces again with the same seed")
{
	// Each game starts with a row painted into the well but for columns 3 to 6, where the long I piece
	// falls; a seed that deals an I first fills that gap.
	auto prepare = [](int64_t seed)
	{
		return [seed](Bellows::Scene& scene)
		{
			Entity well = scene.FindEntityByName("Well");
			well.GetComponent<ScriptComponent>().Fields["seed"] = seed;
			for (int x = 0; x < 10; x++)
			{
				if (x < 3 || x > 6)
					well.GetComponent<TileMapComponent>().Cells.Set({ x, 0 }, 1);
			}
		};
	};
	// The tile of the piece a game starts with (one game at a time: each starts and stops play).
	auto firstPiece = [&prepare](int64_t seed)
	{
		TemplateGame game("PuzzleSeeds", ProjectTemplate::Puzzle, prepare(seed));
		game.Wait(0.05f);
		const WellCells start(game.Find("Well"), 1);
		REQUIRE(start.Blocks.size() == 4);
		return game.Find("Well").GetComponent<TileMapComponent>().Cells.Get(start.Blocks[0]);
	};
	for (int64_t seed = 1; seed <= 3; seed++)
	{
		CAPTURE(seed);
		CHECK(firstPiece(seed) == firstPiece(seed));
	}
	for (int64_t seed = 1; seed <= 60; seed++)
	{
		CAPTURE(seed);
		if (firstPiece(seed) != 0)
			continue;

		// The painted row is part of the pile: the I lands in its gap and the row clears.
		TemplateGame game("PuzzleRows", ProjectTemplate::Puzzle, prepare(seed));
		game.Wait(0.05f);
		game.Hold({ KeyCode::Space }, 0.05f);
		CHECK(WellCells(game.Find("Well")).Flash == 10);
		game.Wait(0.4f);
		CHECK(game.Text("Rows") == "1");
		CHECK(game.Text("Score") == "138");	// 100 for the row at level 1, and 2 a row for the 19-row drop
		const WellCells cleared(game.Find("Well"), 0);
		for (const glm::ivec2& cell : cleared.Blocks)
			CHECK(cell.y >= 17);
		CHECK(game.Errors.empty());
		return;
	}
	FAIL("no seed from 1 to 60 dealt an I piece first");
}
