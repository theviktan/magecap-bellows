#include "bwpch.h"
#include "Bellows/Project/ProjectTemplates.h"

#include "Bellows/Project/StarterArt.h"
#include "Bellows/Scene/SceneSerializer.h"
#include "Bellows/Scene/TileMapSystem.h"

#include <glm/glm.hpp>

#include <algorithm>
#include <array>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Bellows::ProjectTemplates {

	namespace {

		// The map, one character a tile, its top row first; the bottom row is y = 0. '#' is a stone wall,
		// '.' grass, ',' grass with tufts, '*' flowers, '=' a dirt path, '~' the Water terrain, 'T' a tree,
		// 'b' a bush and 'r' a rock. The rest are entities on grass (the gate on a path): 'P' the player,
		// 'g' a gem, 's' a slime, 'k' the key, 'G' the locked gate and 'C' the treasure chest.
		constexpr std::array<std::string_view, 28> c_Map = {
			"########################################",
			"#T..,....T....,..T........*....,.....T.#",
			"#..g.......*.......g...............g...#",
			"#.T...TT......,..........##########....#",
			"#......T..====......*....#........#....#",
			"#..,......=..=....T......#...C....#...T#",
			"#....*....=..=...........#........#....#",
			"#..T......=..=...........#........#....#",
			"#.........=..=.....,.....####G#####..,.#",
			"#..====...=..=..s............=.........#",
			"#..=..=...=..=...............=.......*.#",
			"#..=..=====..=====...........=.....g...#",
			"#..=....,.....~~~~~~...,.....=.......T.#",
			"#..=....T....~~~~~~~~........=..s......#",
			"#..=*.......~~~~~~~~~~.g.....=.........#",
			"#..=........~~~~~~~~~~.......=.TT..b...#",
			"#..=....g...~~~~~~~~~~.......=.T.......#",
			"#..=.........~~~~~~~~.s......=.........#",
			"#..=..T.......~~~~~~.........=....r....#",
			"#..=.........,...............=.b.......#",
			"#..=====.......*.......TTT...=....g....#",
			"#..g...=...............T.....=s........#",
			"#......=..r..T............rr.=.........#",
			"#.T....========================..k.....#",
			"#...P...,.....g.....b...........T..*...#",
			"#..........*.........T....g.......s....#",
			"#T....,.........T................,...T.#",
			"########################################",
		};
		constexpr int c_MapWidth = static_cast<int>(c_Map[0].size());
		constexpr int c_MapHeight = static_cast<int>(c_Map.size());

		constexpr const char* c_PlayerScript = R"forge(# The player: walks in every direction, bounces back when a slime touches it, and blinks for a
# moment after, when slimes can't hurt it. WASD, the arrow keys or the D-pad walk.

set speed to 5.0               # Units a second
set acceleration to 50.0       # How quickly it gets up to speed, and stops
set knockback to 7.0           # Speed it's thrown back at by a slime

set _body to nothing
set _sprite to nothing
set _stunned_until to 0
set _safe_until to 0
set _done to false

when created
	set _body to my get_component("RigidBody2D")
	set _sprite to my get_component("SpriteRenderer")
end

when update with delta
	if _done then
		set _body.velocity to vector(0, 0)
		play animation "Idle" on self
		set _sprite.visible to true
		return
	end

	# Walk: the keys give a direction, the same speed every way (diagonals too).
	set wanted to vector(0, 0)
	if is_action_down("move_left") then set wanted to wanted + vector(-1, 0) end
	if is_action_down("move_right") then set wanted to wanted + vector(1, 0) end
	if is_action_down("move_forward") then set wanted to wanted + vector(0, 1) end
	if is_action_down("move_back") then set wanted to wanted + vector(0, -1) end
	if wanted.length is above 0 then
		set wanted to wanted.normalized() * speed
	end
	# Just after a hit it's thrown back, and the keys wait.
	if time() is at least _stunned_until then
		set _body.velocity to move_toward(_body.velocity, wanted, acceleration * delta)
	end

	# Face the way it walks, and bounce along while it moves.
	if _body.velocity.x is below -0.1 then
		set _sprite.flip_x to true
	else if _body.velocity.x is above 0.1 then
		set _sprite.flip_x to false
	end
	if _body.velocity.length is above 0.5 then
		play animation "Run" on self
	else
		play animation "Idle" on self
	end
	set _sprite.visible to time() is at least _safe_until or floor(time() * 12) is even
end

when collided with other
	if _done or not other.has_tag("enemy") or time() is below _safe_until then return end
	set away to my position - other.position
	if away.length is below 0.01 then
		set away to vector(0, -1)
	end
	set _body.velocity to away.normalized() * knockback
	set _stunned_until to time() + 0.25
	set _safe_until to time() + 1.5
	shake the camera by 0.2 over 0.25 seconds
	trigger player hurt
end

when game over
	set _done to true
end

when treasure found
	set _done to true
end
)forge";

		constexpr const char* c_SlimeScript = R"forge(# A slime: wanders about, and chases the player when it comes close.

