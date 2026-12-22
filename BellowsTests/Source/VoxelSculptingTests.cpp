#include <doctest/doctest.h>

#include "VoxelSculpting.h"

#include "Bellows/Scene/VoxelData.h"

#include <glm/gtc/matrix_transform.hpp>

#include <optional>

using namespace Bellows;
using namespace Bellows::VoxelSculpting;

namespace {

	// A 40 by 24 by 40 grid with a floor 8 voxels deep of material 1.
	VoxelData MakeFloor()
	{
		VoxelData data({ 40, 24, 40 });
		data.SetBox(glm::vec3(0.0f), glm::vec3(40.0f, 8.0f, 40.0f), 1, false);
		return data;
	}

	// The voxel straight down from above a grid column.
	VoxelHit HitFromAbove(const VoxelData& data, float x, float z)
	{
		const std::optional<VoxelHit> hit = RayToVoxels(data, GridPlace {}, { x, 50.0f, z }, { 0.0f, -1.0f, 0.0f });
		REQUIRE(hit.has_value());
		return *hit;
	}

	int Height(const VoxelData& data, int x, int z)
	{
		int top = -1;
		for (int y = 0; y < data.GetSize().y; y++)
			if (data.Get({ x, y, z }).IsSolid())
				top = y;
		return top;
	}

}

TEST_CASE("Voxel tools find the voxel under the mouse through the terrain's transform")
{
	const VoxelData data = MakeFloor();
	const VoxelHit hit = HitFromAbove(data, 10.5f, 20.5f);
	CHECK(hit.Voxel == glm::ivec3(10, 7, 20));
	CHECK(hit.Face == glm::ivec3(0, 1, 0));
	CHECK(hit.Point.y == doctest::Approx(8.0f));

	// Moved, centered and scaled the way a Voxel Terrain places its grid: half-meter voxels, entity at (100, 5, 0).
	const glm::mat4 world = glm::translate(glm::mat4(1.0f), glm::vec3(100.0f, 5.0f, 0.0f));
	const GridPlace place = GridPlace::Make(world, glm::vec3(-10.0f, 0.0f, -10.0f), 0.5f);
	CHECK(place.MetersPerVoxel == doctest::Approx(0.5f));
	const std::optional<VoxelHit> moved = RayToVoxels(data, place, { 100.25f, 40.0f, 0.25f }, { 0.0f, -1.0f, 0.0f });
	REQUIRE(moved.has_value());
	CHECK(moved->Voxel == glm::ivec3(20, 7, 20));
	CHECK(place.WorldPoint(moved->Point).y == doctest::Approx(9.0f));
	// From the side, the face it came in through points back at the ray.
	const std::optional<VoxelHit> side = RayToVoxels(data, GridPlace {}, { -5.0f, 3.5f, 4.5f }, { 1.0f, 0.0f, 0.0f });
	REQUIRE(side.has_value());
	CHECK(side->Voxel == glm::ivec3(0, 3, 4));
	CHECK(side->Face == glm::ivec3(-1, 0, 0));
	CHECK_FALSE(RayToVoxels(data, GridPlace {}, { 5.0f, 50.0f, 5.0f }, { 0.0f, 1.0f, 0.0f }).has_value());
}

