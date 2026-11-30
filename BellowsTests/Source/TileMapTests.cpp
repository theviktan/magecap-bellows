#include <doctest/doctest.h>

#include "TestUtilities.h"

#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Core/FileSystem.h"
#include "Bellows/Physics/Physics2DWorld.h"
#include "Bellows/Scene/Components.h"
#include "Bellows/Scene/Entity.h"
#include "Bellows/Scene/Scene.h"
#include "Bellows/Scene/SceneSerializer.h"
#include "Bellows/Scene/TileMapSystem.h"
#include "Bellows/Scene/TileSet.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <tuple>
#include <filesystem>
#include <string>
#include <vector>

using namespace Bellows;

namespace {

	bool Near(glm::vec2 a, glm::vec2 b, float tolerance = 1e-4f) { return glm::all(glm::lessThanEqual(glm::abs(a - b), glm::vec2(tolerance))); }
	bool Near(glm::vec3 a, glm::vec3 b, float tolerance = 1e-4f) { return glm::all(glm::lessThanEqual(glm::abs(a - b), glm::vec3(tolerance))); }

	std::vector<glm::ivec4> Sorted(std::vector<glm::ivec4> rectangles)
	{
		std::sort(rectangles.begin(), rectangles.end(), [](const glm::ivec4& a, const glm::ivec4& b)
			{
				return std::tie(a.y, a.x, a.z, a.w) < std::tie(b.y, b.x, b.z, b.w);
			});
		return rectangles;
	}

	int Count(const std::vector<ContactEvent>& events, ContactEventType type)
	{
		int count = 0;
		for (const ContactEvent& event : events)
			count += event.Type == type;
		return count;
	}

	// A project folder with Tiles.btileset (tile 0 solid, tile 1 not), and a 2D scene at 60 Hz whose
	// TileMap has a solid row of cells from x = -5 to 5 at y = -1: its top is at y = 0.
	struct TileWorld
	{
		std::filesystem::path PreviousAssets = AssetManager::GetAssetDirectory();
		Ref<Scene> World = CreateRef<Scene>("Tiles");
		Ref<TileSet> Tiles = CreateRef<TileSet>();
		Entity Map;

		explicit TileWorld(const char* name)
		{
			const std::filesystem::path assets = BellowsTests::GetTestOutputDirectory() / name / "Assets";
			std::filesystem::remove_all(assets);
			REQUIRE(FileSystem::CreateDirectories(assets));
			AssetManager::SetAssetDirectory(assets);
			Tiles->SetCollision(0, TileCollision::Solid);
			REQUIRE(AssetManager::SaveTileSet(Tiles, "Tiles.btileset"));

			World->GetSettings().FixedTimestep = 1.0f / 60.0f;
			World->GetSettings().PhysicsInterpolation = false;
			Map = World->CreateEntity("Level");
			TileMapComponent& map = Map.AddComponent<TileMapComponent>();
			map.TileSetPath = "Tiles.btileset";
			TileMapSystem::Fill(map.Cells, { -5, -1 }, { 5, -1 }, 0);
		}

		~TileWorld()
		{
			World->OnRuntimeStop();
			AssetManager::SetAssetDirectory(PreviousAssets);
		}

		TileMapComponent& GetMap() { return Map.GetComponent<TileMapComponent>(); }

		Entity AddBox(const char* name, glm::vec3 position, glm::vec2 halfExtents = glm::vec2(0.4f))
		{
			Entity box = World->CreateEntity(name);
			box.GetTransform().Translation = position;
			box.AddComponent<RigidBody2DComponent>();
			box.AddComponent<BoxCollider2DComponent>().HalfExtents = halfExtents;
			return box;
		}

		std::vector<ContactEvent> Run(float seconds)
		{
			std::vector<ContactEvent> events;
			for (float time = 0.0f; time < seconds - 1e-4f; time += 1.0f / 60.0f)
			{
				World->OnUpdateRuntime(1.0f / 60.0f);
				const auto& step = World->GetPhysics2DWorld()->GetContactEvents();
				events.insert(events.end(), step.begin(), step.end());
			}
			return events;
		}
	};

}