set wander_speed to 1.0        # Units a second
set chase_speed to 2.2
set sight to 4.5               # How near the player has to be for it to give chase

set _body to nothing
set _sprite to nothing
set _player to nothing
set _heading to vector(0, 0)
set _next_turn to 0
set _stopped to false

when created
	set _body to my get_component("RigidBody2D")
	set _sprite to my get_component("SpriteRenderer")
	set _player to find_entity("Player")
	pick_heading()
end

# A new way to wander, for the next second and a half to three seconds.
function pick_heading()
	set angle to radians(random() * 360)
	set _heading to vector(cos(angle), sin(angle))
	set _next_turn to time() + 1.5 + random() * 1.5
end

when physics update with delta
	if _stopped then
		set _body.velocity to vector(0, 0)
		return
	end
	set velocity to _heading * wander_speed
	set to_player to _player.position - my position if _player is not nothing otherwise vector(100, 100)
	if to_player.length is below sight then
		set velocity to to_player.normalized() * chase_speed
	else if time() is at least _next_turn then
		pick_heading()
	end
	set _body.velocity to velocity
	if abs(velocity.x) is above 0.1 then
		set _sprite.flip_x to velocity.x is below 0
	end
end

# Bumping into a wall, a tree or the water: wander off another way.
when collided with other
	if not other.has_tag("player") then
		pick_heading()
	end
end

# When the game ends, every slime stops where it is.
when game over
	set _stopped to true
end

when treasure found
	set _stopped to true
end
)forge";

		constexpr const char* c_GemScript = R"forge(# A gem: the player picks it up by touching it.

set _taken to false

when entered by other
	if _taken or not other.has_tag("player") then return end
	set _taken to true
	trigger gem collected
	destroy(self)
end
)forge";

		constexpr const char* c_KeyScript = R"forge(# The key to the gate: the player picks it up by touching it.

set _taken to false

when entered by other
	if _taken or not other.has_tag("player") then return end
	set _taken to true
	trigger key found
	destroy(self)
end
)forge";

		constexpr const char* c_GateScript = R"forge(# The gate to the treasure: locked until the player has found the key, then it opens at a touch.

set _unlocked to false

when key found
	set _unlocked to true
end

when collided with other
	if not other.has_tag("player") then return end
	if _unlocked then
		trigger gate opened
		destroy(self)
	else
		trigger gate locked
	end
end
)forge";

		constexpr const char* c_ChestScript = R"forge(# The treasure chest: it opens when the player touches it, and that wins the game.

set _opened to false

when collided with other
	if _opened or not other.has_tag("player") then return end
	set _opened to true
	play animation "Open" on self
	trigger treasure found
end
)forge";

		constexpr const char* c_GameScript = R"forge(# The game's rules and its HUD: hearts, gems, the key and messages. A slime's touch costs a heart
