#include <doctest/doctest.h>

#include "EditorCamera.h"
#include "TilePainting.h"

#include "Bellows/Scene/TileMapSystem.h"

#include <glm/gtc/matrix_transform.hpp>

#include <cstdlib>
#include <string>
#include <vector>

using namespace Bellows;

namespace {

	bool Near(glm::vec2 a, glm::vec2 b, float tolerance = 1e-3f) { return glm::all(glm::lessThanEqual(glm::abs(a - b), glm::vec2(tolerance))); }

	// Each cell is next to the one before it: no gaps along the line.
	bool Connected(const std::vector<glm::ivec2>& cells)
	{
		for (size_t i = 1; i < cells.size(); i++)
		{
			const glm::ivec2 step = glm::abs(cells[i] - cells[i - 1]);
			if (step.x > 1 || step.y > 1 || (step.x == 0 && step.y == 0))
				return false;
		}
		return true;
	}

}

TEST_CASE("Tile tools have names")
{
	CHECK(std::string(TileToolName(TileTool::Select)) == "Select");
	CHECK(std::string(TileToolName(TileTool::Paint)) == "Paint");
	CHECK(std::string(TileToolName(TileTool::Erase)) == "Erase");
	CHECK(std::string(TileToolName(TileTool::Rectangle)) == "Rectangle");
	CHECK(std::string(TileToolName(TileTool::Pick)) == "Pick");
}

TEST_CASE("A line of cells runs from one cell to another without gaps")
{
	CHECK(TilePainting::CellsOnLine({ 2, 3 }, { 2, 3 }) == std::vector<glm::ivec2> { { 2, 3 } });
	CHECK(TilePainting::CellsOnLine({ 0, 0 }, { 3, 0 }) == std::vector<glm::ivec2> { { 0, 0 }, { 1, 0 }, { 2, 0 }, { 3, 0 } });
	CHECK(TilePainting::CellsOnLine({ 0, 0 }, { -2, -2 }) == std::vector<glm::ivec2> { { 0, 0 }, { -1, -1 }, { -2, -2 } });
	for (glm::ivec2 to : { glm::ivec2(7, 3), glm::ivec2(-3, 11), glm::ivec2(-9, -4), glm::ivec2(1, -12) })
	{
		const std::vector<glm::ivec2> line = TilePainting::CellsOnLine({ 1, 2 }, to);
		CHECK(line.front() == glm::ivec2(1, 2));
		CHECK(line.back() == to);
		CHECK(Connected(line));
		// One cell per step along the longer side.
		const glm::ivec2 span = glm::abs(to - glm::ivec2(1, 2));
		CHECK(line.size() == static_cast<size_t>(std::max(span.x, span.y)) + 1);
	}
}