TEST_CASE("A tileset cuts its image into numbered tiles, past its margin and spacing")
{
	TileSet tiles;
	tiles.SetTileSize({ 16, 8 });
	CHECK(tiles.GetGrid({ 64, 32 }) == glm::ivec2(4, 4));
	CHECK(tiles.GetTileCount({ 64, 32 }) == 16);
	CHECK(tiles.GetTileCount({ 70, 34 }) == 16);	// Leftover pixels don't make a tile
	CHECK(tiles.GetTileCount({ 15, 100 }) == 0);
	CHECK(tiles.GetTileRect(0, { 64, 32 }) == glm::ivec4(0, 0, 16, 8));
	CHECK(tiles.GetTileRect(5, { 64, 32 }) == glm::ivec4(16, 8, 16, 8));	// Left to right, then down
	CHECK_FALSE(tiles.GetTileRect(16, { 64, 32 }));
	CHECK_FALSE(tiles.GetTileRect(-1, { 64, 32 }));

	// A 1-pixel margin and 2 pixels between tiles: 3 tiles take 1 + 16 + 2 + 16 + 2 + 16 + 1 pixels.
	tiles.SetMargin({ 1, 1 });
	tiles.SetSpacing({ 2, 2 });
	CHECK(tiles.GetGrid({ 54, 30 }) == glm::ivec2(3, 3));
	CHECK(tiles.GetGrid({ 53, 30 }) == glm::ivec2(2, 3));
	CHECK(tiles.GetTileRect(4, { 54, 30 }) == glm::ivec4(19, 11, 16, 8));

	// Sizes are kept in range, and the version moves only when something changes.
	const uint64_t version = tiles.GetVersion();
	tiles.SetTileSize({ 16, 8 });
	tiles.SetCollision(3, TileCollision::None);
	CHECK(tiles.GetVersion() == version);
	tiles.SetTileSize({ 0, 99999 });
	CHECK(tiles.GetTileSize() == glm::ivec2(1, TileSet::MaxTileSize));
	CHECK(tiles.GetVersion() != version);
	tiles.SetMargin({ -3, 5 });
	CHECK(tiles.GetMargin() == glm::ivec2(0, 5));
	tiles.SetCollision(TileSet::MaxTiles, TileCollision::Solid);
	tiles.SetCollision(-2, TileCollision::Solid);
	CHECK(tiles.GetCollisions().empty());
	CHECK(TileSet().GetVersion() != TileSet().GetVersion());
}

TEST_CASE("A tileset is saved and read, and damaged values keep their defaults")
{
	TileSet tiles;
	tiles.SetTexturePath("Tiles/Ground.png");
	tiles.SetTileSize({ 32, 24 });
	tiles.SetMargin({ 1, 2 });
	tiles.SetSpacing({ 3, 4 });
	tiles.SetFilter(TextureFilter::Linear);
	tiles.SetCollision(7, TileCollision::Solid);
	tiles.SetCollision(2, TileCollision::Solid);
	tiles.SetCollision(9, TileCollision::Platform);
	const Json json = tiles.ToJson();
	CHECK(json["Tiles"].size() == 3);
	CHECK(json["Tiles"][2]["Collision"] == "Platform");
	CHECK(json["Tiles"][0]["Tile"] == 2);	// In order, colliding tiles only

	JsonReadIssues issues;
	const Ref<TileSet> read = TileSet::FromJson(json);
	REQUIRE(read);
	CHECK(issues.IsEmpty());
	CHECK(read->GetTexturePath() == "Tiles/Ground.png");
	CHECK(read->GetTileSize() == glm::ivec2(32, 24));
	CHECK(read->GetMargin() == glm::ivec2(1, 2));
	CHECK(read->GetSpacing() == glm::ivec2(3, 4));
	CHECK(read->GetFilter() == TextureFilter::Linear);
	CHECK(read->GetCollision(7) == TileCollision::Solid);
	CHECK(read->GetCollision(2) == TileCollision::Solid);
	CHECK(read->GetCollision(9) == TileCollision::Platform);
	CHECK(read->GetCollision(3) == TileCollision::None);

	const Json damaged = Json::parse(R"({ "Texture": 5, "TileSize": [0, "x"], "Margin": [-4, 2], "Filter": "Blurry",
		"Tiles": [ { "Tile": 1, "Collision": "Solid" }, { "Tile": -1, "Collision": "Solid" }, { "Tile": 2.5, "Collision": "Solid" },
		{ "Tile": 3, "Collision": "Bouncy" }, "nonsense" ] })");
	JsonReadIssues damagedIssues;
	const Ref<TileSet> repaired = TileSet::FromJson(damaged);
	REQUIRE(repaired);
	CHECK(repaired->GetTexturePath().empty());
	CHECK(repaired->GetTileSize() == glm::ivec2(16, 16));
	CHECK(repaired->GetMargin() == glm::ivec2(0, 2));
	CHECK(repaired->GetFilter() == TextureFilter::Nearest);
	CHECK(repaired->GetCollisions().size() == 1);
	CHECK(repaired->GetCollision(1) == TileCollision::Solid);
	CHECK(damagedIssues.GetIssues().size() >= 5);
	CHECK_FALSE(TileSet::FromJson(Json::array()));
}

