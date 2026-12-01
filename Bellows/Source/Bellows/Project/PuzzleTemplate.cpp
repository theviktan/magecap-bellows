#include "bwpch.h"
#include "Bellows/Project/ProjectTemplates.h"

#include "Bellows/Project/StarterArt.h"
#include "Bellows/Scene/SceneSerializer.h"

#include <glm/glm.hpp>

#include <string>

namespace Bellows::ProjectTemplates {

	namespace {

		constexpr int c_WellWidth = 10, c_WellHeight = 20;

		constexpr const char* c_GameScript = R"forge(# Falling blocks: pieces fall into a well ten cells wide and twenty deep. Fill a row from side to
# side and it clears; let the pile reach the top and the game is over. Every ten rows the pieces fall
# faster.
# Left and right (A and D, the arrow keys or the D-pad) move the piece, Up (or W) turns it, Down (or S)
# drops it faster, and Space drops it all the way.
# The well is this entity's TileMap: the script draws the pieces into it as tiles. Blocks painted into
# the well in the editor make a pile the game starts with, for a puzzle to clear.

constant WIDTH is 10
constant HEIGHT is 20
constant GHOST is 7            # The tileset's tiles: 0 to 6 the pieces' blocks, then these
constant EMPTY is 9
constant FLASH is 10

set fall_seconds to 0.8        # Seconds a piece takes to fall a row at level 1
set speed_up to 0.85           # Each level, the time to fall a row is multiplied by this
set rows_per_level to 10
set seed to 0                  # 0 deals the pieces in a new order every game; another number, the same order every time
set next_scene to "Scenes/Main.bscene"

# The seven pieces: their cells in a box (x to the right, y up) and the point they turn around.
set _shapes to [
	{ name: "I", cells: [[0, 2], [1, 2], [2, 2], [3, 2]], pivot: [1.5, 1.5] },
	{ name: "O", cells: [[1, 1], [2, 1], [1, 2], [2, 2]], pivot: nothing },
	{ name: "T", cells: [[0, 1], [1, 1], [2, 1], [1, 2]], pivot: [1, 1] },
	{ name: "S", cells: [[0, 1], [1, 1], [1, 2], [2, 2]], pivot: [1, 1] },
	{ name: "Z", cells: [[0, 2], [1, 2], [1, 1], [2, 1]], pivot: [1, 1] },
	{ name: "J", cells: [[0, 2], [0, 1], [1, 1], [2, 1]], pivot: [1, 1] },
	{ name: "L", cells: [[2, 2], [0, 1], [1, 1], [2, 1]], pivot: [1, 1] },
]
set _points to [0, 100, 300, 500, 800]   # For clearing 0 to 4 rows at once, times the level

set _tiles to nothing
set _preview to nothing
set _board to nothing          # 0 is empty, 1 to 7 a piece's block
set _bag to []
set _kind to 0
set _next to 0
set _cells to []
set _x to 0
set _y to 0
set _score to 0
set _rows to 0
set _level to 1
set _fall_timer to 0
set _repeat_timer to 0
set _landed_at to -1
set _clearing to []
set _clear_until to 0
set _over to false

when created
	set _tiles to my get_component("TileMap")
	set _preview to find_entity("Next").get_component("TileMap")
	set _board to grid(WIDTH, HEIGHT + 4, 0)
	if seed is not 0 then
		random_seed(seed)
	end
	for y from 0 to HEIGHT - 1 do
		for x from 0 to WIDTH - 1 do
			set tile to _tiles.get_cell(x, y)
			if tile is between 0 and 6 then
				_board.put([x + 1, y + 1], tile + 1)
			end
		end
	end
	set _next to take_from_bag()
	spawn()
	show_numbers()
	draw()
end

# The pieces come in shuffled sets of all seven, so none waits too long.
function take_from_bag()
	if _bag is empty then
		set _bag to [1, 2, 3, 4, 5, 6, 7]
		shuffle _bag
	end
	return _bag.pop()
end

function block_at(x, y)
	return _board.at([x + 1, y + 1])
end

# Whether cells (from a box at x, y) are inside the well and on empty floor; above the top is fine.
function fits(cells, x, y)
	for each cell in cells do
		set cx to cell[1] + x
		set cy to cell[2] + y
		if cx is below 0 or cx is at least WIDTH or cy is below 0 then return false end
		if block_at(cx, cy) is not 0 then return false end
	end
	return true
end

function spawn()
	set _kind to _next
	set _next to take_from_bag()
	set _cells to copy(_shapes[_kind]["cells"])
	set _x to 3
	set _y to HEIGHT - 3
	set _fall_timer to 0
	set _landed_at to -1
	draw_preview()
	if not fits(_cells, _x, _y) then
		game_over()
	end
end

# A quarter turn clockwise around the piece's turning point.
function turned(cells)
	set pivot to _shapes[_kind]["pivot"]
	if pivot is nothing then return cells end
	return cells.map(function(cell) return [pivot[1] + cell[2] - pivot[2], pivot[2] - cell[1] + pivot[1]] end)
end

function try_turn()
	set cells to turned(_cells)
	# Against a wall or the pile, try it nudged sideways, then a row up.
	for each kick in [[0, 0], [-1, 0], [1, 0], [-2, 0], [2, 0], [0, 1]] do
		if fits(cells, _x + kick[1], _y + kick[2]) then
			set _cells to cells
			add kick[1] to _x
			add kick[2] to _y
			return true
		end
	end
	return false
end

function try_move(dx, dy)
	if not fits(_cells, _x + dx, _y + dy) then return false end
	add dx to _x
	add dy to _y
	return true
end

# How many rows the piece can still fall.
function drop_distance()
	set rows to 0
	while fits(_cells, _x, _y - rows - 1) do
		add 1 to rows
	end
	return rows
end

# The piece becomes part of the pile; full rows flash, then clear.
function lock()
	set above_top to false
	for each cell in _cells do
		_board.put([cell[1] + _x + 1, cell[2] + _y + 1], _kind)
		if cell[2] + _y is at least HEIGHT then set above_top to true end
	end
	if above_top then
		game_over()
		return
	end
	set full to []
	for y from 0 to HEIGHT - 1 do
		if row_is_full(y) then
			add y to full
		end
	end
	if full is empty then
		spawn()
	else
		set _clearing to full
		set _clear_until to time() + 0.25
		add _points[length(full) + 1] * _level to _score
		add length(full) to _rows
		set _level to 1 + floor(_rows / rows_per_level)
	end
	show_numbers()
end

function row_is_full(y)
	for x from 0 to WIDTH - 1 do
		if block_at(x, y) is 0 then return false end
	end
	return true
end

# Takes the flashing rows out, highest first, and lets everything above each one fall into its place.
function clear_rows()
	sort _clearing
	reverse _clearing
	for each row in _clearing do
		for y from row to HEIGHT + 2 do
			for x from 0 to WIDTH - 1 do
				_board.put([x + 1, y + 1], block_at(x, y + 1))
			end
		end
		for x from 0 to WIDTH - 1 do
			_board.put([x + 1, HEIGHT + 4], 0)
		end
	end
	set _clearing to []
	spawn()
end

function game_over()
	set _over to true
	draw()
	set message to find_entity("Message")
	set message.text to "Game over\nScore: {format_number(_score)}\nPress jump to play again"
	set message.get_component("Text").visible to true
	start play_again()
end

function play_again()
	wait 0.5 seconds
	wait until is_action_pressed("jump")
	load_scene(next_scene)
end

function show_numbers()
	set score to find_entity("Score")
	set score.text to format_number(_score)
	set rows to find_entity("Rows")
	set rows.text to text(_rows)
	set level to find_entity("Level")
	set level.text to text(_level)
end

# The well as tiles: the pile, the ghost where the piece will land, then the piece.
function draw()
	for y from 0 to HEIGHT - 1 do
		for x from 0 to WIDTH - 1 do
			set block to block_at(x, y)
			_tiles.set_cell(x, y, EMPTY if block is 0 otherwise block - 1)
		end
	end
	for each row in _clearing do
		for x from 0 to WIDTH - 1 do
			_tiles.set_cell(x, row, FLASH)
		end
	end
	if _over or _clearing is not empty then return end
	set fall to drop_distance()
	for each cell in _cells do
		if cell[2] + _y - fall is below HEIGHT then
			_tiles.set_cell(cell[1] + _x, cell[2] + _y - fall, GHOST)
		end
	end
	for each cell in _cells do
		if cell[2] + _y is below HEIGHT then
			_tiles.set_cell(cell[1] + _x, cell[2] + _y, _kind - 1)
		end
	end
end

function draw_preview()
	_preview.fill(0, 0, 3, 3, EMPTY)
	for each cell in _shapes[_next]["cells"] do
		_preview.set_cell(cell[1], cell[2], _next - 1)
	end
end

when update with delta
	if _over then return end
	if _clearing is not empty then
		if time() is at least _clear_until then
			clear_rows()
			draw()
		end
		return
	end
	set moved to false

