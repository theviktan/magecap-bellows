#include "bwpch.h"
#include "Bellows/Project/ProjectTemplates.h"

#include "Bellows/Core/FileSystem.h"
#include "Bellows/Project/StarterArt.h"
#include "Bellows/Scene/Entity.h"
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

		// The level, one character a tile, its top row first; the bottom row is y = 0. '#' is the Ground
		// terrain, 'S' stone and '=' a wooden plank (a one-way platform); 'f', 't' and 'r' are a flower, a
		// grass tuft and a rock. The rest are entities standing on (or, for coins, filling) their tile:
		// 'P' the player, 'o' a coin, 's' a slime, '^' spikes and 'G' the goal flag.
		constexpr std::array<std::string_view, 16> c_Level = {
			"................................................................................................",
			"................................................................................................",
			"................................................................................................",
			".................................................ooo............................................",
			".................................................===............................................",
			"................................................................................................",
			"................................................................................................",
			".............................................===.............ooo................................",
			"....................................oo..........................................oo..............",
			".................o..............oo......................................oo..........f.s.....G.t.",
			"................o.o......................===..................S....................#############",
			"...............................####........................f..S...s..t.......r.#################",
			"..P..ooo..f.t.........r..s..f..####.....t...f...s........##############....#####################",
			"################...################....##############....##############....#####################",
			"################^^^################^^^^##############^^^^##############^^^^#####################",
			"################################################################################################",
		};
		constexpr int c_LevelWidth = static_cast<int>(c_Level[0].size());
		constexpr int c_LevelHeight = static_cast<int>(c_Level.size());

		constexpr const char* c_PlayerScript = R"forge(# The player: runs, jumps and lands, and starts again from where it began when it falls onto
# spikes or walks into a slime. Landing on a slime squashes it instead.
# Left and right (A and D, the arrow keys or the D-pad) run. Space (or the A button) jumps: hold it
# to jump higher. Down and Space together drop through a wooden plank.

set run_speed to 7.0           # Units a second
set acceleration to 70.0       # How quickly it gets up to speed, and stops
set jump_speed to 14.0         # Upward speed as a jump starts
set max_fall_speed to 20.0
set coyote_time to 0.1         # A jump still works this long after running off a ledge
set jump_buffer to 0.12        # A jump pressed this long before landing happens on landing
set stomp_bounce to 10.0       # Upward speed after landing on a slime
set fall_limit to -4.0         # Below this height it starts again

set _body to nothing
set _sprite to nothing
set _start to nothing
set _last_grounded to -1
set _last_jump_press to -1
set _was_grounded to true
set _landing_until to 0
set _safe_until to 0
set _finished to false

when created
	set _body to my get_component("RigidBody2D")
	set _sprite to my get_component("SpriteRenderer")
	set _start to my position
end

# Standing on something: a short ray down from each side of its feet finds the ground, a plank or a
# slime. Moving up (jumping through a plank) never counts.
function on_ground()
	if _body.velocity.y is above 0.5 then return false end
	for each side in [-0.35, 0.35] do
		if raycast_2d(my position + vector(side, 0.25), vector(0, -1), 0.3, ignore: self) is not nothing then
			return true
		end
	end
	return false
end

function start_again()
	_body.teleport(_start)
	set _body.velocity to vector(0, 0)
	set _safe_until to time() + 1
	shake the camera by 0.25 over 0.3 seconds
end