TEST_CASE("A tileset file is loaded once and shared, and saved changes reach every map")
{
	const std::filesystem::path previous = AssetManager::GetAssetDirectory();
	const std::filesystem::path assets = BellowsTests::GetTestOutputDirectory() / "TileSetFiles" / "Assets";
	std::filesystem::remove_all(assets);
	REQUIRE(FileSystem::CreateDirectories(assets / "Tiles"));
	AssetManager::SetAssetDirectory(assets);

	CHECK(AssetManager::GetAssetType("Tiles/Forest.btileset") == AssetType::TileSet);
	CHECK(std::string(AssetTypeToString(AssetType::TileSet)) == "TileSet");
	Ref<TileSet> forest = CreateRef<TileSet>();
	forest->SetTileSize({ 8, 8 });
	REQUIRE(AssetManager::SaveTileSet(forest, "Tiles/Forest.btileset"));
	CHECK(AssetManager::GetTileSet("Tiles/Forest.btileset") == forest);
	AssetManager::Invalidate("Tiles/Forest.btileset");
	const Ref<TileSet> loaded = AssetManager::GetTileSet("Tiles/Forest.btileset");
	REQUIRE(loaded);
	CHECK(loaded != forest);
	CHECK(loaded->GetTileSize() == glm::ivec2(8, 8));
	CHECK(AssetManager::GetTileSet("Tiles/Forest.btileset") == loaded);

	CHECK_FALSE(AssetManager::GetTileSet("Tiles/Missing.btileset"));
	REQUIRE(FileSystem::WriteTextFile(assets / "Tiles" / "Broken.btileset", "{ not json"));
	CHECK_FALSE(AssetManager::GetTileSet("Tiles/Broken.btileset"));
	// Nested 200,000 deep before another key: the JSON library copied it recursively and overflowed the stack.
	const std::string deep = R"({ "Spacing": )" + std::string(200000, '[') + std::string(200000, ']') + R"(, "Filter": "Linear" })";
	REQUIRE(FileSystem::WriteTextFile(assets / "Tiles" / "Deep.btileset", deep));
	CHECK_FALSE(AssetManager::GetTileSet("Tiles/Deep.btileset"));
	CHECK_FALSE(AssetManager::SaveTileSet(nullptr, "Tiles/None.btileset"));
	CHECK_FALSE(AssetManager::SaveTileSet(forest, "Builtin/Tiles.btileset"));
	AssetManager::SetAssetDirectory(previous);
}