	# Sideways: a step when the key goes down, then steps every 0.05 seconds while it's held.
	set direction to 0
	if is_action_down("move_left") then set direction to -1 end
	if is_action_down("move_right") then set direction to 1 end
	if is_action_pressed("move_left") or is_action_pressed("move_right") then
		set moved to try_move(direction, 0)
		set _repeat_timer to 0.17
	else if direction is not 0 then
		take delta from _repeat_timer
		if _repeat_timer is at most 0 then
			set moved to try_move(direction, 0)
			set _repeat_timer to 0.05
		end
	end
	if is_action_pressed("move_forward") and try_turn() then
		set moved to true
	end

	# All the way down, two points a row.
	if is_action_pressed("jump") then
		set fall to drop_distance()
		add fall * 2 to _score
		take fall from _y
		lock()
		draw()
		return
	end

	# Falling: faster while Down is held, a point a row. A landed piece waits a moment before it locks,
	# so it can still slide under an overhang.
	set seconds to fall_seconds * speed_up ^ (_level - 1)
	if is_action_down("move_back") then
		set seconds to min(seconds, 0.04)
	end
	add delta to _fall_timer
	if _fall_timer is at least seconds then
		set _fall_timer to 0
		if try_move(0, -1) then
			set moved to true
			set _landed_at to -1
			if is_action_down("move_back") then add 1 to _score end
		else if _landed_at is below 0 then
			set _landed_at to time()
		end
	end
	if _landed_at is at least 0 and not fits(_cells, _x, _y - 1) and time() - _landed_at is at least 0.5 then
		lock()
		draw()
		return
	end
	if moved then
		draw()
		show_numbers()
	end
end
)forge";

