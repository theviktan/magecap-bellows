#include <doctest/doctest.h>

#include "Bellows/Scene/Components.h"
#include "Bellows/Scene/TileCells.h"
#include "Bellows/Scene/TileMapSystem.h"
#include "Bellows/Scene/TileSet.h"

#include <bit>
#include <cmath>
#include <map>
#include <set>
#include <vector>

using namespace Bellows;

namespace {

	// A tileset whose terrain "Ground" has one tile for every set of neighbors its mode tells apart:
	// tile = 100 + the joins, so a test reads a cell's joins straight from its tile.
	TileSet MakeTerrainSet(TerrainMode mode)
	{
		TileSet tiles;
		TileTerrain ground;
		ground.Name = "Ground";
		ground.Mode = mode;
		REQUIRE(tiles.AddTerrain(ground));
		for (int bits = 0; bits < 256; bits++)
		{
			const uint8_t normalized = TileTerrain::Normalized(static_cast<uint8_t>(bits), mode);
			tiles.SetTerrainBits(100 + normalized, { 0, normalized });
		}
		return tiles;
	}

	uint8_t JoinsAt(const TileCells& cells, glm::ivec2 cell)
	{
		return static_cast<uint8_t>(cells.Get(cell) - 100);
	}

	std::vector<glm::ivec2> Block(glm::ivec2 min, glm::ivec2 max)
	{
		std::vector<glm::ivec2> cells;
		for (int y = min.y; y <= max.y; y++)
		{
			for (int x = min.x; x <= max.x; x++)
				cells.emplace_back(x, y);
		}
		return cells;
	}

}

TEST_CASE("Terrain joins: neighbor bits, their names, and what each mode counts")
{
	using namespace TerrainBits;
	CHECK(FromOffset({ 0, 1 }) == N);
	CHECK(FromOffset({ 1, -1 }) == SE);
	CHECK(FromOffset({ -1, 1 }) == NW);
	CHECK(FromOffset({ 0, 0 }) == 0);
	CHECK(std::string(ToString(SW)) == "SW");
	CHECK(FromString("E") == E);
	CHECK_FALSE(FromString("Up"));
	CHECK_FALSE(TerrainModeFromString("Corners"));
	CHECK(TerrainModeFromString("Sides") == TerrainMode::Sides);

	CHECK(TileTerrain::Normalized(0xFF, TerrainMode::Sides) == Sides);
	CHECK(TileTerrain::Normalized(0xFF, TerrainMode::CornersAndSides) == 0xFF);
	// A corner counts only between two joined sides.
	CHECK(TileTerrain::Normalized(N | NE, TerrainMode::CornersAndSides) == N);
	CHECK(TileTerrain::Normalized(N | E | NE | SW, TerrainMode::CornersAndSides) == (N | E | NE));

	// Every case a mode tells apart: 16 for sides, the 47 of a blob set for corners and sides.
	std::set<uint8_t> sides, blob;
	for (int bits = 0; bits < 256; bits++)
	{
		sides.insert(TileTerrain::Normalized(static_cast<uint8_t>(bits), TerrainMode::Sides));
		blob.insert(TileTerrain::Normalized(static_cast<uint8_t>(bits), TerrainMode::CornersAndSides));
	}
	CHECK(sides.size() == 16);
	CHECK(blob.size() == 47);
}

TEST_CASE("A tileset's terrains have unique names, and removing one takes its tiles out and moves the rest up")
{
	TileSet tiles;
	TileTerrain grass;
	grass.Name = "Grass";
	REQUIRE(tiles.AddTerrain(grass));
	TileTerrain water;
	water.Name = "Water";
	water.Mode = TerrainMode::Sides;
	water.Color = { 2.0f, -1.0f, 0.5f };
	REQUIRE(tiles.AddTerrain(water));
	CHECK(tiles.GetTerrains()[1].Color == glm::vec3(1.0f, 0.0f, 0.5f));	// Held to 0 to 1
	CHECK_FALSE(tiles.AddTerrain(grass));
	TileTerrain unnamed;
	CHECK_FALSE(tiles.AddTerrain(unnamed));
	CHECK(tiles.MakeUniqueTerrainName("Grass") == "Grass 2");
	water.Name = "Grass";
	CHECK_FALSE(tiles.SetTerrain(1, water));

	tiles.SetTerrainBits(3, { 0, TerrainBits::N });
	tiles.SetTerrainBits(4, { 1, TerrainBits::S });
	tiles.SetTerrainBits(5, { 7, TerrainBits::S });		// No such terrain: no terrain
	tiles.SetTerrainBits(-1, { 0, 0 });
	CHECK(tiles.GetAllTerrainBits().size() == 2);
	const uint64_t version = tiles.GetVersion();
	tiles.SetTerrainBits(3, { 0, TerrainBits::N });		// The same: nothing changes
	CHECK(tiles.GetVersion() == version);

	tiles.RemoveTerrain(0);
	CHECK(tiles.GetTerrains().size() == 1);
	CHECK(tiles.GetTerrainBits(3).Terrain == -1);
	CHECK(tiles.GetTerrainBits(4) == TileTerrainBits { 0, TerrainBits::S });

	for (size_t index = tiles.GetTerrains().size(); index < TileSet::MaxTerrains; index++)
	{
		TileTerrain more;
		more.Name = tiles.MakeUniqueTerrainName("More");
		REQUIRE(tiles.AddTerrain(more));
	}
	TileTerrain tooMany;
	tooMany.Name = "Too many";
	CHECK_FALSE(tiles.AddTerrain(tooMany));
}