TEST_CASE("Place and Remove change one block a stroke, and the stroke's patch undoes and redoes it")
{
	VoxelData data = MakeFloor();
	BrushSettings brush;
	brush.Material = 2;
	const VoxelHit hit = HitFromAbove(data, 5.5f, 5.5f);

	VoxelStroke stroke;
	stroke.Begin(VoxelTool::Place, 7, "Voxels/Test.bvoxel", hit, brush);
	CHECK(stroke.Step(data, hit, brush, 2.0f, false, 1.0f / 60.0f).Min == glm::ivec3(5, 8, 5));
	// Held down, the next frames hit the new block, and nothing more is placed.
	CHECK(stroke.Step(data, HitFromAbove(data, 5.5f, 5.5f), brush, 2.0f, false, 1.0f / 60.0f).IsEmpty());
	const std::optional<VoxelPatch> placed = stroke.End(data);
	REQUIRE(placed.has_value());
	CHECK(placed->Path == "Voxels/Test.bvoxel");
	CHECK(data.Get({ 5, 8, 5 }) == Voxel { 2, 255 });
	CHECK(data.Get({ 5, 9, 5 }) == Voxel {});

	const VoxelPatch redo = placed->CaptureLike(data);
	const uint64_t version = data.GetChunkVersion({ 0, 0, 0 });
	placed->Apply(data);
	CHECK(data.Get({ 5, 8, 5 }) == Voxel {});
	CHECK(data.GetChunkVersion({ 0, 0, 0 }) > version);
	redo.Apply(data);
	CHECK(data.Get({ 5, 8, 5 }) == Voxel { 2, 255 });

	stroke.Begin(VoxelTool::Remove, 7, "Voxels/Test.bvoxel", HitFromAbove(data, 5.5f, 5.5f), brush);
	stroke.Step(data, HitFromAbove(data, 5.5f, 5.5f), brush, 2.0f, false, 1.0f / 60.0f);
	CHECK(stroke.End(data).has_value());
	CHECK(data.Get({ 5, 8, 5 }) == Voxel {});
	CHECK(data.Get({ 5, 7, 5 }).IsSolid());

	// A stroke that changes nothing leaves no undo step: placing past the top of the grid.
	VoxelData full({ 4, 4, 4 });
	full.SetBox(glm::vec3(0.0f), glm::vec3(4.0f), 1, false);
	stroke.Begin(VoxelTool::Place, 7, "Voxels/Full.bvoxel", HitFromAbove(full, 1.5f, 1.5f), brush);
	stroke.Step(full, HitFromAbove(full, 1.5f, 1.5f), brush, 2.0f, false, 1.0f / 60.0f);
	CHECK_FALSE(stroke.End(full).has_value());
}

TEST_CASE("Add, Dig and Paint work in a ball; a stroke across chunks undoes all of them")
{
	VoxelData data = MakeFloor();
	const VoxelData original = data;
	BrushSettings brush;
	brush.Material = 3;

	// A dig dragged from one chunk into the next (chunks are 32 voxels wide).
	VoxelStroke stroke;
	stroke.Begin(VoxelTool::Dig, 1, "Voxels/A.bvoxel", HitFromAbove(data, 28.5f, 10.5f), brush);
	for (float x = 28.5f; x <= 36.5f; x += 1.0f)
		stroke.Step(data, HitFromAbove(data, x, 10.5f), brush, 3.0f, false, 1.0f / 60.0f);
	const std::optional<VoxelPatch> dug = stroke.End(data);
	REQUIRE(dug.has_value());
	CHECK(dug->Chunks.size() >= 2);
	CHECK(Height(data, 28, 10) < 7);
	CHECK(Height(data, 36, 10) < 7);
	CHECK(Height(data, 20, 10) == 7);
	dug->Apply(data);
	CHECK(data.Serialize() == original.Serialize());

	stroke.Begin(VoxelTool::Add, 1, "Voxels/A.bvoxel", HitFromAbove(data, 20.5f, 20.5f), brush);
	stroke.Step(data, HitFromAbove(data, 20.5f, 20.5f), brush, 3.0f, false, 1.0f / 60.0f);
	REQUIRE(stroke.End(data).has_value());
	CHECK(data.Get({ 20, 10, 20 }).Material == 3);
	CHECK(Height(data, 20, 20) == 10);

	// A drag of Add runs along the plane it started on, not up onto the ball it just added.
	VoxelData ridge = MakeFloor();
	CHECK(KeepsToStartPlane(VoxelTool::Add));
	CHECK(KeepsToStartPlane(VoxelTool::Dig));
	CHECK_FALSE(KeepsToStartPlane(VoxelTool::Paint));
	stroke.Begin(VoxelTool::Add, 1, "Voxels/R.bvoxel", HitFromAbove(ridge, 10.5f, 10.5f), brush);
	for (float x = 10.5f; x <= 20.5f; x += 1.0f)
	{
		// A ray slanting down toward the far side, as from a camera.
		const std::optional<VoxelHit> along = stroke.OnStartPlane(GridPlace {}, { x - 20.0f, 28.0f, 10.5f }, { 1.0f, -1.0f, 0.0f });
		REQUIRE(along.has_value());
		CHECK(along->Point.y == doctest::Approx(8.0f));
		CHECK(along->Point.x == doctest::Approx(x));
		stroke.Step(ridge, *along, brush, 2.0f, false, 1.0f / 60.0f);
	}
	CHECK_FALSE(stroke.OnStartPlane(GridPlace {}, { 0.0f, 28.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }).has_value());
	REQUIRE(stroke.End(ridge).has_value());
	CHECK(Height(ridge, 15, 10) == 9);
	CHECK(Height(ridge, 20, 10) == 9);

	// Paint changes only what's solid, and keeps how full each voxel is.
	data.Set({ 5, 7, 5 }, { 1, 100 });
	CHECK(!Paint(data, { 5.5f, 7.5f, 5.5f }, 1.5f, 2).IsEmpty());
	CHECK(data.Get({ 5, 7, 5 }) == Voxel { 2, 100 });
	CHECK(data.Get({ 5, 6, 5 }).Material == 2);
	CHECK(data.Get({ 5, 8, 5 }) == Voxel {});
	CHECK(data.Get({ 9, 7, 5 }).Material == 1);
}