		// World-space text beside the well: white with a dark outline, its box 'width' wide, left aligned.
		Entity AddWorldText(Scene& scene, const std::string& name, const std::string& text, glm::vec2 position, float size, float width)
		{
			Entity entity = scene.CreateEntity(name);
			entity.GetTransform().Translation = { position, 0.0f };
			TextComponent& label = entity.AddComponent<TextComponent>();
			label.Text = text;
			label.Size = size;
			label.Alignment = TextAlignment::Left;
			label.BoxSize = { width, size * 1.4f };
			label.OutlineWidth = 0.06f;
			label.OutlineColor = { 0.05f, 0.04f, 0.1f, 1.0f };
			return entity;
		}

	}

	// Falling blocks, Tetris-style: a well drawn as a TileMap, the next piece, the score, rows and level
	// beside it, and one ForgeScript script that runs the whole game.
	bool WritePuzzle(const std::filesystem::path& startScene, const std::filesystem::path& assets)
	{
		const std::string tilesTexture = "Textures/Blocks.png", tileSetPath = "Tiles/Blocks.btileset";
		const std::string gameScript = "Scripts/Blocks.forge";
		Parts::WriteImage(assets, tilesTexture, StarterArt::MakeBlockTiles());
		Parts::WriteText(assets, tileSetPath, StarterArt::MakeBlockTileSet(tilesTexture).ToJson().dump(1, '\t'));
		Parts::WriteText(assets, gameScript, c_GameScript);

		Scene scene(startScene.stem().string());

		// The well: its floor and walls drawn here, the pieces by the script.
		Entity well = scene.CreateEntity("Well");
		TileMapComponent& wellTiles = well.AddComponent<TileMapComponent>();
		wellTiles.TileSetPath = tileSetPath;
		for (int y = -1; y < c_WellHeight; y++)
		{
			for (int x = -1; x <= c_WellWidth; x++)
			{
				const bool wall = x < 0 || x >= c_WellWidth || y < 0;
				wellTiles.Cells.Set({ x, y }, wall ? StarterArt::WallBlockTile : StarterArt::EmptyBlockTile);
			}
		}
		well.AddComponent<ScriptComponent>().ScriptPath = gameScript;

		// The next piece shows in a box of four by four cells to the right of the well.
		Entity next = scene.CreateEntity("Next");
		next.GetTransform().Translation = { 13.0f, 12.0f, 0.0f };
		TileMapComponent& nextTiles = next.AddComponent<TileMapComponent>();
		nextTiles.TileSetPath = tileSetPath;
		for (int y = -1; y <= 4; y++)
		{
			for (int x = -1; x <= 4; x++)
				nextTiles.Cells.Set({ x, y }, x < 0 || x > 3 || y < 0 || y > 3 ? StarterArt::WallBlockTile : StarterArt::EmptyBlockTile);
		}

		AddWorldText(scene, "Next Label", "NEXT", { 16.5f, 17.8f }, 0.8f, 6.0f);
		AddWorldText(scene, "Score Label", "SCORE", { 16.5f, 9.4f }, 0.8f, 6.0f);
		AddWorldText(scene, "Score", "0", { 16.5f, 8.2f }, 1.0f, 6.0f);
		AddWorldText(scene, "Rows Label", "ROWS", { 16.5f, 6.4f }, 0.8f, 6.0f);
		AddWorldText(scene, "Rows", "0", { 16.5f, 5.2f }, 1.0f, 6.0f);
		AddWorldText(scene, "Level Label", "LEVEL", { 16.5f, 3.4f }, 0.8f, 6.0f);
		AddWorldText(scene, "Level", "1", { 16.5f, 2.2f }, 1.0f, 6.0f);
		// Shown over the well when the game ends.
		Entity message = AddWorldText(scene, "Message", "Game over", { 5.0f, 11.0f }, 0.9f, 9.6f);
		TextComponent& messageText = message.GetComponent<TextComponent>();
		messageText.Alignment = TextAlignment::Center;
		messageText.BoxSize = { 9.6f, 5.0f };
		messageText.OutlineWidth = 0.1f;
		messageText.Visible = false;
		message.GetTransform().Translation.z = 0.1f;
		Entity hint = AddWorldText(scene, "Hint", "Left and right move, Up turns, Down drops faster, Space drops", { 8.5f, -2.0f }, 0.55f, 20.0f);
		hint.GetComponent<TextComponent>().Alignment = TextAlignment::Center;

		// A dark backdrop behind everything, wider than any window shows.
		Entity backdrop = scene.CreateEntity("Backdrop");
		backdrop.GetTransform().Translation = { 8.5f, 9.0f, -1.0f };
		backdrop.GetTransform().Scale = { 80.0f, 50.0f, 1.0f };
		SpriteRendererComponent& backdropSprite = backdrop.AddComponent<SpriteRendererComponent>();
		backdropSprite.PixelsPerUnit = 1.0f;
		backdropSprite.Color = { 0.07f, 0.08f, 0.13f, 1.0f };
		backdropSprite.OrderInLayer = -100;

		Entity camera = scene.CreateEntity("Main Camera");
		// 24 units high: the well and the hint below it, twice the art's size on a 768-pixel-high screen.
		camera.GetTransform().Translation = { 8.5f, 9.0f, 0.0f };
		camera.AddComponent<CameraComponent>().OrthographicSize = 24.0f;
		Camera2DComponent& camera2D = camera.AddComponent<Camera2DComponent>();
		camera2D.PixelPerfect = true;
		camera2D.PixelsPerUnit = 16.0f;

		return SceneSerializer::Serialize(scene, startScene);
	}

}