TEST_CASE("An animated tile shows its frames in turn on the tile clock")
{
	TileSet tiles;
	tiles.SetAnimation(4, { { 4, 5, 6, -2, TileSet::MaxTiles }, 1e9f });
	const TileAnimation* animation = tiles.GetAnimation(4);
	REQUIRE(animation);
	CHECK(animation->Frames == std::vector<int> { 4, 5, 6 });		// Out-of-range frames left out
	CHECK(animation->Fps == TileAnimation::MaxFps);
	tiles.SetAnimation(4, { { 4, 5, 6 }, 2.0f });
	CHECK(tiles.GetShownTile(4, 0.0) == 4);
	CHECK(tiles.GetShownTile(4, 0.49) == 4);
	CHECK(tiles.GetShownTile(4, 0.5) == 5);
	CHECK(tiles.GetShownTile(4, 1.2) == 6);
	CHECK(tiles.GetShownTile(4, 1.6) == 4);				// Round again
	CHECK(tiles.GetShownTile(4, 3600.0 * 24.0 * 365.0 + 0.6) == 5);
	CHECK(tiles.GetShownTile(4, NAN) == 4);
	CHECK(tiles.GetShownTile(9, 2.0) == 9);				// Not animated
	tiles.SetAnimation(4, {});
	CHECK_FALSE(tiles.GetAnimation(4));
}

TEST_CASE("A tileset's terrains, joins and animations are saved and read, and damaged entries are reported")
{
	TileSet tiles = MakeTerrainSet(TerrainMode::Sides);
	tiles.SetCollision(100, TileCollision::Solid);
	tiles.SetAnimation(7, { { 7, 8 }, 4.0f });
	const Json json = tiles.ToJson();
	CHECK(json["Terrains"][0]["Mode"] == "Sides");
	{
		JsonReadIssues issues;
		const Ref<TileSet> read = TileSet::FromJson(json);
		REQUIRE(read);
		CHECK(issues.IsEmpty());
		CHECK(read->GetTerrains() == tiles.GetTerrains());
		CHECK(read->GetAllTerrainBits() == tiles.GetAllTerrainBits());
		CHECK(read->GetAnimations() == tiles.GetAnimations());
		CHECK(read->GetCollision(100) == TileCollision::Solid);
	}

	// A tile entry from before terrains (collision only) still reads.
	Json old = Json::parse(R"({"Texture":"T.png","Tiles":[{"Tile":2,"Collision":"Solid"}]})");
	CHECK(TileSet::FromJson(old)->GetCollision(2) == TileCollision::Solid);

	Json damaged = json;
	damaged["Terrains"].push_back({ { "Name", "Ground" } });					// Taken
	damaged["Terrains"].push_back({ { "Name", "Lava" }, { "Mode", "Wavy" } });	// No such mode
	damaged["Tiles"].push_back({ { "Tile", 3 }, { "Terrain", "Sky" } });		// No such terrain
	damaged["Tiles"].push_back({ { "Tile", 4 }, { "Terrain", "Ground" }, { "Joins", { "N", "Up" } } });
	damaged["Tiles"].push_back({ { "Tile", 5 }, { "Animation", { { "Frames", { 1, -1 } } } } });
	damaged["Tiles"].push_back({ { "Tile", 6 }, { "Animation", { { "Frames", Json::array() } } } });
	JsonReadIssues issues;
	const Ref<TileSet> read = TileSet::FromJson(damaged);
	REQUIRE(read);
	CHECK(issues.GetIssues().size() == 6);
	CHECK(read->GetTerrains().size() == 1);
	CHECK(read->GetTerrainBits(3).Terrain == -1);
	CHECK(read->GetTerrainBits(4).Terrain == -1);
	CHECK_FALSE(read->GetAnimation(5));
	CHECK(read->GetAnimation(7));
}