TEST_CASE("Tile cells: set, replace, erase and clear, kept in rows from the bottom")
{
	TileCells cells;
	const uint64_t empty = cells.GetVersion();
	CHECK(cells.Get({ 0, 0 }) == -1);
	CHECK(cells.Set({ 3, 1 }, 4));
	CHECK(cells.Set({ -2, 1 }, 0));
	CHECK(cells.Set({ 9, -7 }, 2));
	CHECK(cells.GetVersion() != empty);
	CHECK(cells.Count() == 3);
	CHECK(cells.Get({ 3, 1 }) == 4);

	const uint64_t version = cells.GetVersion();
	CHECK_FALSE(cells.Set({ 3, 1 }, 4));		// The same tile changes nothing
	CHECK_FALSE(cells.Erase({ 50, 50 }));
	CHECK_FALSE(cells.Set({ TileCells::MaxCoordinate + 1, 0 }, 1));
	CHECK(cells.Get({ TileCells::MaxCoordinate + 1, 0 }) == -1);
	CHECK(cells.GetVersion() == version);
	CHECK(cells.Set({ 3, 1 }, 5));
	CHECK(cells.Get({ 3, 1 }) == 5);

	std::vector<glm::ivec2> order;
	for (const auto& [key, tile] : cells)
		order.emplace_back(key.second, key.first);
	CHECK(order == std::vector<glm::ivec2> { { 9, -7 }, { -2, 1 }, { 3, 1 } });

	CHECK(cells.Erase({ -2, 1 }));
	CHECK(cells.Set({ 9, -7 }, -1));
	CHECK(cells.Count() == 1);
	cells.Clear();
	CHECK(cells.IsEmpty());

	// A copy keeps the cells and its version (it shows the same), and changing it gives it its own.
	cells.Set({ 1, 1 }, 1);
	TileCells copy = cells;
	CHECK(copy == cells);
	CHECK(copy.GetVersion() == cells.GetVersion());
	copy.Set({ 2, 2 }, 2);
	CHECK(copy.GetVersion() != cells.GetVersion());
	CHECK(cells.Count() == 1);
}

TEST_CASE("Cells as text: one run per row of neighbors, and damaged lines are refused")
{
	TileCells cells;
	cells.Set({ -1, 0 }, 3);
	cells.Set({ 0, 0 }, 3);
	cells.Set({ 1, 0 }, 12);
	cells.Set({ 5, 0 }, 0);
	cells.Set({ 0, -2 }, 7);
	const std::vector<std::string> lines = TileMapSystem::SaveCells(cells);
	CHECK(lines == std::vector<std::string> { "0 -2: 7", "-1 0: 3 3 12", "5 0: 0" });

	TileCells read;
	for (const std::string& line : lines)
		CHECK(TileMapSystem::LoadCellRun(line, read));
	CHECK(read == cells);
	CHECK(TileMapSystem::LoadCellRun("  4   9 :  1  2 ", read));
	CHECK(read.Get({ 5, 9 }) == 2);
	CHECK(TileMapSystem::SaveCells(TileCells()).empty());

	for (const char* bad : { "", "1 2", "1 2:", "1 2: x", "1: 3", "a b: 1", "1 2: -3", "1 2: 1.5", "1 2 3: 4",
		"1 2: 99999999999", "1000000 0: 1 1", "-1000001 0: 1", "1 2: 1048576", "1 2; 1" })
	{
		TileCells untouched;
		CHECK_MESSAGE(!TileMapSystem::LoadCellRun(bad, untouched), bad);
		CHECK(untouched.IsEmpty());
	}
}

TEST_CASE("Fill paints a rectangle of cells, and refuses one too big or out of range")
{
	TileCells cells;
	CHECK(TileMapSystem::FillCount({ 2, 3 }, { -1, 1 }) == 12);
	CHECK(TileMapSystem::Fill(cells, { 2, 3 }, { -1, 1 }, 6) == 12);
	CHECK(cells.Get({ -1, 1 }) == 6);
	CHECK(cells.Get({ 2, 3 }) == 6);
	CHECK(TileMapSystem::Fill(cells, { 0, 0 }, { 0, 1 }, 6) == 1);	// (0, 1) already had it
	CHECK(TileMapSystem::Fill(cells, { -1, 1 }, { 2, 1 }, -1) == 4);
	CHECK(cells.Count() == 9);
	CHECK(TileMapSystem::Fill(cells, { 0, 0 }, { 1000, 1000 }, 1) == 0);
	CHECK(TileMapSystem::Fill(cells, { 0, 0 }, { TileCells::MaxCoordinate + 1, 0 }, 1) == 0);
	CHECK(cells.Count() == 9);
}