# (duplicate a Heart in the HUD for more, numbering it on); with none left the game is over. The
# treasure wins. Jump then plays next_scene: this map again, until there's another to name here.

set next_scene to "Scenes/Main.bscene"

set _hearts to 0
set _gems to 0
set _total to 0
set _started to 0
set _over to false
set _messages to 0

when created
	while find_entity("Heart {_hearts + 1}") is not nothing do
		add 1 to _hearts
	end
	set _total to length(everything tagged "gem")
	set _started to time()
	show_gems()
	after 6 seconds
		fade find_entity("Hint") to 0 over 1 second
	end
end

function show_gems()
	set label to find_entity("Gems")
	set label.text to "Gems: {_gems} / {_total}"
end

# Shows a message for two seconds, unless a newer one or the end of the game replaces it.
function tell(words)
	add 1 to _messages
	set mine to _messages
	set message to find_entity("Message")
	set message.text to words
	show message
	wait 2 seconds
	if _messages is mine and not _over then
		hide message
	end
end

# The end, won or lost: the message stays, and jump plays next_scene.
function finish(words)
	set _over to true
	set message to find_entity("Message")
	set message.text to words
	show message
	wait 0.5 seconds
	wait until is_action_pressed("jump")
	load_scene(next_scene)
end

when gem collected
	add 1 to _gems
	show_gems()
end

when key found
	show find_entity("Key Icon")
	tell("You found the key! Now find the gate.")
end

when gate locked
	tell("The gate is locked. Find the key!")
end

when gate opened
	hide find_entity("Key Icon")
	tell("The gate is open!")
end

when player hurt
	if _over then return end
	hide find_entity("Heart {_hearts}")
	take 1 from _hearts
	if _hearts is at most 0 then
		trigger game over
		finish("The slimes got you!\nPress jump to try again")
	end
end

when treasure found
	finish("You found the treasure!\n{_gems} of {_total} gems in {format_time(time() - _started)}\nPress jump to play again")