TEST_CASE("A terrain tile is picked by its neighbors: an exact fit, else the closest, and variants by the cell")
{
	TileSet tiles;
	TileTerrain ground;
	ground.Name = "Ground";
	ground.Mode = TerrainMode::Sides;
	REQUIRE(tiles.AddTerrain(ground));
	using namespace TerrainBits;
	tiles.SetTerrainBits(1, { 0, 0 });
	tiles.SetTerrainBits(2, { 0, N | S });
	tiles.SetTerrainBits(3, { 0, N | E | S | W });
	tiles.SetTerrainBits(4, { 0, N | E | S | W });	// A variant of 3
	CHECK(TileMapSystem::PickTerrainTile(tiles, 0, N | S, { 0, 0 }) == 2);
	CHECK(TileMapSystem::PickTerrainTile(tiles, 0, N | S | NE, { 0, 0 }) == 2);	// Corners don't count in Sides
	// N alone: no joins and N | S are each one side off, so either may come up.
	const int closest = TileMapSystem::PickTerrainTile(tiles, 0, N, { 0, 0 });
	CHECK((closest == 1 || closest == 2));
	CHECK(TileMapSystem::PickTerrainTile(tiles, 0, N | E | S, { 0, 0 }) != 1);
	// Both variants come up across cells, and a cell always picks the same one.
	std::set<int> picked;
	for (int x = 0; x < 32; x++)
	{
		const int tile = TileMapSystem::PickTerrainTile(tiles, 0, Sides, { x, 0 });
		CHECK(tile == TileMapSystem::PickTerrainTile(tiles, 0, Sides, { x, 0 }));
		picked.insert(tile);
	}
	CHECK(picked == std::set<int> { 3, 4 });
	CHECK(TileMapSystem::PickTerrainTile(tiles, 1, 0, { 0, 0 }) == -1);
	TileTerrain empty;
	empty.Name = "Empty";
	REQUIRE(tiles.AddTerrain(empty));
	CHECK(TileMapSystem::PickTerrainTile(tiles, 1, 0, { 0, 0 }) == -1);
}

TEST_CASE("Painting a terrain picks the tiles of the cells and their neighbors so they fit (sides)")
{
	using namespace TerrainBits;
	TileSet tiles = MakeTerrainSet(TerrainMode::Sides);
	TileCells cells;
	const std::vector<glm::ivec2> one = { { 0, 0 } };
	CHECK(TileMapSystem::PaintTerrain(cells, tiles, one, 0) == 1);
	CHECK(JoinsAt(cells, { 0, 0 }) == 0);

	// A 3 x 3 block: its middle joins on every side, its edges and corners only toward the block.
	const std::vector<glm::ivec2> block = Block({ 0, 0 }, { 2, 2 });
	CHECK(TileMapSystem::PaintTerrain(cells, tiles, block, 0) == 9);
	CHECK(JoinsAt(cells, { 1, 1 }) == Sides);
	CHECK(JoinsAt(cells, { 1, 2 }) == (E | S | W));
	CHECK(JoinsAt(cells, { 0, 0 }) == (N | E));
	CHECK(JoinsAt(cells, { 2, 0 }) == (N | W));
	CHECK(TileMapSystem::PaintTerrain(cells, tiles, block, 0) == 0);		// Painted again: nothing changes

	// Erasing the middle changes it and its four side neighbors (corners don't count here).
	CHECK(TileMapSystem::PaintTerrain(cells, tiles, std::vector<glm::ivec2> { { 1, 1 } }, -1) == 5);
	CHECK(cells.Get({ 1, 1 }) == -1);
	CHECK(JoinsAt(cells, { 1, 2 }) == (E | W));
	CHECK(JoinsAt(cells, { 0, 1 }) == (N | S));

	// Emptying neighbors in one call: each is emptied, though it was queued to be fitted as the other's
	// neighbor first.
	TileCells pair;
	TileMapSystem::PaintTerrain(pair, tiles, Block({ 0, 0 }, { 3, 0 }), 0);
	CHECK(TileMapSystem::PaintTerrain(pair, tiles, Block({ 1, 0 }, { 2, 0 }), -1) == 4);
	CHECK(pair.Get({ 1, 0 }) == -1);
	CHECK(pair.Get({ 2, 0 }) == -1);
	CHECK(JoinsAt(pair, { 0, 0 }) == 0);
	CHECK(JoinsAt(pair, { 3, 0 }) == 0);

	// Tiles with no terrain are left as they are, and aren't joined.
	cells.Set({ 3, 1 }, 7);
	CHECK(TileMapSystem::PaintTerrain(cells, tiles, std::vector<glm::ivec2> { { 4, 1 } }, 0) == 1);
	CHECK(cells.Get({ 3, 1 }) == 7);
	CHECK(JoinsAt(cells, { 4, 1 }) == 0);

	// A terrain the set doesn't have, or with no tiles, paints nothing.
	CHECK(TileMapSystem::PaintTerrain(cells, tiles, one, 3) == 0);
	TileTerrain bare;
	bare.Name = "Bare";
	REQUIRE(tiles.AddTerrain(bare));
	CHECK(TileMapSystem::PaintTerrain(cells, tiles, one, 1) == 0);
}