when update with delta
	if _finished then
		set _body.velocity to vector(0, _body.velocity.y)
		play animation "Idle" on self
		return
	end

	set grounded to on_ground()
	if grounded then set _last_grounded to time() end
	if is_action_pressed("jump") then set _last_jump_press to time() end

	# Run: ease toward the speed the keys ask for.
	set wanted to 0
	if is_action_down("move_left") then take run_speed from wanted end
	if is_action_down("move_right") then add run_speed to wanted end
	set vx to move_toward(_body.velocity.x, wanted, acceleration * delta)
	set vy to _body.velocity.y

	# Jump: also just after leaving a ledge, and when it was pressed just before landing.
	set jump_waiting to time() - _last_jump_press is at most jump_buffer
	if jump_waiting and time() - _last_grounded is at most coyote_time then
		set _last_jump_press to -1
		set _last_grounded to -1
		if is_action_down("move_back") then
			drop self through platforms
		else
			set vy to jump_speed
			set grounded to false
		end
	end
	# Letting go while still rising cuts the jump short.
	if is_action_released("jump") and vy is above 0 then
		multiply vy by 0.5
	end
	set _body.velocity to vector(vx, max(vy, -max_fall_speed))

	# Face the way it runs, and pick the animation.
	if vx is below -0.1 then
		set _sprite.flip_x to true
	else if vx is above 0.1 then
		set _sprite.flip_x to false
	end
	if grounded and not _was_grounded then
		set _landing_until to time() + 0.15
	end
	set _was_grounded to grounded
	if not grounded then
		play animation ("Jump" if vy is above 0 otherwise "Fall") on self
	else if time() is below _landing_until then
		play animation "Land" on self
	else if abs(vx) is above 0.5 then
		play animation "Run" on self
	else
		play animation "Idle" on self
	end

	# Blink for a moment after starting again; it can't be hurt meanwhile.
	set _sprite.visible to time() is at least _safe_until or floor(time() * 12) is even

	if my position.y is below fall_limit then
		start_again()
	end
end

when collided with other
	if _finished or not other.has_tag("enemy") then return end
	# Feet above the slime's middle: it landed on it (or on its corner), so it's a squash.
	if my position.y is above other.position.y + 0.15 then
		trigger enemy stomped with other
		set _body.velocity to vector(_body.velocity.x, stomp_bounce)
	else if time() is at least _safe_until then
		start_again()
	end
end

when entered by other
	if not _finished and other.has_tag("hazard") and time() is at least _safe_until then
		start_again()
	end
end

when level complete
	set _finished to true
end
)forge";

		constexpr const char* c_SlimeScript = R"forge(# A slime: creeps along, turns round at walls and at the edge of a drop, and is squashed when the
# player lands on it.

set speed to 1.5               # Units a second

set _body to nothing
set _sprite to nothing
set _direction to -1           # -1 left, 1 right
set _squashed to false

when created
	set _body to my get_component("RigidBody2D")
	set _sprite to my get_component("SpriteRenderer")
end

# A wall just ahead (but not the player), or no ground under its next step.
function blocked()
	set wall to raycast_2d(my position + vector(0, 0.3), vector(_direction, 0), 0.55, ignore: self)
	if wall is not nothing and wall.entity is not nothing and not wall.entity.has_tag("player") then
		return true
	end
	return raycast_2d(my position + vector(_direction * 0.45, 0.2), vector(0, -1), 0.5, ignore: self) is nothing
end

when physics update with delta
	if _squashed then return end
	if blocked() then
		set _direction to -_direction
	end
	set _body.velocity to vector(speed * _direction, _body.velocity.y)
	set _sprite.flip_x to _direction is below 0
end

when enemy stomped with who
	if who is not self or _squashed then return end
	set _squashed to true
	untag self as "enemy"
	set _body.velocity to vector(0, 0)
	scale self to vector(1.4, 0.3, 1) over 0.12 seconds
	wait 0.12 seconds
	destroy(self)
end
)forge";

		constexpr const char* c_CoinScript = R"forge(# A coin: the player picks it up by touching it.

set _taken to false

when entered by other
	if _taken or not other.has_tag("player") then return end
	set _taken to true
	trigger coin collected
	destroy(self)
end
)forge";

		constexpr const char* c_GoalScript = R"forge(# The goal flag: the player touching it finishes the level.

set _reached to false

when entered by other
	if _reached or not other.has_tag("player") then return end
	set _reached to true
	trigger level complete
end
)forge";

		constexpr const char* c_GameScript = R"forge(# The game's rules and its HUD: counts the coins picked up, shows a hint for the first few seconds,
# and when the level is done says how it went. Jump then plays next_scene: this level again, until
# there's another level to name here.