end
)forge";

	}

	// A map seen from above: walk about, pick up gems, keep away from the slimes, find the key, open the
	// gate and reach the treasure. ForgeScript scripts for the player, the slimes, the gems, the key, the
	// gate, the chest and the rules, and a HUD with hearts.
	bool WriteTopDown(const std::filesystem::path& startScene, const std::filesystem::path& assets)
	{
		const std::string tilesTexture = "Textures/TopDownTiles.png", tileSetPath = "Tiles/TopDown.btileset";
		const std::string playerTexture = "Textures/Player.png", playerFrames = "Sprites/Player.bspriteframes";
		const std::string slimeTexture = "Textures/Slime.png", slimeFrames = "Sprites/Slime.bspriteframes";
		const std::string gemTexture = "Textures/Gem.png", gemFrames = "Sprites/Gem.bspriteframes";
		const std::string chestTexture = "Textures/Chest.png", chestFrames = "Sprites/Chest.bspriteframes";
		const std::string keyTexture = "Textures/Key.png", gateTexture = "Textures/Gate.png";
		const std::string heartIcon = "Textures/HeartIcon.png", keyIcon = "Textures/KeyIcon.png";

		const TileSet tiles = StarterArt::MakeTopDownTileSet(tilesTexture);
		Parts::WriteImage(assets, tilesTexture, StarterArt::MakeTopDownTiles());
		Parts::WriteText(assets, tileSetPath, tiles.ToJson().dump(1, '\t'));
		Parts::WriteImage(assets, playerTexture, StarterArt::MakePlayerSheet());
		Parts::WriteText(assets, playerFrames, StarterArt::MakePlayerFrames(playerTexture, true).ToJson().dump(1, '\t'));
		Parts::WriteImage(assets, slimeTexture, StarterArt::MakeSlimeSheet());
		Parts::WriteText(assets, slimeFrames, StarterArt::MakeClip("Creep", slimeTexture, { 16, 16 }, 4.0f, { 0, 1 }).ToJson().dump(1, '\t'));
		Parts::WriteImage(assets, gemTexture, StarterArt::MakeGemSheet());
		// The glint shows for one beat in four.
		SpriteFrames gemSparkle = StarterArt::MakeClip("Sparkle", gemTexture, { 16, 16 }, 3.0f, { 0, 0, 0, 1 });
		Parts::WriteText(assets, gemFrames, gemSparkle.ToJson().dump(1, '\t'));
		Parts::WriteImage(assets, chestTexture, StarterArt::MakeChestSheet());
		SpriteFrames chest = StarterArt::MakeClip("Closed", chestTexture, { 16, 16 }, 1.0f, { 0 });
		SpriteClip open = chest.GetClips().front();
		open.Name = "Open";
		open.Frames = { { "", 1, 1.0f } };
		chest.AddClip(std::move(open));
		Parts::WriteText(assets, chestFrames, chest.ToJson().dump(1, '\t'));
		Parts::WriteImage(assets, keyTexture, StarterArt::MakeKey());
		Parts::WriteImage(assets, gateTexture, StarterArt::MakeGate());
		Parts::WriteImage(assets, heartIcon, StarterArt::ScaleUp(StarterArt::MakeHeart(), 4));
		Parts::WriteImage(assets, keyIcon, StarterArt::ScaleUp(StarterArt::MakeKey(), 4));
		const std::string playerScript = "Scripts/Player.forge", slimeScript = "Scripts/Slime.forge", gemScript = "Scripts/Gem.forge";
		const std::string keyScript = "Scripts/Key.forge", gateScript = "Scripts/Gate.forge", chestScript = "Scripts/Chest.forge";
		const std::string gameScript = "Scripts/Game.forge";
		Parts::WriteText(assets, playerScript, c_PlayerScript);
		Parts::WriteText(assets, slimeScript, c_SlimeScript);
		Parts::WriteText(assets, gemScript, c_GemScript);
		Parts::WriteText(assets, keyScript, c_KeyScript);
		Parts::WriteText(assets, gateScript, c_GateScript);
		Parts::WriteText(assets, chestScript, c_ChestScript);
		Parts::WriteText(assets, gameScript, c_GameScript);

		Scene scene(startScene.stem().string());
		// Seen from above, nothing falls.
		scene.GetSettings().Gravity = glm::vec3(0.0f);
		const UUID gemsGroup = scene.CreateGroup("Gems").ID;
		const UUID enemiesGroup = scene.CreateGroup("Enemies").ID;

		Entity map = scene.CreateEntity("Map");
		TileMapComponent& mapTiles = map.AddComponent<TileMapComponent>();
		mapTiles.TileSetPath = tileSetPath;
		std::vector<glm::ivec2> water;
		glm::vec2 playerStart(4.5f, 3.0f);
		std::vector<std::pair<char, glm::ivec2>> things;
		for (int row = 0; row < c_MapHeight; row++)
		{
			const int y = c_MapHeight - 1 - row;
			for (int x = 0; x < c_MapWidth; x++)
			{
				const glm::ivec2 cell(x, y);
				const char kind = c_Map[static_cast<size_t>(row)][static_cast<size_t>(x)];
				int tile = StarterArt::GrassFloor;
				switch (kind)
				{
					case '#': tile = StarterArt::WallTile; break;
					case ',': tile = StarterArt::TuftFloor; break;
					case '*': tile = StarterArt::FlowerFloor; break;
					case '=': case 'G': tile = StarterArt::PathFloor; break;
					case 'T': tile = StarterArt::TreeTile; break;
					case 'b': tile = StarterArt::BushTile; break;
					case 'r': tile = StarterArt::BoulderTile; break;
					case '~': water.push_back(cell); break;
					case 'P': playerStart = glm::vec2(cell) + glm::vec2(0.5f, 0.0f); break;
					default: break;
				}
				if (kind != '~')
					mapTiles.Cells.Set(cell, tile);
				if (kind == 'g' || kind == 's' || kind == 'k' || kind == 'G' || kind == 'C')
					things.emplace_back(kind, cell);
			}
		}
		TileMapSystem::PaintTerrain(mapTiles.Cells, tiles, water, 0);
		// Numbered from left to right, then bottom to top.
		std::sort(things.begin(), things.end(), [](const auto& a, const auto& b)
		{
			return a.second.x != b.second.x ? a.second.x < b.second.x : a.second.y < b.second.y;
		});

		Entity player = scene.CreateEntity("Player");
		player.GetComponent<TagComponent>().Tags.push_back("player");
		player.GetTransform().Translation = { playerStart, 0.0f };
		Parts::AddSprite(player, playerTexture, { 0.0f, 0.0f, 16.0f, 16.0f }, { 0.5f, 0.0f }, 3);
		player.AddComponent<SpriteAnimatorComponent>().FramesPath = playerFrames;
		RigidBody2DComponent& playerBody = Parts::AddBody(player, RigidBodyType::Dynamic, false);
		playerBody.FixedRotation = true;
		playerBody.Friction = 0.0f;		// It slides along walls instead of sticking to them
		// A circle around the blob's body, so it rounds corners.
		CircleCollider2DComponent& playerCollider = player.AddComponent<CircleCollider2DComponent>();
		playerCollider.Radius = 0.38f;
		playerCollider.Offset = { 0.0f, 0.42f };
		player.AddComponent<ScriptComponent>().ScriptPath = playerScript;

		int gems = 0, slimes = 0;
		for (const auto& [kind, cell] : things)
		{
			const glm::vec2 foot = glm::vec2(cell) + glm::vec2(0.5f, 0.0f);
			if (kind == 'g' || kind == 'k')
			{
				const bool isGem = kind == 'g';
				Entity item = scene.CreateEntity(isGem ? "Gem " + std::to_string(++gems) : std::string("Key"));
				if (isGem)
					item.GetComponent<TagComponent>().Tags.push_back("gem");
				item.GetTransform().Translation = { foot.x, foot.y + 0.5f, 0.0f };
				Parts::AddSprite(item, isGem ? gemTexture : keyTexture, { 0.0f, 0.0f, 16.0f, 16.0f }, { 0.5f, 0.5f }, 1);
				if (isGem)
					item.AddComponent<SpriteAnimatorComponent>().FramesPath = gemFrames;
				Parts::AddBody(item, RigidBodyType::Static, true);
				item.AddComponent<CircleCollider2DComponent>().Radius = 0.35f;
				item.AddComponent<ScriptComponent>().ScriptPath = isGem ? gemScript : keyScript;
				if (isGem)
					scene.SetEntityGroup(item, gemsGroup);
			}
			else if (kind == 's')
			{
				Entity slime = scene.CreateEntity("Slime " + std::to_string(++slimes));
				slime.GetComponent<TagComponent>().Tags.push_back("enemy");
				slime.GetTransform().Translation = { foot, 0.0f };
				Parts::AddSprite(slime, slimeTexture, { 0.0f, 0.0f, 16.0f, 16.0f }, { 0.5f, 0.0f }, 2);
				slime.AddComponent<SpriteAnimatorComponent>().FramesPath = slimeFrames;
				RigidBody2DComponent& body = Parts::AddBody(slime, RigidBodyType::Dynamic, false);
				body.FixedRotation = true;
				body.Friction = 0.0f;
				CircleCollider2DComponent& collider = slime.AddComponent<CircleCollider2DComponent>();
				collider.Radius = 0.36f;
				collider.Offset = { 0.0f, 0.36f };
				slime.AddComponent<ScriptComponent>().ScriptPath = slimeScript;
				scene.SetEntityGroup(slime, enemiesGroup);
			}
			else
			{
				// The gate fills its tile of the wall; the chest is a little smaller than its tile.
				const bool isGate = kind == 'G';
				Entity solid = scene.CreateEntity(isGate ? "Gate" : "Chest");
				solid.GetTransform().Translation = { foot, 0.0f };
				Parts::AddSprite(solid, isGate ? gateTexture : chestTexture, { 0.0f, 0.0f, 16.0f, 16.0f }, { 0.5f, 0.0f }, 1);
				if (!isGate)
					solid.AddComponent<SpriteAnimatorComponent>().FramesPath = chestFrames;
				Parts::AddBody(solid, RigidBodyType::Static, false);
				BoxCollider2DComponent& collider = solid.AddComponent<BoxCollider2DComponent>();
				collider.HalfExtents = isGate ? glm::vec2(0.5f, 0.5f) : glm::vec2(0.44f, 0.36f);
				collider.Offset = { 0.0f, isGate ? 0.5f : 0.4f };
				solid.AddComponent<ScriptComponent>().ScriptPath = isGate ? gateScript : chestScript;
			}
		}

		// The camera follows the player and stays inside the map.
		Entity camera = scene.CreateEntity("Main Camera");
		camera.GetTransform().Translation = { playerStart.x, playerStart.y + 0.5f, 0.0f };
		camera.AddComponent<CameraComponent>().OrthographicSize = 12.0f;
		Camera2DComponent& camera2D = camera.AddComponent<Camera2DComponent>();
		camera2D.PixelPerfect = true;
		camera2D.PixelsPerUnit = 16.0f;
		camera2D.Follow = player.GetUUID();
		camera2D.FollowOffset = { 0.0f, 0.5f };
		camera2D.FollowSmoothing = 0.12f;
		camera2D.UseLimits = true;
		camera2D.LimitMin = { 0.0f, 0.0f };
		camera2D.LimitMax = { static_cast<float>(c_MapWidth), static_cast<float>(c_MapHeight) };

		Entity hud = scene.CreateEntity("HUD");
		hud.AddComponent<UICanvasComponent>();
		hud.AddComponent<ScriptComponent>().ScriptPath = gameScript;
		for (int heart = 0; heart < 3; heart++)
		{
			Entity image = Parts::AddRect(scene, hud, "Heart " + std::to_string(heart + 1), { 0.0f, 0.0f }, { 0.0f, 0.0f }, { 56.0f, 56.0f },
				{ 36.0f + static_cast<float>(heart) * 64.0f, 24.0f });
			image.AddComponent<UIImageComponent>().TexturePath = heartIcon;
		}
		Parts::AddLabel(scene, hud, "Gems", "Gems: 0", 40.0f, { 0.0f, 0.0f }, { 0.0f, 0.0f }, { 400.0f, 56.0f }, { 40.0f, 92.0f }, TextAlignment::Left);
		// Shown while the player holds the key.
		Entity key = Parts::AddRect(scene, hud, "Key Icon", { 0.0f, 0.0f }, { 0.0f, 0.0f }, { 56.0f, 56.0f }, { 36.0f, 152.0f });
		key.AddComponent<UIImageComponent>().TexturePath = keyIcon;
		key.GetComponent<UIRectComponent>().Visible = false;
		// Hidden until there's something to say.
		Entity message = Parts::AddLabel(scene, hud, "Message", "You found the treasure!", 56.0f, { 0.5f, 0.4f }, { 0.5f, 0.5f },
			{ 1400.0f, 260.0f }, glm::vec2(0.0f), TextAlignment::Center);
		message.GetComponent<UIRectComponent>().Visible = false;
		Parts::AddLabel(scene, hud, "Hint", "WASD or the arrow keys to walk. Find the key, open the gate, and keep away from the slimes!",
			30.0f, { 0.5f, 1.0f }, { 0.5f, 1.0f }, { 1800.0f, 50.0f }, { 0.0f, -28.0f }, TextAlignment::Center);

		return SceneSerializer::Serialize(scene, startScene);
	}

}