TEST_CASE("Solid tiles merge into few rectangles; other tiles have no collision")
{
	TileSet tiles;
	tiles.SetCollision(1, TileCollision::Solid);
	TileCells cells;
	CHECK(TileMapSystem::CollisionRectangles(cells, tiles, TileCollision::Solid).empty());

	// A floor three rows deep with a two-cell gap, a pillar on it, and grass (tile 0) that doesn't collide.
	TileMapSystem::Fill(cells, { 0, 0 }, { 9, 2 }, 1);
	TileMapSystem::Fill(cells, { 4, 0 }, { 5, 2 }, -1);
	TileMapSystem::Fill(cells, { 8, 3 }, { 8, 5 }, 1);
	TileMapSystem::Fill(cells, { 0, 3 }, { 3, 3 }, 0);
	cells.Set({ 20, 1 }, 1);
	CHECK(Sorted(TileMapSystem::CollisionRectangles(cells, tiles, TileCollision::Solid)) == std::vector<glm::ivec4> {
		{ 0, 0, 4, 3 }, { 6, 0, 4, 3 }, { 20, 1, 1, 1 }, { 8, 3, 1, 3 } });

	// Rows that stop matching start a new rectangle; a skipped row ends the one below it.
	TileCells steps;
	TileMapSystem::Fill(steps, { 0, 0 }, { 3, 1 }, 1);
	TileMapSystem::Fill(steps, { 0, 2 }, { 1, 2 }, 1);
	TileMapSystem::Fill(steps, { 0, 4 }, { 1, 4 }, 1);
	CHECK(Sorted(TileMapSystem::CollisionRectangles(steps, tiles, TileCollision::Solid)) == std::vector<glm::ivec4> {
		{ 0, 0, 4, 2 }, { 0, 2, 2, 1 }, { 0, 4, 2, 1 } });

	// Every solid cell is in exactly one rectangle.
	int64_t covered = 0;
	for (const glm::ivec4& rectangle : TileMapSystem::CollisionRectangles(cells, tiles, TileCollision::Solid))
		covered += static_cast<int64_t>(rectangle.z) * rectangle.w;
	CHECK(covered == 3 * 8 + 3 + 1);

	// Platform tiles merge on their own, apart from the solid ones beside them.
	tiles.SetCollision(2, TileCollision::Platform);
	TileCells mixed;
	TileMapSystem::Fill(mixed, { 0, 0 }, { 5, 0 }, 2);
	mixed.Set({ 6, 0 }, 1);
	mixed.Set({ 7, 0 }, 2);
	CHECK(Sorted(TileMapSystem::CollisionRectangles(mixed, tiles, TileCollision::Platform)) == std::vector<glm::ivec4> {
		{ 0, 0, 6, 1 }, { 7, 0, 1, 1 } });
	CHECK(TileMapSystem::CollisionRectangles(mixed, tiles, TileCollision::Solid) == std::vector<glm::ivec4> { { 6, 0, 1, 1 } });
}

TEST_CASE("Tile quads: one per painted cell whose tile is in the image, with that tile's pixels")
{
	TileMapComponent map;
	map.CellSize = { 2.0f, 1.0f };
	map.Color = glm::vec4(1.0f, 0.5f, 0.25f, 1.0f);
	map.Cells.Set({ 1, -1 }, 5);
	map.Cells.Set({ 0, 0 }, 0);
	map.Cells.Set({ 3, 3 }, 99);	// Past the image's tiles: not drawn
	TileSet tiles;
	tiles.SetTileSize({ 16, 16 });

	std::vector<SpriteVertex> vertices;
	const glm::mat4 world = glm::translate(glm::mat4(1.0f), glm::vec3(10.0f, 0.0f, -3.0f));
	TileMapSystem::BuildVertices(map, tiles, { 64, 32 }, world, 9, 0.0, vertices);
	REQUIRE(vertices.size() == 12);
	// Rows from the bottom: cell (1, -1) first. Its corners: bottom-left, bottom-right, top-right, top-left.
	CHECK(Near(vertices[0].Position, { 12.0f, -1.0f, -3.0f }));
	CHECK(Near(vertices[2].Position, { 14.0f, 0.0f, -3.0f }));
	CHECK(Near(vertices[5].Position, { 12.0f, 0.0f, -3.0f }));
	// Tile 5 is the second row's second tile: pixels 16 to 32 across, 16 to 32 down, a hundredth inside.
	CHECK(Near(vertices[0].TexCoord, { 16.01f / 64.0f, 31.99f / 32.0f }));
	CHECK(Near(vertices[2].TexCoord, { 31.99f / 64.0f, 16.01f / 32.0f }));
	CHECK(vertices[0].Color == map.Color);
	CHECK(vertices[0].EntityID == 9);
	CHECK(Near(vertices[6].Position, { 10.0f, 0.0f, -3.0f }));
	CHECK(Near(vertices[6].TexCoord, { 0.01f / 64.0f, 15.99f / 32.0f }));

	std::vector<SpriteVertex> none;
	TileMapSystem::BuildVertices(map, tiles, { 0, 0 }, world, 9, 0.0, none);
	CHECK(none.empty());

	// Cells from points in the map's own space, and back to their centers; a bad size is 1 x 1.
	CHECK(TileMapSystem::LocalToCell(map, { 3.9f, 0.5f }) == glm::ivec2(1, 0));
	CHECK(TileMapSystem::LocalToCell(map, { -0.1f, -0.01f }) == glm::ivec2(-1, -1));
	CHECK(TileMapSystem::LocalToCell(map, { NAN, 0.0f }) == glm::ivec2(0, 0));
	CHECK(Near(TileMapSystem::CellCenter(map, { -1, 2 }), { -1.0f, 2.5f }));
	map.CellSize = { 0.0f, 3.0f };
	CHECK(TileMapSystem::GetCellSize(map) == glm::vec2(1.0f));
}