TEST_CASE("A viewport point becomes a ray that meets a tile map's plane in its own space")
{
	// The 2D view: looking down -Z from z = 10 at a 20 x 10 area centered on (5, 0).
	const glm::mat4 projection = glm::ortho(-10.0f, 10.0f, -5.0f, 5.0f, 0.1f, 100.0f);
	const glm::mat4 view = glm::lookAt(glm::vec3(5.0f, 0.0f, 10.0f), glm::vec3(5.0f, 0.0f, 0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
	const auto [origin, direction] = TilePainting::ViewportRay(projection * view, { 0.75f, 0.25f });
	CHECK(Near(glm::vec2(origin), { 10.0f, 2.5f }));
	CHECK(direction.z == doctest::Approx(-1.0f));

	// A map moved to (2, 1, -3) and twice as big: the point is at local (4, 0.75).
	const glm::mat4 world = glm::scale(glm::translate(glm::mat4(1.0f), glm::vec3(2.0f, 1.0f, -3.0f)), glm::vec3(2.0f));
	const std::optional<glm::vec2> local = TilePainting::RayToPlane(world, origin, direction);
	REQUIRE(local);
	CHECK(Near(*local, { 4.0f, 0.75f }));

	// A ray along the plane, or away from it, doesn't meet it.
	CHECK_FALSE(TilePainting::RayToPlane(world, { 0.0f, 0.0f, 5.0f }, { 1.0f, 0.0f, 0.0f }));
	CHECK_FALSE(TilePainting::RayToPlane(world, { 0.0f, 0.0f, 5.0f }, { 0.0f, 0.0f, 1.0f }));

	// Through the 3D editor camera too: the middle of the view looks at its focus point.
	EditorCamera camera;
	camera.SetViewportSize(800.0f, 600.0f);
	const auto [eye, ahead] = TilePainting::ViewportRay(camera.GetProjectionMatrix() * camera.GetViewMatrix(), { 0.5f, 0.5f });
	const glm::vec3 toFocus = glm::normalize(camera.GetFocusPoint() - eye);
	CHECK(glm::dot(ahead, toFocus) == doctest::Approx(1.0f).epsilon(1e-4));
}

TEST_CASE("A tile stroke paints, erases and fills a rectangle, and says whether anything changed")
{
	TileCells cells;
	TileStroke stroke;

	// Painting: the first cell at once, then every cell along a fast move.
	stroke.Begin(TileTool::Paint, 4, { 0, 0 }, cells);
	CHECK(stroke.IsActive());
	CHECK(cells.Get({ 0, 0 }) == 4);
	stroke.MoveTo({ 5, 2 }, cells);
	CHECK(cells.Count() == 6);
	CHECK(cells.Get({ 5, 2 }) == 4);
	CHECK(stroke.End(cells));
	CHECK_FALSE(stroke.IsActive());

	// Painting over the same tiles changes nothing: no undo step.
	stroke.Begin(TileTool::Paint, 4, { 0, 0 }, cells);
	stroke.MoveTo({ 1, 0 }, cells);
	CHECK_FALSE(stroke.End(cells));

	// Erasing ignores the chosen tile.
	stroke.Begin(TileTool::Erase, 4, { 0, 0 }, cells);
	stroke.MoveTo({ 0, 3 }, cells);
	CHECK(stroke.End(cells));
	CHECK(cells.Get({ 0, 0 }) == -1);
	CHECK(cells.Count() == 5);

	// A rectangle fills only when it ends, whichever way it was dragged; a negative tile empties it.
	stroke.Begin(TileTool::Rectangle, 9, { 3, 3 }, cells);
	stroke.MoveTo({ 1, 5 }, cells);
	CHECK(cells.Get({ 2, 4 }) == -1);
	CHECK(stroke.GetRectangle() == std::pair<glm::ivec2, glm::ivec2>({ 3, 3 }, { 1, 5 }));
	CHECK(stroke.End(cells));
	CHECK(cells.Get({ 1, 5 }) == 9);
	CHECK(cells.Get({ 3, 3 }) == 9);
	CHECK(cells.Count() == 14);
	stroke.Begin(TileTool::Rectangle, -1, { 1, 3 }, cells);
	stroke.MoveTo({ 2, 5 }, cells);
	CHECK(stroke.End(cells));
	CHECK(cells.Count() == 8);

	// A rectangle too big to fill is refused; a cancelled stroke does nothing more.
	stroke.Begin(TileTool::Rectangle, 1, { 0, 0 }, cells);
	stroke.MoveTo({ 2000, 2000 }, cells);
	CHECK(stroke.IsRectangleTooBig());
	CHECK_FALSE(stroke.End(cells));
	CHECK(cells.Count() == 8);
	stroke.Begin(TileTool::Rectangle, 1, { 0, 0 }, cells);
	stroke.Cancel();
	CHECK_FALSE(stroke.End(cells));

	// Select and Pick don't make strokes.
	stroke.Begin(TileTool::Pick, 1, { 7, 7 }, cells);
	CHECK_FALSE(stroke.IsActive());
	stroke.Begin(TileTool::Select, 1, { 7, 7 }, cells);
	CHECK_FALSE(stroke.IsActive());
	CHECK(cells.Get({ 7, 7 }) == -1);
}

TEST_CASE("A tile stroke paints, erases and fills a terrain, and its tiles join up")
{
	TileSet tiles;
	TileTerrain ground;
	ground.Name = "Ground";
	ground.Mode = TerrainMode::Sides;
	REQUIRE(tiles.AddTerrain(ground));
	// Tile 100 + the sides it joins (TerrainBits), so a test reads a cell's joins from its tile.
	for (int bits = 0; bits < 256; bits++)
	{
		const uint8_t sides = static_cast<uint8_t>(bits) & TerrainBits::Sides;
		tiles.SetTerrainBits(100 + sides, { 0, sides });
	}
	const Ref<TileSet> set = CreateRef<TileSet>(tiles);
	TileCells cells;
	TileStroke stroke;

	// A drag across three cells: the middle joins both sides, the ends one each.
	stroke.SetTerrain(set, 0);
	stroke.Begin(TileTool::Paint, 0, { 0, 0 }, cells);
	CHECK(stroke.GetTerrain() == 0);
	stroke.MoveTo({ 2, 0 }, cells);
	CHECK(stroke.End(cells));
	CHECK(stroke.GetTerrain() == -1);		// The next stroke paints tiles unless told again
	CHECK(cells.Get({ 1, 0 }) == 100 + (TerrainBits::E | TerrainBits::W));
	CHECK(cells.Get({ 0, 0 }) == 100 + TerrainBits::E);

	// Erase with the terrain: its neighbors join up again.
	stroke.SetTerrain(set, 0);
	stroke.Begin(TileTool::Erase, 0, { 2, 0 }, cells);
	CHECK(stroke.End(cells));
	CHECK(cells.Get({ 2, 0 }) == -1);
	CHECK(cells.Get({ 1, 0 }) == 100 + TerrainBits::W);

	// A rectangle fills on End; with a negative tile (Shift), it empties.
	stroke.SetTerrain(set, 0);
	stroke.Begin(TileTool::Rectangle, 0, { 0, 2 }, cells);
	stroke.MoveTo({ 1, 3 }, cells);
	CHECK(cells.Get({ 0, 2 }) == -1);
	CHECK(stroke.End(cells));
	CHECK(cells.Get({ 0, 3 }) == 100 + (TerrainBits::E | TerrainBits::S));
	stroke.SetTerrain(set, 0);
	stroke.Begin(TileTool::Rectangle, -1, { 0, 3 }, cells);
	stroke.MoveTo({ 1, 3 }, cells);
	CHECK(stroke.End(cells));
	CHECK(cells.Get({ 0, 2 }) == 100 + TerrainBits::E);

	// A terrain the set doesn't have paints tiles instead.
	stroke.SetTerrain(set, 4);
	CHECK(stroke.GetTerrain() == -1);
	stroke.Cancel();
}