TEST_CASE("Smooth rounds off bumps and fills dips; Flatten levels to where the stroke started")
{
	// Blocky: a one-voxel spike and a one-voxel pit both go.
	VoxelData data = MakeFloor();
	data.Set({ 10, 8, 10 }, { 2, 255 });
	data.Set({ 20, 7, 20 }, {});
	CHECK(!Smooth(data, { 10.5f, 8.0f, 10.5f }, 2.0f, 1.0f, false).IsEmpty());
	CHECK(!data.Get({ 10, 8, 10 }).IsSolid());
	Smooth(data, { 20.5f, 7.5f, 20.5f }, 2.0f, 1.0f, false);
	CHECK(data.Get({ 20, 7, 20 }).Material == 1);
	// Flat ground stays as it is, the bottom included.
	const VoxelData flat = MakeFloor();
	VoxelData copy = flat;
	CHECK(Smooth(copy, { 20.5f, 1.0f, 20.5f }, 4.0f, 1.0f, false).IsEmpty());

	// Smooth style: fill moves toward the voxels around it, a little at a time.
	VoxelData soft = MakeFloor();
	soft.Set({ 10, 8, 10 }, { 1, 255 });
	Smooth(soft, { 10.5f, 8.5f, 10.5f }, 2.0f, 0.5f, true);
	const Voxel spike = soft.Get({ 10, 8, 10 });
	CHECK(spike.Fill < 255);
	CHECK(spike.Fill > 60);
	CHECK(soft.Get({ 11, 8, 10 }).IsSolid());	// The air beside it takes some of it, as the spike's material
	CHECK(soft.Get({ 11, 8, 10 }).Material == 1);

	// Flatten: from a stroke started on a block at height 12, a hill is cut and a hole filled to 12.
	VoxelData ground = MakeFloor();
	ground.SetBox(glm::vec3(5.0f, 8.0f, 5.0f), glm::vec3(15.0f, 16.0f, 15.0f), 2, false);
	BrushSettings brush;
	brush.Material = 3;
	VoxelHit start;
	start.Voxel = { 10, 11, 10 };
	start.Point = { 10.5f, 12.0f, 10.5f };
	VoxelStroke stroke;
	stroke.Begin(VoxelTool::Flatten, 1, "Voxels/F.bvoxel", start, brush);
	stroke.Step(ground, start, brush, 3.0f, false, 1.0f / 60.0f);
	VoxelHit low = start;
	low.Point = { 25.5f, 8.0f, 25.5f };
	stroke.Step(ground, low, brush, 3.0f, false, 1.0f / 60.0f);
	REQUIRE(stroke.End(ground).has_value());
	CHECK(Height(ground, 10, 10) == 11);
	CHECK(ground.Get({ 10, 11, 10 }).Material == 2);		// What was there keeps its material
	CHECK(Height(ground, 25, 25) == 11);
	CHECK(ground.Get({ 25, 10, 25 }).Material == 3);		// What's filled in is the brush's

	// Smooth style flattening leaves the level halfway through the top voxel.
	VoxelData smoothGround = MakeFloor();
	Flatten(smoothGround, { 20.0f, 8.0f, 20.0f }, 3.0f, 10.25f, 1, true);
	CHECK(smoothGround.Get({ 20, 9, 20 }).Fill == 255);
	CHECK(smoothGround.Get({ 20, 10, 20 }).Fill == static_cast<uint8_t>(std::lround(0.25f * 255.0f)));
	CHECK(smoothGround.Get({ 20, 11, 20 }) == Voxel {});
}