TEST_CASE("Painting a terrain in corners and sides gives a blob set's inner and outer corners")
{
	using namespace TerrainBits;
	TileSet tiles = MakeTerrainSet(TerrainMode::CornersAndSides);
	TileCells cells;
	// An L: a 3 x 3 block with its top-right cell missing.
	std::vector<glm::ivec2> shape = Block({ 0, 0 }, { 2, 2 });
	std::erase(shape, glm::ivec2(2, 2));
	TileMapSystem::PaintTerrain(cells, tiles, shape, 0);
	CHECK(JoinsAt(cells, { 0, 0 }) == (N | NE | E));
	// The middle joins every side and three corners: the missing one makes an inner corner.
	CHECK(JoinsAt(cells, { 1, 1 }) == (N | E | S | W | SE | SW | NW));
	CHECK(JoinsAt(cells, { 1, 2 }) == (S | W | SW));
	CHECK(JoinsAt(cells, { 2, 1 }) == (S | W | SW));

	// Filling it in makes the middle whole.
	TileMapSystem::PaintTerrain(cells, tiles, std::vector<glm::ivec2> { { 2, 2 } }, 0);
	CHECK(JoinsAt(cells, { 1, 1 }) == 0xFF);
	CHECK(JoinsAt(cells, { 2, 2 }) == (S | SW | W));
}

TEST_CASE("Two terrains side by side don't join, and painting one over the other replaces it")
{
	TileSet tiles = MakeTerrainSet(TerrainMode::Sides);
	TileTerrain water;
	water.Name = "Water";
	water.Mode = TerrainMode::Sides;
	REQUIRE(tiles.AddTerrain(water));
	tiles.SetTerrainBits(500, { 1, 0 });
	tiles.SetTerrainBits(501, { 1, TerrainBits::Sides });
	TileCells cells;
	TileMapSystem::PaintTerrain(cells, tiles, Block({ 0, 0 }, { 1, 0 }), 0);
	TileMapSystem::PaintTerrain(cells, tiles, std::vector<glm::ivec2> { { 1, 0 } }, 1);
	CHECK(TileMapSystem::GetCellTerrain(cells, tiles, { 1, 0 }) == 1);
	CHECK(JoinsAt(cells, { 0, 0 }) == 0);
	CHECK(cells.Get({ 1, 0 }) == 500);
}

TEST_CASE("An animated tile on a map changes its quad as the clock moves on, and only then is it built again")
{
	TileSet tiles;
	tiles.SetTileSize({ 16, 16 });
	tiles.SetAnimation(0, { { 0, 1 }, 2.0f });
	TileMapComponent map;
	map.Cells.Set({ 0, 0 }, 0);
	map.Cells.Set({ 1, 0 }, 3);
	std::vector<SpriteVertex> first, later;
	CHECK(TileMapSystem::BuildVertices(map, tiles, { 64, 16 }, glm::mat4(1.0f), 1, 0.1, first));
	CHECK(TileMapSystem::BuildVertices(map, tiles, { 64, 16 }, glm::mat4(1.0f), 1, 0.6, later));
	REQUIRE(first.size() == 12);
	REQUIRE(later.size() == 12);
	// The animated cell moved one tile to the right in the image; the other cell didn't.
	CHECK(later[0].TexCoord.x - first[0].TexCoord.x == doctest::Approx(0.25));
	CHECK(later[6].TexCoord.x == first[6].TexCoord.x);

	TileMapComponent still;
	still.Cells.Set({ 0, 0 }, 3);
	std::vector<SpriteVertex> none;
	CHECK_FALSE(TileMapSystem::BuildVertices(still, tiles, { 64, 16 }, glm::mat4(1.0f), 1, 0.6, none));
}