TEST_CASE("A TileMap is saved and loaded, and its copies build their own drawing")
{
	Scene scene("Tiles");
	Entity level = scene.CreateEntity("Level");
	TileMapComponent& map = level.AddComponent<TileMapComponent>();
	map.TileSetPath = "Tiles/Forest.btileset";
	map.CellSize = { 0.5f, 0.75f };
	map.Color = glm::vec4(0.5f, 1.0f, 1.0f, 0.5f);
	map.SortingLayer = -2;
	map.OrderInLayer = 4;
	map.Visible = false;
	map.Collision = false;
	TileMapSystem::Fill(map.Cells, { -3, 0 }, { 2, 1 }, 7);
	map.Cells.Set({ 40, -9 }, 0);
	map.RuntimeDrawCache.GetOrCreate();

	const Json json = SceneSerializer::SerializeToJson(scene);
	Scene loaded("Loaded");
	REQUIRE(SceneSerializer::DeserializeFromJson(loaded, json));
	Entity loadedLevel = loaded.TryGetEntityByUUID(level.GetUUID());
	REQUIRE(loadedLevel);
	const TileMapComponent& read = loadedLevel.GetComponent<TileMapComponent>();
	CHECK(read.TileSetPath == "Tiles/Forest.btileset");
	CHECK(read.CellSize == map.CellSize);
	CHECK(read.Color == map.Color);
	CHECK(read.SortingLayer == -2);
	CHECK(read.OrderInLayer == 4);
	CHECK_FALSE(read.Visible);
	CHECK_FALSE(read.Collision);
	CHECK(read.Cells == map.Cells);
	CHECK(read.Cells.Count() == 13);

	// A damaged run is reported and left out; the rest loads.
	Json damaged = json;
	for (Json& entity : damaged["Entities"])
	{
		if (entity.contains("TileMap"))
		{
			entity["TileMap"]["Cells"] = Json::array({ "0 0: 1 2", "broken", "3 3: 4" });
			entity["TileMap"]["CellSize"] = Json::array({ -1.0, 2.0 });
		}
	}
	Scene repaired("Repaired");
	REQUIRE(SceneSerializer::DeserializeFromJson(repaired, damaged));
	Entity repairedLevel = repaired.TryGetEntityByUUID(level.GetUUID());
	REQUIRE(repairedLevel);
	const TileMapComponent& kept = repairedLevel.GetComponent<TileMapComponent>();
	CHECK(kept.Cells.Count() == 3);
	CHECK(kept.CellSize == glm::vec2(1.0f));

	// Copies (the scene played, a duplicate) start without the original's drawn tiles.
	const TileMapComponent copy = map;
	CHECK(map.RuntimeDrawCache.Get());
	CHECK_FALSE(copy.RuntimeDrawCache.Get());
	CHECK(copy.Cells == map.Cells);
}