TEST_CASE("Box strokes fill up from the faces clicked or empty down into the voxels clicked")
{
	VoxelData data = MakeFloor();
	BrushSettings brush;
	brush.Material = 2;
	brush.BoxHeight = 3;

	VoxelStroke stroke;
	const VoxelHit a = HitFromAbove(data, 2.5f, 2.5f), b = HitFromAbove(data, 6.5f, 4.5f);
	stroke.Begin(VoxelTool::Box, 1, "Voxels/B.bvoxel", a, brush);
	stroke.Step(data, b, brush, 1.0f, false, 1.0f / 60.0f);
	// Nothing changes until the mouse lets go; meanwhile the box can be drawn.
	CHECK(!data.Get({ 2, 8, 2 }).IsSolid());
	REQUIRE(stroke.GetBox().has_value());
	CHECK(stroke.GetBox()->Min == glm::ivec3(2, 8, 2));
	CHECK(stroke.GetBox()->Max == glm::ivec3(6, 10, 4));
	REQUIRE(stroke.End(data).has_value());
	CHECK(data.Get({ 2, 8, 2 }) == Voxel { 2, 255 });
	CHECK(data.Get({ 6, 10, 4 }) == Voxel { 2, 255 });
	CHECK(!data.Get({ 6, 11, 4 }).IsSolid());
	CHECK(!data.Get({ 7, 8, 4 }).IsSolid());
	CHECK(!stroke.GetBox().has_value());

	brush.BoxFill = false;
	brush.BoxHeight = 2;
	stroke.Begin(VoxelTool::Box, 1, "Voxels/B.bvoxel", HitFromAbove(data, 20.5f, 20.5f), brush);
	stroke.Step(data, HitFromAbove(data, 22.5f, 21.5f), brush, 1.0f, false, 1.0f / 60.0f);
	REQUIRE(stroke.End(data).has_value());
	CHECK(Height(data, 20, 20) == 5);
	CHECK(Height(data, 22, 21) == 5);
	CHECK(Height(data, 23, 21) == 7);
}

TEST_CASE("Voxel chunks are captured and put back with their damage, moving the versions of the chunks beside them")
{
	VoxelData data({ 70, 20, 40 });
	data.SetBox(glm::vec3(0.0f), glm::vec3(70.0f, 5.0f, 40.0f), 1, false);
	data.SetDamage({ 38, 4, 4 }, 2);
	const VoxelChunkState kept = data.CaptureChunk({ 1, 0, 0 });
	CHECK(kept.Damage.size() == 1);
	CHECK(data.ChunksIn({ { 30, 0, 0 }, { 40, 3, 3 } }).size() == 2);
	CHECK(data.ChunksIn({ { 1, 1, 1 }, { 0, 0, 0 } }).empty());

	data.SetSphere({ 40.0f, 4.0f, 4.0f }, 3.0f, 0, false);
	CHECK(data.GetDamage({ 38, 4, 4 }) == 0);
	const uint64_t neighbor = data.GetChunkVersion({ 0, 0, 0 });
	const uint64_t far = data.GetChunkVersion({ 2, 0, 1 });
	data.RestoreChunk(kept);
	CHECK(data.Get({ 40, 4, 4 }).IsSolid());
	CHECK(data.GetDamage({ 38, 4, 4 }) == 2);
	CHECK(data.GetChunkVersion({ 0, 0, 0 }) > neighbor);
	CHECK(data.GetChunkVersion({ 2, 0, 1 }) > far);
	// A chunk outside the grid, or a damaged state, is let go.
	VoxelChunkState outside = kept;
	outside.Chunk = { 9, 0, 0 };
	data.RestoreChunk(outside);
	VoxelChunkState broken = kept;
	broken.Voxels.resize(5);
	data.RestoreChunk(broken);
	CHECK(data.Get({ 40, 4, 4 }).IsSolid());
}