set next_scene to "Scenes/Main.bscene"

set _coins to 0
set _total to 0
set _started to 0

when created
	set _total to length(everything tagged "coin")
	set _started to time()
	show_coins()
	after 6 seconds
		fade find_entity("Hint") to 0 over 1 second
	end
end

function show_coins()
	set label to find_entity("Coins")
	set label.text to "Coins: {_coins} / {_total}"
end

when coin collected
	add 1 to _coins
	show_coins()
end

when level complete
	set message to find_entity("Message")
	set message.text to "Level complete!\n{_coins} of {_total} coins in {format_time(time() - _started)}\nPress jump to play again"
	show message
	wait 0.5 seconds
	wait until is_action_pressed("jump")
	load_scene(next_scene)
end
)forge";

		// Writes a text or image asset; a failure only costs that asset, so it's a warning.
		bool WriteAsset(const std::filesystem::path& assets, const std::string& path, std::string_view text)
		{
			if (FileSystem::WriteTextFile(assets / path, std::string(text)))
				return true;
			BW_CORE_WARN("Could not write the Platformer template's '{}'", path);
			return false;
		}

		bool WriteImage(const std::filesystem::path& assets, const std::string& path, const Image& image)
		{
			if (image.SavePNG(assets / path))
				return true;
			BW_CORE_WARN("Could not write the Platformer template's '{}'", path);
			return false;
		}

		// A pixel-art sprite at 16 pixels per unit showing 'region' of 'texture' (all of it when its size is 0).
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

		// Screen text in the HUD canvas: white with a dark outline, so it reads over the sky and the ground.
		Entity AddLabel(Scene& scene, Entity canvas, const std::string& name, const std::string& text, float size,
			glm::vec2 anchor, glm::vec2 pivot, glm::vec2 boxSize, glm::vec2 offset, TextAlignment alignment)
		{
			Entity label = scene.CreateChildEntity(canvas, name);
			UIRectComponent& rect = label.AddComponent<UIRectComponent>();
			rect.AnchorMin = anchor;
			rect.AnchorMax = anchor;
			rect.Pivot = pivot;
			rect.OffsetMin = offset - pivot * boxSize;
			rect.OffsetMax = rect.OffsetMin + boxSize;
			rect.Interactable = false;
			TextComponent& textComponent = label.AddComponent<TextComponent>();
			textComponent.Text = text;
			textComponent.Size = size;
			textComponent.Alignment = alignment;
			textComponent.OutlineWidth = 0.08f;
			textComponent.OutlineColor = { 0.08f, 0.06f, 0.12f, 1.0f };
			return label;
		}

	}

	// A side-on level to run and jump through: the starter's tiles, coins to pick up, slimes to squash,
	// spikes to avoid and a flag to reach, with ForgeScript scripts for the player, the slimes, the coins,
	// the flag and the rules, and a HUD.
	bool WritePlatformer(const std::filesystem::path& startScene, const std::filesystem::path& assets)
	{
		const std::string tilesTexture = "Textures/Tiles.png", tileSetPath = "Tiles/Platformer.btileset";
		const std::string playerTexture = "Textures/Player.png", playerFrames = "Sprites/Player.bspriteframes";
		const std::string coinTexture = "Textures/Coin.png", coinFrames = "Sprites/Coin.bspriteframes";
		const std::string slimeTexture = "Textures/Slime.png", slimeFrames = "Sprites/Slime.bspriteframes";
		const std::string flagTexture = "Textures/Flag.png", flagFrames = "Sprites/Flag.bspriteframes";
		const std::string spikesTexture = "Textures/Spikes.png", skyTexture = "Textures/Sky.png";

		const TileSet tiles = StarterArt::MakeTileSet(tilesTexture);
		WriteImage(assets, tilesTexture, StarterArt::MakeTiles());
		WriteAsset(assets, tileSetPath, tiles.ToJson().dump(1, '\t'));
		WriteImage(assets, playerTexture, StarterArt::MakePlayerSheet());
		WriteAsset(assets, playerFrames, StarterArt::MakePlayerFrames(playerTexture, true).ToJson().dump(1, '\t'));
		WriteImage(assets, coinTexture, StarterArt::MakeCoinSheet());
		WriteAsset(assets, coinFrames, StarterArt::MakeClip("Spin", coinTexture, { 16, 16 }, 8.0f, { 0, 1, 2, 3 }).ToJson().dump(1, '\t'));
		WriteImage(assets, slimeTexture, StarterArt::MakeSlimeSheet());
		WriteAsset(assets, slimeFrames, StarterArt::MakeClip("Creep", slimeTexture, { 16, 16 }, 4.0f, { 0, 1 }).ToJson().dump(1, '\t'));
		WriteImage(assets, flagTexture, StarterArt::MakeFlagSheet());
		WriteAsset(assets, flagFrames, StarterArt::MakeClip("Wave", flagTexture, { 16, 32 }, 4.0f, { 0, 1 }).ToJson().dump(1, '\t'));
		WriteImage(assets, spikesTexture, StarterArt::MakeSpikes());
		WriteImage(assets, skyTexture, StarterArt::MakeSky());
		const std::string playerScript = "Scripts/Player.forge", slimeScript = "Scripts/Slime.forge", coinScript = "Scripts/Coin.forge";
		const std::string goalScript = "Scripts/Goal.forge", gameScript = "Scripts/Game.forge";
		WriteAsset(assets, playerScript, c_PlayerScript);
		WriteAsset(assets, slimeScript, c_SlimeScript);
		WriteAsset(assets, coinScript, c_CoinScript);
		WriteAsset(assets, goalScript, c_GoalScript);
		WriteAsset(assets, gameScript, c_GameScript);

		Scene scene(startScene.stem().string());
		const UUID coinsGroup = scene.CreateGroup("Coins").ID;
		const UUID enemiesGroup = scene.CreateGroup("Enemies").ID;
		const UUID hazardsGroup = scene.CreateGroup("Hazards").ID;

		// The tiles: the Ground terrain painted as one stroke, so its edges and corners join up.
		Entity level = scene.CreateEntity("Level");
		TileMapComponent& levelTiles = level.AddComponent<TileMapComponent>();
		levelTiles.TileSetPath = tileSetPath;
		std::vector<glm::ivec2> ground;
		glm::vec2 playerStart(2.5f, 3.0f);
		std::vector<std::pair<char, glm::ivec2>> things;
		for (int row = 0; row < c_LevelHeight; row++)
		{
			const int y = c_LevelHeight - 1 - row;
			for (int x = 0; x < c_LevelWidth; x++)
			{
				const glm::ivec2 cell(x, y);
				switch (c_Level[static_cast<size_t>(row)][static_cast<size_t>(x)])
				{
					case '#': ground.push_back(cell); break;
					case 'S': levelTiles.Cells.Set(cell, StarterArt::StoneTile); break;
					case '=': levelTiles.Cells.Set(cell, StarterArt::PlankTile); break;
					case 'f': levelTiles.Cells.Set(cell, StarterArt::FlowerTile); break;
					case 't': levelTiles.Cells.Set(cell, StarterArt::TuftTile); break;
					case 'r': levelTiles.Cells.Set(cell, StarterArt::RockTile); break;
					case 'P': playerStart = glm::vec2(cell) + glm::vec2(0.5f, 0.0f); break;
					case 'o': case 's': case '^': case 'G': things.emplace_back(c_Level[static_cast<size_t>(row)][static_cast<size_t>(x)], cell); break;
					default: break;
				}
			}
		}
		TileMapSystem::PaintTerrain(levelTiles.Cells, tiles, ground, 0);
		// Numbered from left to right, the way the player meets them.
		std::sort(things.begin(), things.end(), [](const auto& a, const auto& b)
		{
			return a.second.x != b.second.x ? a.second.x < b.second.x : a.second.y < b.second.y;
		});

		// Invisible walls at both ends keep the player in the level.
		for (const auto& [name, x] : { std::pair("Left Wall", -0.5f), std::pair("Right Wall", static_cast<float>(c_LevelWidth) + 0.5f) })
		{
			Entity wall = scene.CreateEntity(name);
			wall.GetTransform().Translation = { x, static_cast<float>(c_LevelHeight), 0.0f };
			AddBody(wall, RigidBodyType::Static, false);
			wall.AddComponent<BoxCollider2DComponent>().HalfExtents = { 0.5f, static_cast<float>(c_LevelHeight) * 2.0f };
		}

		Entity player = scene.CreateEntity("Player");
		player.GetComponent<TagComponent>().Tags.push_back("player");
		player.GetTransform().Translation = { playerStart, 0.0f };
		AddSprite(player, playerTexture, { 0.0f, 0.0f, 16.0f, 16.0f }, { 0.5f, 0.0f }, 3);
		player.AddComponent<SpriteAnimatorComponent>().FramesPath = playerFrames;	// Idle, its first clip, plays
		RigidBody2DComponent& playerBody = AddBody(player, RigidBodyType::Dynamic, false);
		playerBody.FixedRotation = true;
		playerBody.GravityScale = 3.0f;
		playerBody.Friction = 0.0f;		// It would stick to walls it runs into
		playerBody.ContinuousCollision = true;
		// Around the blob's pixels: columns 1 to 14 and rows 3 to 14 of 16 (from the top).
		BoxCollider2DComponent& playerCollider = player.AddComponent<BoxCollider2DComponent>();
		playerCollider.HalfExtents = { 7.0f / 16.0f, 6.0f / 16.0f };
		playerCollider.Offset = { 0.0f, 7.0f / 16.0f };
		player.AddComponent<ScriptComponent>().ScriptPath = playerScript;

		int coins = 0, slimes = 0, spikes = 0;
		for (const auto& [kind, cell] : things)
		{
			const glm::vec2 foot = glm::vec2(cell) + glm::vec2(0.5f, 0.0f);
			if (kind == 'o')
			{
				Entity coin = scene.CreateEntity("Coin " + std::to_string(++coins));
				coin.GetComponent<TagComponent>().Tags.push_back("coin");
				coin.GetTransform().Translation = { foot.x, foot.y + 0.5f, 0.0f };
				AddSprite(coin, coinTexture, { 0.0f, 0.0f, 16.0f, 16.0f }, { 0.5f, 0.5f }, 1);
				coin.AddComponent<SpriteAnimatorComponent>().FramesPath = coinFrames;
				AddBody(coin, RigidBodyType::Static, true);
				coin.AddComponent<CircleCollider2DComponent>().Radius = 0.35f;
				coin.AddComponent<ScriptComponent>().ScriptPath = coinScript;
				scene.SetEntityGroup(coin, coinsGroup);
			}
			else if (kind == 's')
			{
				Entity slime = scene.CreateEntity("Slime " + std::to_string(++slimes));
				slime.GetComponent<TagComponent>().Tags.push_back("enemy");
				slime.GetTransform().Translation = { foot, 0.0f };
				AddSprite(slime, slimeTexture, { 0.0f, 0.0f, 16.0f, 16.0f }, { 0.5f, 0.0f }, 2);
				slime.AddComponent<SpriteAnimatorComponent>().FramesPath = slimeFrames;
				RigidBody2DComponent& body = AddBody(slime, RigidBodyType::Dynamic, false);
				body.FixedRotation = true;
				body.GravityScale = 3.0f;
				body.Friction = 0.0f;
				BoxCollider2DComponent& collider = slime.AddComponent<BoxCollider2DComponent>();
				collider.HalfExtents = { 6.0f / 16.0f, 4.5f / 16.0f };
				collider.Offset = { 0.0f, 4.5f / 16.0f };
				slime.AddComponent<ScriptComponent>().ScriptPath = slimeScript;
				scene.SetEntityGroup(slime, enemiesGroup);
			}
			else if (kind == '^')
			{
				Entity spike = scene.CreateEntity("Spikes " + std::to_string(++spikes));
				spike.GetComponent<TagComponent>().Tags.push_back("hazard");
				spike.GetTransform().Translation = { foot, 0.0f };
				AddSprite(spike, spikesTexture, glm::vec4(0.0f), { 0.5f, 0.0f }, 1);
				AddBody(spike, RigidBodyType::Static, true);
				BoxCollider2DComponent& collider = spike.AddComponent<BoxCollider2DComponent>();
				collider.HalfExtents = { 0.45f, 0.2f };
				collider.Offset = { 0.0f, 0.2f };
				scene.SetEntityGroup(spike, hazardsGroup);
			}
			else if (kind == 'G')
			{
				// The pole stands in the middle of its tile: it's 4 pixels in from the image's left.
				Entity goal = scene.CreateEntity("Goal");
				goal.GetTransform().Translation = { foot, 0.0f };
				AddSprite(goal, flagTexture, { 0.0f, 0.0f, 16.0f, 32.0f }, { 4.0f / 16.0f, 0.0f }, 1);
				goal.AddComponent<SpriteAnimatorComponent>().FramesPath = flagFrames;
				// Its trigger reaches high above it, like a finish line, so jumping over the flag still counts.
				AddBody(goal, RigidBodyType::Static, true);
				BoxCollider2DComponent& collider = goal.AddComponent<BoxCollider2DComponent>();
				collider.HalfExtents = { 0.5f, 5.0f };
				collider.Offset = { 0.25f, 5.0f };
				goal.AddComponent<ScriptComponent>().ScriptPath = goalScript;
			}
		}

		// The camera follows the player, a little above it, and stays inside the level; the sky moves with it.
		Entity camera = scene.CreateEntity("Main Camera");
		camera.GetTransform().Translation = { playerStart.x, playerStart.y + 1.5f, 0.0f };
		camera.AddComponent<CameraComponent>().OrthographicSize = 12.0f;
		Camera2DComponent& camera2D = camera.AddComponent<Camera2DComponent>();
		camera2D.PixelPerfect = true;
		camera2D.PixelsPerUnit = 16.0f;
		camera2D.Follow = player.GetUUID();
		camera2D.FollowOffset = { 0.0f, 1.5f };
		camera2D.FollowSmoothing = 0.12f;
		camera2D.UseLimits = true;
		camera2D.LimitMin = { 0.0f, 0.0f };
		camera2D.LimitMax = { static_cast<float>(c_LevelWidth), static_cast<float>(c_LevelHeight) + 2.0f };
		Entity sky = scene.CreateChildEntity(camera, "Sky");
		sky.GetTransform().Translation = { 0.0f, 0.0f, -1.0f };
		sky.GetTransform().Scale = { 50.0f, 1.0f, 1.0f };
		SpriteRendererComponent& skySprite = sky.AddComponent<SpriteRendererComponent>();
		skySprite.TexturePath = skyTexture;
		skySprite.PixelsPerUnit = 1.5f;		// 64 pixels: about 43 units, more than any window shows
		skySprite.OrderInLayer = -100;

		Entity hud = scene.CreateEntity("HUD");
		hud.AddComponent<UICanvasComponent>();
		hud.AddComponent<ScriptComponent>().ScriptPath = gameScript;
		AddLabel(scene, hud, "Coins", "Coins: 0", 44.0f, { 0.0f, 0.0f }, { 0.0f, 0.0f }, { 520.0f, 64.0f }, { 40.0f, 28.0f }, TextAlignment::Left);
		// Hidden until the level is done.
		Entity message = AddLabel(scene, hud, "Message", "Level complete!", 60.0f, { 0.5f, 0.42f }, { 0.5f, 0.5f }, { 1400.0f, 260.0f },
			glm::vec2(0.0f), TextAlignment::Center);
		message.GetComponent<UIRectComponent>().Visible = false;
		AddLabel(scene, hud, "Hint", "Left and right to run, Space to jump (hold it to go higher), Down and Space to drop through a plank",
			30.0f, { 0.5f, 1.0f }, { 0.5f, 1.0f }, { 1800.0f, 50.0f }, { 0.0f, -28.0f }, TextAlignment::Center);

		return SceneSerializer::Serialize(scene, startScene);
	}

}