TEST_CASE("Bodies land on solid tiles, stay put while other tiles change, and fall through a hole dug under them")
{
	TileWorld world("TileLanding");
	Entity box = world.AddBox("Box", { 0.5f, 3.0f, 2.0f });
	world.World->OnRuntimeStart();
	Physics2DWorld& physics = *world.World->GetPhysics2DWorld();
	CHECK(physics.HasBody(world.Map));

	std::vector<ContactEvent> events = world.Run(2.0f);
	CHECK(box.GetTransform().Translation.y == doctest::Approx(0.4f).epsilon(0.01));
	CHECK(box.GetTransform().Translation.z == 2.0f);
	CHECK(Count(events, ContactEventType::CollisionEnter) == 1);

	// Changing tiles elsewhere (the box is asleep by now) rebuilds the map's shapes without a word to it.
	world.GetMap().Cells.Set({ 4, -1 }, 1);
	world.GetMap().Cells.Set({ -4, 3 }, 0);
	events = world.Run(0.5f);
	CHECK(events.empty());
	CHECK(box.GetTransform().Translation.y == doctest::Approx(0.4f).epsilon(0.01));

	// Digging the cell under it wakes it and lets it fall, with one exit.
	world.GetMap().Cells.Erase({ 0, -1 });
	events = world.Run(1.0f);
	CHECK(box.GetTransform().Translation.y < -2.0f);
	CHECK(Count(events, ContactEventType::CollisionExit) == 1);
	CHECK(Count(events, ContactEventType::CollisionEnter) == 0);

	// A tile painted into a body asleep on something else (a ledge above the map, 0.2 into the body's
	// right side) wakes it, and it's pushed out rather than left inside.
	Entity ledge = world.World->CreateEntity("Ledge");
	ledge.GetTransform().Translation = { 2.0f, 5.5f, 0.0f };
	ledge.AddComponent<RigidBody2DComponent>().Type = RigidBodyType::Static;
	ledge.AddComponent<BoxCollider2DComponent>().HalfExtents = { 1.5f, 0.5f };
	Entity sleeper = world.AddBox("Sleeper", { 2.8f, 8.0f, 0.0f });
	world.Run(2.0f);
	REQUIRE(sleeper.GetTransform().Translation.y == doctest::Approx(6.4f).epsilon(0.01));
	world.GetMap().Cells.Set({ 3, 6 }, 0);
	world.Run(1.0f);
	CHECK(sleeper.GetTransform().Translation.x < 2.61f);
	CHECK(sleeper.GetTransform().Translation.y == doctest::Approx(6.4f).epsilon(0.02));

	RaycastHit hit;
	REQUIRE(physics.Raycast({ -1.5f, 5.0f }, { 0.0f, -1.0f }, 10.0f, hit));
	CHECK(hit.Entity == world.Map.GetUUID());
	CHECK(hit.Distance == doctest::Approx(5.0f));
}

TEST_CASE("Platform tiles: bodies jump up through them, land on them, and walk along them without catching")
{
	TileWorld world("TilePlatforms");
	world.Tiles->SetCollision(2, TileCollision::Platform);
	// A ledge of platform tiles from x = -3 to 3 whose top is at y = 3, over the solid floor.
	TileMapSystem::Fill(world.GetMap().Cells, { -3, 2 }, { 3, 2 }, 2);
	Entity box = world.AddBox("Box", { -1.5f, 0.4f, 0.0f });
	box.GetComponent<RigidBody2DComponent>().FixedRotation = true;
	box.GetComponent<RigidBody2DComponent>().Friction = 0.0f;
	world.World->OnRuntimeStart();
	Physics2DWorld& physics = *world.World->GetPhysics2DWorld();
	world.Run(0.5f);
	REQUIRE(box.GetTransform().Translation.y == doctest::Approx(0.4f).epsilon(0.02));

	physics.SetLinearVelocity(box, { 0.0f, 9.0f });
	std::vector<ContactEvent> events = world.Run(2.5f);
	CHECK(box.GetTransform().Translation.y == doctest::Approx(3.4f).epsilon(0.02));
	CHECK(Count(events, ContactEventType::CollisionEnter) == 1);	// Its landing (it left the floor without an exit yet)

	// Sliding along the ledge's seven tiles it keeps its speed: they're one shape, with no seams to catch on.
	physics.SetLinearVelocity(box, { 2.0f, 0.0f });
	world.Run(1.0f);
	CHECK(physics.GetLinearVelocity(box).x == doctest::Approx(2.0f).epsilon(0.02));
	CHECK(box.GetTransform().Translation.y == doctest::Approx(3.4f).epsilon(0.02));

	// Dropping through lands it back on the solid floor.
	physics.DropThrough(box, 0.3f);
	physics.SetLinearVelocity(box, { 0.0f, 0.0f });
	world.Run(1.5f);
	CHECK(box.GetTransform().Translation.y == doctest::Approx(0.4f).epsilon(0.02));
}

