#pragma once

#include "Bellows/Renderer/Image.h"
#include "Bellows/Scene/SpriteFrames.h"
#include "Bellows/Scene/TileSet.h"

#include <glm/glm.hpp>

#include <initializer_list>
#include <string>

namespace Bellows {

	// The original pixel art new 2D projects start with, drawn in code so every project gets the same
	// files without shipping images: the starter tileset, the player and the platformer's props.
	namespace StarterArt {

		// The tileset's tiles: 16 x 16 pixels, four across and seven down. The top row is solid: grass on
		// dirt, dirt, stone, bricks; a wooden plank, a one-way platform; then decoration: a flower, a grass
		// tuft, a rock. 8 to 23 are the Ground terrain, solid: dirt with grass on top where nothing joins
		// above, a darker rim on the other open sides and rounded outer corners; tile 8 + the sides it
		// joins (N 1, E 2, S 4, W 8). 24 and 25 are the flower leaning right and left, its sway's frames.
		enum Tile : int { GrassTile = 0, DirtTile, StoneTile, BrickTile, PlankTile, FlowerTile, TuftTile, RockTile,
			GroundTerrainTiles = 8, FlowerRightTile = 24, FlowerLeftTile = 25 };
		constexpr int SolidTiles = 4;	// Tiles 0 to 3

		Image MakeTiles();
		// The tileset over MakeTiles' image at 'texturePath': each tile's collision, the Ground terrain
		// (painting it picks the tile that fits each cell's neighbors) and the flower's sway.
		TileSet MakeTileSet(const std::string& texturePath);

		// The player, an orange blob: four 16 x 16 cells side by side (at rest, squashed, stretched,
		// blinking), its feet at the bottom of each.
		Image MakePlayerSheet();
		// Its clips over the sheet at 'sheet': Idle (it breathes and blinks); with 'moves', also Run (it
		// bounces), Jump (stretched), Fall and Land (a squash that doesn't loop).
		SpriteFrames MakePlayerFrames(const std::string& sheet, bool moves);

		// The platformer's props, each a row of 16 x 16 cells (the flag's are 16 x 32).
		Image MakeCoinSheet();		// A gold coin turning: four cells
		Image MakeFlagSheet();		// The goal: a red flag on a pole, two cells of it waving
		Image MakeSpikes();			// One cell: two steel spikes along its bottom
		Image MakeSlimeSheet();		// A green slime: two cells of it creeping (tall, then squashed)
		// A sky to stand behind a level: 4 x 64 pixels, blue at the top fading to pale at the bottom.
		Image MakeSky();
		// A frames set of one looping clip: its name, its sheet, the sheet's cell size, its rate and its
		// cells in order.
		SpriteFrames MakeClip(const std::string& name, const std::string& sheet, glm::ivec2 cellSize, float fps,
			std::initializer_list<int> cells);

		// The top-down tileset: 16 x 16 tiles seen from above, four across and six down. 0 grass, 1 grass with
		// tufts, 2 grass with flowers, 3 a dirt path; 4 a stone wall, 5 a tree, 6 a berry bush and 7 a rock,
		// all solid; 8 to 23 the Water terrain, solid: water with a sandy shore on the sides that don't
		// join more water, tile 8 + the sides it joins (N 1, E 2, S 4, W 8).
		enum TopDownTile : int { GrassFloor = 0, TuftFloor, FlowerFloor, PathFloor, WallTile, TreeTile, BushTile, BoulderTile,
			WaterTerrainTiles = 8 };
		Image MakeTopDownTiles();
		TileSet MakeTopDownTileSet(const std::string& texturePath);

		// The top-down game's props, 16 x 16 cells.
		Image MakeGemSheet();		// A blue gem: two cells, the second with a glint
		Image MakeKey();			// A gold key
		Image MakeGate();			// A locked wooden gate
		Image MakeChestSheet();		// A treasure chest: closed, then open and full of gold
		Image MakeHeart();			// A red heart, for a HUD
		// Each pixel as a 'factor' x 'factor' block: pixel art made big enough for the UI, which isn't
		// drawn with Nearest filtering.
		Image ScaleUp(const Image& image, int factor);

		// The falling-blocks tileset: 16 x 16 tiles, four across and three down. 0 to 6 are the pieces'
		// bevelled blocks (cyan, yellow, purple, green, red, blue, orange), 7 the ghost that shows where
		// the piece will land, 8 the well's walls, 9 its empty floor and 10 a white block for rows that clear.
		// Nothing collides: the game is all script.
		enum BlockTile : int { LastBlockTile = 6, GhostBlockTile = 7, WallBlockTile = 8, EmptyBlockTile = 9, FlashBlockTile = 10 };
		Image MakeBlockTiles();
		TileSet MakeBlockTileSet(const std::string& texturePath);

	}

}