TEST_CASE("Tile collision can be off, a trigger, or scaled, and goes with its TileMap")
{
	SUBCASE("Collision off: bodies fall through, and turning it on mid-play brings the tiles back")
	{
		TileWorld world("TileCollisionOff");
		world.GetMap().Collision = false;
		Entity box = world.AddBox("Box", { 0.5f, 3.0f, 0.0f });
		world.World->OnRuntimeStart();
		CHECK_FALSE(world.World->GetPhysics2DWorld()->HasBody(world.Map));
		world.Run(1.5f);
		CHECK(box.GetTransform().Translation.y < -1.0f);

		Entity second = world.AddBox("Second", { -2.5f, 3.0f, 0.0f });
		world.GetMap().Collision = true;
		world.Run(2.0f);
		CHECK(world.World->GetPhysics2DWorld()->HasBody(world.Map));
		CHECK(second.GetTransform().Translation.y == doctest::Approx(0.4f).epsilon(0.01));
	}
	SUBCASE("A RigidBody2D trigger: bodies pass through and are reported")
	{
		TileWorld world("TileTrigger");
		world.Map.AddComponent<RigidBody2DComponent>().IsTrigger = true;
		world.Map.GetComponent<RigidBody2DComponent>().Type = RigidBodyType::Static;
		Entity box = world.AddBox("Box", { 0.5f, 3.0f, 0.0f });
		world.World->OnRuntimeStart();
		const std::vector<ContactEvent> events = world.Run(1.5f);
		CHECK(box.GetTransform().Translation.y < -1.0f);
		CHECK(Count(events, ContactEventType::TriggerEnter) == 1);
		CHECK(Count(events, ContactEventType::TriggerExit) == 1);
		CHECK(Count(events, ContactEventType::CollisionEnter) == 0);
	}
	SUBCASE("Scaled twice as tall, with half-height cells: the top is where the tiles are drawn")
	{
		TileWorld world("TileScaled");
		world.Map.GetTransform().Scale = { 1.0f, 2.0f, 1.0f };
		world.GetMap().CellSize = { 1.0f, 0.5f };
		world.Map.GetTransform().Translation = { 0.0f, 3.0f, 0.0f };	// Row -1's top: 3 + 0 * 0.5 * 2
		Entity box = world.AddBox("Box", { 0.5f, 6.0f, 0.0f });
		world.World->OnRuntimeStart();
		world.Run(2.0f);
		CHECK(box.GetTransform().Translation.y == doctest::Approx(3.4f).epsilon(0.01));
	}
	SUBCASE("Removing the TileMap (or its tileset's solid tiles) takes its tiles away")
	{
		TileWorld world("TileRemoved");
		Entity box = world.AddBox("Box", { 0.5f, 3.0f, 0.0f });
		world.Map.AddComponent<RigidBody2DComponent>().Type = RigidBodyType::Static;
		world.World->OnRuntimeStart();
		world.Run(1.0f);
		CHECK(box.GetTransform().Translation.y == doctest::Approx(0.4f).epsilon(0.01));
		world.Tiles->SetCollision(0, TileCollision::None);
		const std::vector<ContactEvent> events = world.Run(1.0f);
		CHECK(box.GetTransform().Translation.y < -1.0f);
		CHECK(Count(events, ContactEventType::CollisionExit) == 1);

		world.Tiles->SetCollision(0, TileCollision::Solid);
		Entity second = world.AddBox("Second", { 2.5f, 3.0f, 0.0f });
		world.Run(1.0f);
		CHECK(second.GetTransform().Translation.y == doctest::Approx(0.4f).epsilon(0.01));
		world.Map.RemoveComponent<TileMapComponent>();
		world.Run(1.0f);
		CHECK(second.GetTransform().Translation.y < -1.0f);
		CHECK(world.World->GetPhysics2DWorld()->HasBody(world.Map));	// Still a (shapeless) RigidBody2D
	}
}
