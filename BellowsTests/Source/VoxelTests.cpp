#include <doctest/doctest.h>

#include "TestUtilities.h"

#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Core/Application.h"
#include "Bellows/Physics/PhysicsWorld.h"
#include "Bellows/Renderer/Image.h"
#include "Bellows/Renderer/RenderDevice.h"
#include "Bellows/Renderer/Renderer.h"
#include "Bellows/Renderer/SceneRenderer.h"
#include "Bellows/Scene/Components.h"
#include "Bellows/Scene/Entity.h"
#include "Bellows/Scene/Scene.h"
#include "Bellows/Scene/SceneSerializer.h"
#include "Bellows/Scene/VoxelData.h"
#include "Bellows/Scene/VoxelGenerator.h"
#include "Bellows/Scene/VoxelMesher.h"
#include "Bellows/Scene/VoxelRenderData.h"
#include "Bellows/Scripting/ScriptEngine.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <map>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

using namespace Bellows;

namespace {

	constexpr float c_Pi = 3.14159265f;

	void Run(Scene& scene, int frames)
	{
		for (int i = 0; i < frames; i++)
			scene.OnUpdateRuntime(Timestep(1.0f / 60.0f));
	}

	// Every triangle of some chunks' meshes, in grid units.
	struct Triangle
	{
		glm::vec3 Points[3];
		glm::vec3 Normals[3];
	};

	std::vector<Triangle> Triangles(const std::vector<VoxelMeshPart>& parts)
	{
		std::vector<Triangle> triangles;
		for (const VoxelMeshPart& part : parts)
			for (size_t i = 0; i + 2 < part.Indices.size(); i += 3)
			{
				Triangle triangle;
				for (int corner = 0; corner < 3; corner++)
				{
					triangle.Points[corner] = part.Vertices[part.Indices[i + corner]].Position;
					triangle.Normals[corner] = part.Vertices[part.Indices[i + corner]].Normal;
				}
				triangles.push_back(triangle);
			}
		return triangles;
	}

	std::vector<Triangle> AllChunks(const VoxelData& data, VoxelStyle style)
	{
		std::vector<Triangle> triangles;
		const glm::ivec3 count = data.GetChunkCount();
		for (int z = 0; z < count.z; z++)
			for (int y = 0; y < count.y; y++)
				for (int x = 0; x < count.x; x++)
				{
					const std::vector<Triangle> chunk = Triangles(VoxelMesher::BuildChunk(data, { x, y, z }, style, 1.0f, glm::vec3(0.0f)));
					triangles.insert(triangles.end(), chunk.begin(), chunk.end());
				}
		return triangles;
	}

	// A closed surface has every edge in exactly two triangles, once each way.
	bool IsClosed(const std::vector<Triangle>& triangles)
	{
		auto key = [](glm::vec3 p) { return std::make_tuple(std::lround(p.x * 4096.0f), std::lround(p.y * 4096.0f), std::lround(p.z * 4096.0f)); };
		std::map<std::pair<std::tuple<long, long, long>, std::tuple<long, long, long>>, int> edges;
		for (const Triangle& triangle : triangles)
			for (int i = 0; i < 3; i++)
				edges[{ key(triangle.Points[i]), key(triangle.Points[(i + 1) % 3]) }]++;
		for (const auto& [edge, count] : edges)
		{
			const auto reverse = edges.find({ edge.second, edge.first });
			if (count != 1 || reverse == edges.end() || reverse->second != 1)
				return false;
		}
		return !triangles.empty();
	}

	glm::vec3 FaceNormal(const Triangle& triangle)
	{
		return glm::cross(triangle.Points[1] - triangle.Points[0], triangle.Points[2] - triangle.Points[0]);
	}

}

TEST_CASE("Voxel data keeps materials and fill, digs and fills shapes, counts damage and marks the chunks it changed")
{
	VoxelData data({ 70, 40, 33 });
	CHECK(data.GetSize() == glm::ivec3(70, 40, 33));
	CHECK(data.GetChunkCount() == glm::ivec3(3, 2, 2));
	CHECK(VoxelData({ 0, 999, -4 }).GetSize() == glm::ivec3(1, 256, 1));
	CHECK(data.CountSolid() == 0);

	// Air is material 0 and fill 0 together.
	CHECK(data.Set({ 5, 5, 5 }, { 2, 255 }));
	CHECK(data.Get({ 5, 5, 5 }) == Voxel { 2, 255 });
	CHECK(data.Set({ 6, 5, 5 }, { 3, 0 }));
	CHECK(data.Get({ 6, 5, 5 }) == Voxel {});
	CHECK_FALSE(data.Set({ 70, 0, 0 }, { 1, 255 }));
	CHECK(data.Get({ -1, 0, 0 }) == Voxel {});
	CHECK(data.CountSolid() == 1);

	// A change bumps its chunk, and a neighbor's when it's within reach of that chunk's surface.
	const uint64_t before0 = data.GetChunkVersion({ 0, 0, 0 }), before1 = data.GetChunkVersion({ 1, 0, 0 });
	data.Set({ 10, 10, 10 }, { 1, 255 });
	CHECK(data.GetChunkVersion({ 0, 0, 0 }) > before0);
	CHECK(data.GetChunkVersion({ 1, 0, 0 }) == before1);
	data.Set({ 31, 10, 10 }, { 1, 255 });
	CHECK(data.GetChunkVersion({ 1, 0, 0 }) > before1);

	// A hard-edged ball holds about its volume of voxels; digging a smaller one inside leaves a shell.
	VoxelData ball({ 40, 40, 40 });
	const VoxelBox filled = ball.SetSphere({ 20.0f, 20.0f, 20.0f }, 10.0f, 1, false);
	CHECK_FALSE(filled.IsEmpty());
	const float volume = 4.0f / 3.0f * c_Pi * 1000.0f;
	CHECK(static_cast<float>(ball.CountSolid()) == doctest::Approx(volume).epsilon(0.03));
	ball.SetSphere({ 20.0f, 20.0f, 20.0f }, 8.0f, 0, false);
	CHECK_FALSE(ball.Get({ 20, 20, 20 }).IsSolid());
	CHECK(ball.Get({ 20, 20, 10 }).IsSolid());

	// A soft edge partly fills the voxels it crosses.
	VoxelData soft({ 20, 20, 20 });
	soft.SetSphere({ 10.0f, 10.0f, 10.0f }, 5.0f, 2, true);
	CHECK(soft.Get({ 10, 10, 10 }).Fill == 255);
	const Voxel edge = soft.Get({ 14, 10, 10 });		// Its middle, 14.5, is 4.5 from the center: half inside
	CHECK(edge.Material == 2);
	CHECK(edge.Fill > 100);
	CHECK(edge.Fill < 255);
	CHECK_FALSE(soft.Get({ 16, 10, 10 }).IsSolid());

	// Filling over another material takes it over where the shape covers most of a voxel.
	soft.SetBox({ 0.0f, 0.0f, 0.0f }, { 20.0f, 10.0f, 20.0f }, 3, false);
	CHECK(soft.Get({ 10, 5, 10 }).Material == 3);
	CHECK(soft.Get({ 10, 12, 10 }).Material == 2);

	// Damage stays until the voxel changes.
	ball.SetDamage({ 20, 20, 10 }, 2);
	CHECK(ball.GetDamage({ 20, 20, 10 }) == 2);
	ball.SetDamage({ 20, 20, 20 }, 5);		// Air takes no damage
	CHECK(ball.GetDamage({ 20, 20, 20 }) == 0);
	ball.Set({ 20, 20, 10 }, { 3, 255 });
	CHECK(ball.GetDamage({ 20, 20, 10 }) == 0);

	// A ray finds the first solid voxel and the face it came in through.
	glm::ivec3 voxel(0), face(0);
	REQUIRE(ball.Raycast({ 20.5f, 20.5f, -5.0f }, { 0.0f, 0.0f, 1.0f }, 100.0f, voxel, face));
	CHECK(voxel == glm::ivec3(20, 20, 10));
	CHECK(face == glm::ivec3(0, 0, -1));
	REQUIRE(ball.Raycast({ 20.5f, 60.0f, 20.5f }, { 0.0f, -1.0f, 0.0f }, 100.0f, voxel, face));
	CHECK(voxel == glm::ivec3(20, 29, 20));
	CHECK(face == glm::ivec3(0, 1, 0));
	// From inside the hollow, it finds the shell's inside.
	REQUIRE(ball.Raycast({ 20.5f, 20.5f, 20.5f }, { 1.0f, 0.0f, 0.0f }, 100.0f, voxel, face));
	CHECK(voxel.x == 28);
	CHECK(face == glm::ivec3(-1, 0, 0));
	CHECK_FALSE(ball.Raycast({ 20.5f, 20.5f, 20.5f }, { 1.0f, 0.0f, 0.0f }, 5.0f, voxel, face));
	CHECK_FALSE(ball.Raycast({ -5.0f, 60.0f, -5.0f }, { 0.0f, 1.0f, 0.0f }, 100.0f, voxel, face));
}

TEST_CASE("The voxel generator makes the same hills for the same seed, in layers over solid ground, with caves only under the dirt")
{
	using namespace Bellows;

	// Noise is smooth, stays near -1 to 1, and differs by seed.
	float lowest = 0.0f, highest = 0.0f, biggestStep = 0.0f;
	for (int i = 0; i < 4000; i++)
	{
		const float x = static_cast<float>(i) * 0.037f, y = static_cast<float>(i % 97) * 0.11f;
		const float value = VoxelGenerator::Noise2D(x, y, 5);
		lowest = std::min(lowest, value);
		highest = std::max(highest, value);
		biggestStep = std::max(biggestStep, std::abs(VoxelGenerator::Noise2D(x + 0.01f, y, 5) - value));
		CHECK(std::abs(VoxelGenerator::Noise3D(x, y, x * 0.5f, 5)) <= 1.01f);
	}
	CHECK(lowest >= -1.05f);
	CHECK(highest <= 1.05f);
	CHECK(lowest < -0.5f);
	CHECK(highest > 0.5f);
	CHECK(biggestStep < 0.05f);
	CHECK(VoxelGenerator::Noise2D(3.3f, 4.4f, 1) != VoxelGenerator::Noise2D(3.3f, 4.4f, 2));

	const glm::ivec3 size(80, 40, 72);
	VoxelGenerateSettings settings;
	settings.Seed = 42;
	settings.HillHeight = 12.0f;
	settings.Caves = 0.0f;
	VoxelData plain(size);
	VoxelGenerator::Generate(plain, settings, 3, false);

	// The surface is where the generator says, within the hill height of 40 percent of the way up, with grass
	// on top, dirt under it, then stone, and solid all the way down.
	float lowestTop = 1e9f, highestTop = 0.0f;
	for (int z = 0; z < size.z; z += 7)
		for (int x = 0; x < size.x; x += 5)
		{
			const float height = VoxelGenerator::SurfaceHeight(settings, size, x, z);
			lowestTop = std::min(lowestTop, height);
			highestTop = std::max(highestTop, height);
			int top = -1;
			for (int y = size.y - 1; y >= 0 && top < 0; y--)
				top = plain.Get({ x, y, z }).IsSolid() ? y : -1;
			REQUIRE(top >= 0);
			CHECK(std::abs(static_cast<float>(top) + 0.5f - height) <= 1.0f);
			CHECK(plain.Get({ x, top, z }).Material == 1);
			CHECK(plain.Get({ x, top - 2, z }).Material == 2);
			CHECK(plain.Get({ x, top - 7, z }).Material == 3);
			for (int y = 0; y <= top; y++)
				CHECK(plain.Get({ x, y, z }).Fill == 255);
		}
	CHECK(lowestTop >= 16.0f - 6.0f);
	CHECK(highestTop <= 16.0f + 6.0f);
	CHECK(highestTop - lowestTop > 4.0f);

	// The same seed makes the same grid; another seed, other hills.
	VoxelData again(size);
	VoxelGenerator::Generate(again, settings, 3, false);
	CHECK(again.Serialize() == plain.Serialize());
	VoxelGenerateSettings other = settings;
	other.Seed = 43;
	VoxelData different(size);
	VoxelGenerator::Generate(different, other, 3, false);
	CHECK(different.Serialize() != plain.Serialize());

	// Bumpier land changes height more from one column to the next.
	auto roughness = [&size](const VoxelGenerateSettings& chosen)
	{
		float change = 0.0f;
		for (int x = 0; x + 1 < size.x; x++)
			change += std::abs(VoxelGenerator::SurfaceHeight(chosen, size, x + 1, 9) - VoxelGenerator::SurfaceHeight(chosen, size, x, 9));
		return change;
	};
	VoxelGenerateSettings gentle = settings, bumpy = settings;
	gentle.Bumpiness = 0.0f;
	bumpy.Bumpiness = 1.0f;
	CHECK(roughness(bumpy) > roughness(gentle) * 2.0f);

	// Caves hollow the stone, never the bottom layer or the grass and dirt, and more caves hollow more.
	auto hollow = [&](float caves, VoxelData& into)
	{
		VoxelGenerateSettings chosen = settings;
		chosen.Caves = caves;
		VoxelGenerator::Generate(into, chosen, 3, false);
		int count = 0;
		for (int z = 0; z < size.z; z++)
			for (int x = 0; x < size.x; x++)
			{
				const float height = VoxelGenerator::SurfaceHeight(chosen, size, x, z);
				CHECK(into.Get({ x, 0, z }).IsSolid());
				for (int y = 1; y < size.y; y++)
				{
					const float below = height - (static_cast<float>(y) + 0.5f);
					if (below > 0.0f && !into.Get({ x, y, z }).IsSolid())
					{
						CHECK(below > 4.0f);
						count++;
					}
				}
			}
		return count;
	};
	VoxelData someCaves(size), manyCaves(size);
	const int some = hollow(0.3f, someCaves), many = hollow(1.0f, manyCaves);
	CHECK(some > 50);
	CHECK(many > some * 2);
	CHECK(manyCaves.CountSolid() < plain.CountSolid());

	// Nothing floats: every solid voxel joins the bottom layer through solid voxels, face to face.
	auto floating = [&size](const VoxelData& grid)
	{
		std::vector<uint8_t> reached(static_cast<size_t>(size.x) * size.y * size.z, 0);
		auto at = [&size](glm::ivec3 v) { return (static_cast<size_t>(v.z) * size.y + v.y) * size.x + v.x; };
		std::vector<glm::ivec3> open;
		for (int z = 0; z < size.z; z++)
			for (int x = 0; x < size.x; x++)
				if (grid.Get({ x, 0, z }).IsSolid())
				{
					reached[at({ x, 0, z })] = 1;
					open.push_back({ x, 0, z });
				}
		const glm::ivec3 steps[6] = { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 } };
		while (!open.empty())
		{
			const glm::ivec3 here = open.back();
			open.pop_back();
			for (const glm::ivec3& step : steps)
			{
				const glm::ivec3 next = here + step;
				if (grid.Contains(next) && !reached[at(next)] && grid.Get(next).IsSolid())
				{
					reached[at(next)] = 1;
					open.push_back(next);
				}
			}
		}
		size_t joined = 0;
		for (uint8_t value : reached)
			joined += value;
		return grid.CountSolid() - joined;
	};
	CHECK(floating(manyCaves) == 0);
	VoxelData smoothCaves(size);
	VoxelGenerateSettings caved = settings;
	caved.Caves = 1.0f;
	caved.Bumpiness = 1.0f;
	VoxelGenerator::Generate(smoothCaves, caved, 3, true);
	CHECK(floating(smoothCaves) == 0);
	MESSAGE("Hollowed under the dirt: ", some, " voxels at caves 0.3, ", many, " at caves 1");

	// A smooth terrain gets part-filled voxels at the surface; fewer materials than layers use the last one.
	VoxelData smooth(size);
	VoxelGenerator::Generate(smooth, settings, 1, true);
	int partial = 0;
	for (int x = 0; x < size.x; x++)
		for (int y = 0; y < size.y; y++)
		{
			const Voxel voxel = smooth.Get({ x, y, 20 });
			CHECK((voxel.Material == 0 || voxel.Material == 1));
			partial += voxel.IsSolid() && voxel.Fill < 255 ? 1 : 0;
		}
	CHECK(partial > size.x / 2);

	// Generating replaces every voxel and the damage, and moves every chunk's version.
	VoxelData used(size);
	used.SetSphere({ 40.0f, 35.0f, 36.0f }, 3.0f, 2, false);
	used.SetDamage({ 40, 35, 36 }, 1);
	const uint64_t version = used.GetChunkVersion({ 0, 0, 0 });
	VoxelGenerator::Generate(used, settings, 3, false);
	CHECK(used.Serialize() == plain.Serialize());
	CHECK(used.GetDamage({ 40, 35, 36 }) == 0);
	CHECK(used.GetChunkVersion({ 0, 0, 0 }) != version);
	CHECK(used.GetChunkVersion({ 2, 1, 2 }) != version);

	// Undo puts a grid back with CopyFrom, which moves every chunk's version on.
	const uint64_t generated = used.GetChunkVersion({ 1, 0, 1 });
	VoxelData empty(size);
	used.CopyFrom(empty);
	CHECK(used.CountSolid() == 0);
	CHECK(used.GetChunkVersion({ 1, 0, 1 }) > generated);
	used.CopyFrom(plain);
	CHECK(used.Serialize() == plain.Serialize());
}

TEST_CASE("Voxel files keep every voxel and the damage, and damaged files are refused with a reason")
{
	VoxelData data({ 50, 20, 40 });
	data.SetBox({ 0.0f, 0.0f, 0.0f }, { 50.0f, 5.0f, 40.0f }, 2, false);
	data.SetSphere({ 25.0f, 5.0f, 20.0f }, 6.0f, 1, true);
	data.SetDamage({ 3, 2, 3 }, 4);
	const std::vector<uint8_t> bytes = data.Serialize();
	// Whole chunks of one voxel are a few bytes, not 32 KB.
	CHECK(bytes.size() < 60000);

	std::string error;
	const Ref<VoxelData> loaded = VoxelData::Deserialize(bytes, error);
	REQUIRE(loaded);
	CHECK(error.empty());
	CHECK(loaded->GetSize() == data.GetSize());
	bool same = true;
	for (int z = 0; z < 40 && same; z++)
		for (int y = 0; y < 20 && same; y++)
			for (int x = 0; x < 50 && same; x++)
				same = loaded->Get({ x, y, z }) == data.Get({ x, y, z });
	CHECK(same);
	CHECK(loaded->GetDamage({ 3, 2, 3 }) == 4);

	std::vector<uint8_t> wrong = bytes;
	wrong[0] = 'X';
	CHECK_FALSE(VoxelData::Deserialize(wrong, error));
	CHECK(error == "It isn't a voxel terrain file (.bvoxel)");
	std::vector<uint8_t> cut(bytes.begin(), bytes.begin() + static_cast<std::ptrdiff_t>(bytes.size() / 2));
	CHECK_FALSE(VoxelData::Deserialize(cut, error));
	CHECK(error == "The voxel terrain file is damaged");
}

TEST_CASE("Blocky voxel meshes are closed, face outward, and sort their faces into top, side and bottom by material")
{
	VoxelData data({ 64, 8, 8 });
	data.Set({ 2, 2, 2 }, { 1, 255 });
	std::vector<VoxelMeshPart> parts = VoxelMesher::BuildChunk(data, { 0, 0, 0 }, VoxelStyle::Blocky, 0.5f, { 10.0f, 0.0f, 0.0f });
	// One cube: a top, four sides and a bottom, in a voxel half a meter across placed at (10, 0, 0).
	REQUIRE(parts.size() == 3);
	CHECK(parts[0].Face == VoxelFace::Top);
	CHECK(parts[1].Face == VoxelFace::Side);
	CHECK(parts[2].Face == VoxelFace::Bottom);
	CHECK(parts[0].Indices.size() == 6);
	CHECK(parts[1].Indices.size() == 24);
	CHECK(parts[0].Vertices[0].Position.y == doctest::Approx(1.5f));
	CHECK(parts[0].Vertices[0].Position.x >= 11.0f);
	CHECK(parts[0].Vertices[0].Position.x <= 11.5f);
	const std::vector<Triangle> cube = Triangles(parts);
	CHECK(IsClosed(cube));
	for (const Triangle& triangle : cube)
		CHECK(glm::dot(FaceNormal(triangle), triangle.Normals[0]) > 0.0f);

	// Two blocks side by side across a chunk edge, of two materials: no faces between them, none missing.
	data.Set({ 31, 4, 4 }, { 1, 255 });
	data.Set({ 32, 4, 4 }, { 2, 255 });
	const std::vector<Triangle> pair = AllChunks(data, VoxelStyle::Blocky);
	CHECK(pair.size() == (6 + 10) * 2);
	std::vector<Triangle> withoutCube;
	for (const Triangle& triangle : pair)
		if (triangle.Points[0].x > 20.0f)
			withoutCube.push_back(triangle);
	CHECK(IsClosed(withoutCube));
	const std::vector<VoxelMeshPart> second = VoxelMesher::BuildChunk(data, { 1, 0, 0 }, VoxelStyle::Blocky, 1.0f, glm::vec3(0.0f));
	REQUIRE_FALSE(second.empty());
	CHECK(second.front().Material == 2);

	// A block against the grid's edge still shows that face: the edge is a wall.
	VoxelData edge({ 4, 4, 4 });
	edge.SetBox({ 0.0f, 0.0f, 0.0f }, { 4.0f, 4.0f, 4.0f }, 1, false);
	CHECK(IsClosed(AllChunks(edge, VoxelStyle::Blocky)));
	CHECK(AllChunks(edge, VoxelStyle::Blocky).size() == 6 * 16 * 2);
}

TEST_CASE("Smooth voxel meshes follow the shape, stay closed across chunks, and shade with outward normals")
{
	// A soft ball centered on the corner where eight chunks meet.
	VoxelData data({ 64, 64, 64 });
	const glm::vec3 center(32.0f, 32.0f, 32.0f);
	data.SetSphere(center, 9.0f, 1, true);
	const std::vector<Triangle> triangles = AllChunks(data, VoxelStyle::Smooth);
	REQUIRE(triangles.size() > 500);
	CHECK(IsClosed(triangles));
	float worst = 0.0f;
	for (const Triangle& triangle : triangles)
	{
		for (int i = 0; i < 3; i++)
		{
			worst = std::max(worst, std::abs(glm::length(triangle.Points[i] - center) - 9.0f));
			CHECK(glm::dot(triangle.Normals[i], triangle.Points[i] - center) > 0.0f);
		}
		CHECK(glm::dot(FaceNormal(triangle), triangle.Points[0] - center) > 0.0f);
	}
	INFO("furthest from the sphere: ", worst, " voxels");
	CHECK(worst < 0.25f);

	// A floor reaching the grid's sides is closed off by them, and its top is the top part.
	VoxelData floor({ 40, 16, 40 });
	floor.SetBox({ 0.0f, 0.0f, 0.0f }, { 40.0f, 4.0f, 40.0f }, 2, true);
	CHECK(IsClosed(AllChunks(floor, VoxelStyle::Smooth)));
	const std::vector<VoxelMeshPart> parts = VoxelMesher::BuildChunk(floor, { 0, 0, 0 }, VoxelStyle::Smooth, 1.0f, glm::vec3(0.0f));
	REQUIRE_FALSE(parts.empty());
	CHECK(parts.front().Face == VoxelFace::Top);
	// Away from the rounded edges the top is flat at the box's top, 4 voxels up.
	int inside = 0;
	for (const Vertex& vertex : parts.front().Vertices)
	{
		if (vertex.Position.x < 3.0f || vertex.Position.z < 3.0f)
			continue;
		inside++;
		CHECK(vertex.Position.y == doctest::Approx(4.0f).epsilon(0.001));
		CHECK(vertex.Normal.y > 0.999f);
	}
	CHECK(inside > 100);
}

TEST_CASE("A voxel terrain's chunk meshes are built again only where voxels changed")
{
	VoxelData data({ 96, 32, 64 });
	data.SetBox({ 0.0f, 0.0f, 0.0f }, { 96.0f, 8.0f, 64.0f }, 1, false);
	VoxelTerrainComponent terrain;
	VoxelRenderData render;
	// 3 by 1 by 2 chunks; all are built the first time, none the next.
	CHECK(render.Update(data, terrain) == 6);
	CHECK(render.Update(data, terrain) == 0);
	REQUIRE(render.GetChunkMesh(0));
	const Mesh* first = render.GetChunkMesh(0).get();
	const uint64_t firstBuild = render.GetChunkBuild(0);

	// A new color changes the look in place, without meshing again.
	terrain.Materials[0].Color = { 1.0f, 0.0f, 0.0f };
	CHECK(render.Update(data, terrain) == 0);
	CHECK(render.GetMaterial(1, VoxelFace::Top)->GetProperties().AlbedoColor == glm::vec4(1.0f, 0.0f, 0.0f, 1.0f));
	CHECK(render.GetChunkMesh(0).get() == first);
	CHECK(render.GetChunkBuild(0) == firstBuild);

	// A hole in the middle of the first chunk rebuilds that chunk alone; one at a chunk's edge, both sides.
	data.SetSphere({ 12.0f, 8.0f, 12.0f }, 3.0f, 0, false);
	CHECK(render.Update(data, terrain) == 1);
	CHECK(render.GetChunkBuild(0) != firstBuild);
	data.SetSphere({ 32.0f, 8.0f, 12.0f }, 2.0f, 0, false);
	CHECK(render.Update(data, terrain) == 2);

	// Another style meshes everything again.
	terrain.Style = VoxelStyle::Smooth;
	CHECK(render.Update(data, terrain) == 6);
}

TEST_CASE("Voxel Terrains keep their settings and materials through saving and loading")
{
	Ref<Scene> scene = CreateRef<Scene>("Voxels");
	Entity entity = scene->CreateEntity("Ground");
	auto& terrain = entity.AddComponent<VoxelTerrainComponent>();
	terrain.VoxelPath = "Voxels/Ground.bvoxel";
	terrain.Size = { 100, 50, 80 };
	terrain.VoxelSize = 0.5f;
	terrain.Style = VoxelStyle::Smooth;
	terrain.Collision = false;
	terrain.Materials.push_back({ "Gold", { 1.0f, 0.8f, 0.1f }, "Textures/Gold.png", "", "Textures/Ore.png", 0.3f, 9 });

	const Json saved = SceneSerializer::SerializeToJson(*scene);
	Ref<Scene> loaded = CreateRef<Scene>();
	REQUIRE(SceneSerializer::DeserializeFromJson(*loaded, saved));
	Entity copy = loaded->FindEntityByName("Ground");
	REQUIRE(copy);
	const auto& read = copy.GetComponent<VoxelTerrainComponent>();
	CHECK(read.VoxelPath == terrain.VoxelPath);
	CHECK(read.Size == terrain.Size);
	CHECK(read.VoxelSize == 0.5f);
	CHECK(read.Style == VoxelStyle::Smooth);
	CHECK_FALSE(read.Collision);
	CHECK(read.Materials == terrain.Materials);
}

TEST_CASE("Bodies stand on a voxel terrain, fall into what's dug, and play changes a copy, not the file")
{
	const std::filesystem::path folder = BellowsTests::GetTestOutputDirectory() / "VoxelProject";
	std::filesystem::remove_all(folder);
	std::filesystem::create_directories(folder / "Voxels");
	AssetManager::SetAssetDirectory(folder);
	{
		// 40 by 20 by 40 voxels of a meter: ground 8 deep.
		Ref<VoxelData> ground = CreateRef<VoxelData>(glm::ivec3(40, 20, 40));
		ground->SetBox({ 0.0f, 0.0f, 0.0f }, { 40.0f, 8.0f, 40.0f }, 1, false);
		REQUIRE(AssetManager::SaveVoxels(ground, "Voxels/Ground.bvoxel"));
		AssetManager::Invalidate("Voxels/Ground.bvoxel");
	}

	Ref<Scene> scene = CreateRef<Scene>("Voxel ground");
	Entity ground = scene->CreateEntity("Ground");
	ground.AddComponent<VoxelTerrainComponent>().VoxelPath = "Voxels/Ground.bvoxel";
	Entity ball = scene->CreateEntity("Ball");
	ball.GetTransform().Translation = { 0.5f, 15.0f, 0.5f };
	ball.AddComponent<RigidBodyComponent>().Type = RigidBodyType::Dynamic;
	ball.AddComponent<SphereColliderComponent>().Radius = 0.5f;

	scene->OnRuntimeStart();
	Run(*scene, 180);
	CHECK(scene->GetWorldTransform(ball)[3].y == doctest::Approx(8.5f).epsilon(0.03));

	// A ray straight down hits the top of the ground, and names the terrain.
	RaycastHit hit;
	REQUIRE(scene->GetPhysicsWorld()->Raycast({ 5.0f, 50.0f, 5.0f }, { 0.0f, -1.0f, 0.0f }, 100.0f, hit));
	CHECK(hit.Entity == ground.GetUUID());
	CHECK(hit.Point.y == doctest::Approx(8.0f).epsilon(0.01));

	// Digging a pit under the resting ball: it wakes and drops to the pit's floor.
	VoxelData* playing = scene->GetEditableVoxelData(ground);
	CHECK(playing != AssetManager::GetVoxels("Voxels/Ground.bvoxel").get());
	playing->SetBox({ 18.0f, 4.0f, 18.0f }, { 23.0f, 8.0f, 23.0f }, 0, false);
	Run(*scene, 180);
	CHECK(scene->GetWorldTransform(ball)[3].y == doctest::Approx(4.5f).epsilon(0.03));
	// The file's voxels are as they were.
	CHECK(AssetManager::GetVoxels("Voxels/Ground.bvoxel")->Get({ 20, 6, 20 }).IsSolid());

	scene->OnRuntimeStop();
	AssetManager::Invalidate("Voxels/Ground.bvoxel");
	AssetManager::SetAssetDirectory({});
}

TEST_CASE("Scripts dig, fill, damage, read and keep voxel terrains, with clear errors")
{
	REQUIRE(ScriptEngine::IsInitialized());
	ScriptEngine::ResetErrorCount();
	const std::filesystem::path folder = BellowsTests::GetTestOutputDirectory() / "VoxelScripts";
	std::filesystem::remove_all(folder);
	std::filesystem::create_directories(folder);
	AssetManager::SetAssetDirectory(folder);

	Ref<Scene> scene = CreateRef<Scene>("Scripted voxels");
	Entity ground = scene->CreateEntity("Ground");
	ground.GetTransform().Translation = { 100.0f, 0.0f, 0.0f };
	auto& terrain = ground.AddComponent<VoxelTerrainComponent>();
	terrain.Size = { 32, 16, 32 };
	ScriptEngine::SetContextScene(scene.get());

	std::string output;
	REQUIRE(ScriptEngine::ExecuteSource(
		"v = bellows.find_entity('Ground').get_component(bellows.VoxelTerrain)\n"
		"print('SIZE', v.grid_size, v.voxel_size, v.style, v.material_count, v.solid_count)\n"
		"print('GET', v.get_voxel(bellows.Vec3(100.5, 1.5, 0.5)), v.get_voxel(bellows.Vec3(100.5, 5.5, 0.5)))\n"
		"gold = v.add_material('Gold', (1, 0.8, 0.1), hits=3)\n"
		"print('GOLD', gold, v.material_count, v.material_number('Gold'), v.material_name(gold), v.material_number('Lava'))\n"
		"v.set_voxel(bellows.Vec3(100.5, 4.5, 0.5), gold)\n"
		"print('HITS', v.hits_left(bellows.Vec3(100.5, 4.5, 0.5)))\n"
		"print('DAMAGE', v.damage(bellows.Vec3(100.5, 4.5, 0.5)), v.damage(bellows.Vec3(100.5, 4.5, 0.5)), v.hits_left(bellows.Vec3(100.5, 4.5, 0.5)))\n"
		"print('BREAK', v.damage(bellows.Vec3(100.5, 4.5, 0.5)), v.get_voxel(bellows.Vec3(100.5, 4.5, 0.5)))\n"
		"before = v.solid_count\n"
		"print('DIG', v.dig_sphere(bellows.Vec3(100, 4, 0), 3), v.solid_count < before)\n"
		"print('FILL', v.fill_box(bellows.Vec3(110, 4, 10), bellows.Vec3(112, 6, 12), 3), v.get_voxel(bellows.Vec3(111, 5, 11)))\n"
		"hit = v.raycast(bellows.Vec3(105.5, 20, 5.5), bellows.Vec3(0, -1, 0), 50)\n"
		"print('RAY', round(hit.point.y, 3), round(hit.normal.y, 3), hit.entity.name)\n"
		"print('MISS', v.raycast(bellows.Vec3(105.5, 20, 5.5), bellows.Vec3(0, 1, 0), 50))\n"
		"c = v.voxel_center(bellows.Vec3(100.2, 1.9, 0.7))\n"
		"print('CENTER', c.x, c.y, c.z)\n"
		"v.create_file('Voxels/Made.bvoxel')\n"
		"print('FILE', v.voxels)\n", output));
	INFO(output);
	// A 32 by 16 by 32 grid with a floor 4 deep, of Grass.
	CHECK(output.find("SIZE Vec3(32, 16, 32) 1.0 blocky 3 4096") != std::string::npos);
	CHECK(output.find("GET 1 0") != std::string::npos);
	CHECK(output.find("GOLD 4 4 4 Gold 0") != std::string::npos);
	CHECK(output.find("HITS 3") != std::string::npos);
	CHECK(output.find("DAMAGE False False 1") != std::string::npos);
	CHECK(output.find("BREAK True 0") != std::string::npos);
	CHECK(output.find("DIG True True") != std::string::npos);
	CHECK(output.find("FILL True 3") != std::string::npos);
	CHECK(output.find("RAY 4.0 1.0 Ground") != std::string::npos);
	CHECK(output.find("MISS None") != std::string::npos);
	CHECK(output.find("CENTER 100.5 1.5 0.5") != std::string::npos);
	CHECK(output.find("FILE Voxels/Made.bvoxel") != std::string::npos);

	// The file holds what the terrain showed.
	AssetManager::Invalidate("Voxels/Made.bvoxel");
	const Ref<VoxelData> made = AssetManager::GetVoxels("Voxels/Made.bvoxel");
	REQUIRE(made);
	CHECK(made->Get({ 27, 5, 27 }).Material == 3);

	for (const char* bad : {
		"v.set_voxel(bellows.Vec3(100, 1, 0), 9)",
		"v.fill_sphere(bellows.Vec3(100, 1, 0), 0, 1)",
		"v.style = 'round'",
		"v.voxel_size = 0",
		"v.grid_size = bellows.Vec3(32, 16, 32)",
		"v.voxels = 'Voxels/Ground.png'" })
	{
		CAPTURE(bad);
		REQUIRE(ScriptEngine::ExecuteSource(std::string("try:\n    ") + bad + "\nexcept ValueError as e:\n    print('REFUSED', e)\n", output));
		CHECK(output.find("REFUSED") != std::string::npos);
	}
	REQUIRE(ScriptEngine::ExecuteSource("try:\n    v.set_voxel(bellows.Vec3(100, 1, 0), 9)\nexcept ValueError as e:\n    print(e)\n", output));
	CHECK(output.find("This Voxel Terrain's materials are numbered 1 to 4, not 9 (0 is air: dig to empty voxels)") != std::string::npos);
	CHECK(ScriptEngine::GetErrorCount() == 0);
	ScriptEngine::SetContextScene(nullptr);
	AssetManager::SetAssetDirectory({});
}

TEST_CASE("[gpu] A voxel terrain draws its blocks and its smooth surface with each material's face colors")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();
	constexpr uint32_t width = 240, height = 160;

	Ref<Scene> scene = CreateRef<Scene>("Rendered voxels");
	SceneRendererSettings& settings = scene->GetSettings().Rendering;
	settings.BloomEnabled = false;
	settings.FXAAEnabled = false;
	settings.Vignette = 0.0f;
	Entity sun = scene->CreateEntity("Sun");
	sun.AddComponent<DirectionalLightComponent>().Intensity = 3.0f;
	sun.GetTransform().SetRotationEuler(glm::radians(glm::vec3(-50.0f, 30.0f, 0.0f)));
	Entity ground = scene->CreateEntity("Ground");
	auto& terrain = ground.AddComponent<VoxelTerrainComponent>();
	terrain.Size = { 24, 12, 24 };
	// One material; its color is set before each picture.
	terrain.Materials = { VoxelMaterial { "Grass", { 1.0f, 1.0f, 1.0f } } };
	VoxelData* data = scene->GetVoxelData(ground);
	REQUIRE(data);
	REQUIRE(data->CountSolid() == 24 * 3 * 24);

	SceneRenderer renderer;
	renderer.SetViewportSize(width, height);
	RenderCamera camera;
	camera.Position = glm::vec3(0.0f, 16.0f, 22.0f);
	camera.View = glm::lookAt(camera.Position, glm::vec3(0.0f, 2.0f, 0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
	camera.Projection = glm::perspective(glm::radians(50.0f), static_cast<float>(width) / height, 0.1f, 200.0f);
	auto render = [&](const char* name)
	{
		for (int frame = 0; frame < 2; frame++)
			scene->OnRender(renderer, camera);
		const Image image = Renderer::ReadbackTexture(renderer.GetFinalImage());
		image.SavePNG(BellowsTests::GetTestOutputDirectory() / name);
		return image;
	};

	// The top faces get the top color: the middle of the view is the floor's top.
	terrain.Materials[0].Color = { 0.1f, 0.8f, 0.1f };
	const Image blocky = render("VoxelBlocky.png");
	const glm::vec4 top = blocky.GetAverageColor(width / 2 - 3, height / 2 - 3, 6, 6);
	INFO("top ", top.r, " ", top.g, " ", top.b);
	CHECK(top.g > top.r + 0.2f);
	CHECK(terrain.RuntimeRender->GetMaterial(1, VoxelFace::Top));

	// A pit dug in the middle shows its walls, and redraws only the chunks it touched.
	data->SetBox({ 9.0f, 1.0f, 9.0f }, { 15.0f, 3.0f, 15.0f }, 0, false);
	const Image dug = render("VoxelDug.png");
	CHECK(dug.GetAverageColor(width / 2 - 3, height / 2 - 3, 6, 6) != top);

	// The same voxels, smooth, with a ball on top.
	terrain.Style = VoxelStyle::Smooth;
	data->SetSphere({ 6.0f, 3.0f, 12.0f }, 3.0f, 1, true);
	const Image smooth = render("VoxelSmooth.png");
	CHECK(smooth.GetAverageColor(width / 2 - 3, height / 2 - 3, 6, 6) != glm::vec4(0.0f));
	CHECK(RenderDevice::GetValidationErrorCount() == 0);
}

TEST_CASE("Voxels dug in play make debris from an emitter per material, in the material's look or its own model")
{
	using namespace Bellows;
	const Ref<Scene> scene = CreateRef<Scene>("Debris");
	Entity ground = scene->CreateEntity("Ground");
	VoxelTerrainComponent& terrain = ground.AddComponent<VoxelTerrainComponent>();
	terrain.Size = { 32, 16, 32 };
	terrain.DebrisAmount = 2.0f;
	terrain.DebrisSize = 0.3f;
	terrain.DebrisLifetime = 5.0f;
	terrain.Materials[2].DebrisMesh = "Builtin/Sphere";
	const std::vector<std::pair<glm::ivec3, uint8_t>> grass { { { 10, 4, 10 }, 1 }, { { 11, 4, 10 }, 1 }, { { 12, 4, 10 }, 1 } };

	// Outside play, nothing.
	scene->SpawnVoxelDebris(ground, grass);
	CHECK(ground.GetChildren().empty());

	scene->OnRuntimeStart();
	scene->OnUpdateRuntime(Timestep(1.0f / 60.0f));
	scene->SpawnVoxelDebris(ground, grass);
	scene->SpawnVoxelDebris(ground, { { { 20, 4, 20 }, 3 } });
	const auto emitterNamed = [&](const std::string& name) -> ParticleEmitterComponent*
	{
		for (Entity child : ground.GetChildren())
			if (child.GetName() == name)
				return child.TryGetComponent<ParticleEmitterComponent>();
		return nullptr;
	};
	ParticleEmitterComponent* grassDebris = emitterNamed("Debris: Grass");
	ParticleEmitterComponent* stoneDebris = emitterNamed("Debris: Stone");
	REQUIRE(grassDebris);
	REQUIRE(stoneDebris);
	CHECK(ground.GetChildren().front().HasComponent<GeneratedComponent>());
	CHECK(grassDebris->RuntimeParticles.size() == 6);
	CHECK(stoneDebris->RuntimeParticles.size() == 2);
	CHECK(grassDebris->Meshes == std::vector<std::string> { "Builtin/Cube" });
	CHECK(grassDebris->RuntimeMeshMaterial != nullptr);			// The grass's own look
	CHECK(stoneDebris->Meshes == std::vector<std::string> { "Builtin/Sphere" });
	CHECK(stoneDebris->RuntimeMeshMaterial == nullptr);			// Its model's own materials
	CHECK(grassDebris->StartSize == doctest::Approx(0.3f));		// A 1-meter cube scaled to 0.3 m
	CHECK(grassDebris->Lifetime == doctest::Approx(5.0f));
	// Each chunk starts at a dug voxel's middle (the grid's corner is at -16, 0, -16; these voxels are the air
	// just over the floor, as dug voxels would be).
	for (const Particle& particle : grassDebris->RuntimeParticles)
	{
		CHECK(particle.Position.x > -6.0f);
		CHECK(particle.Position.x < -3.0f);
		CHECK(particle.Position.y == doctest::Approx(4.5f).epsilon(0.15));
	}

	// An amount given for one dig overrides the terrain's; 0 makes none; fractions carry over.
	scene->SpawnVoxelDebris(ground, grass, 0.0f);
	CHECK(grassDebris->RuntimeParticles.size() == 6);
	scene->SpawnVoxelDebris(ground, { { { 10, 4, 12 }, 1 } }, 0.5f);
	scene->SpawnVoxelDebris(ground, { { { 10, 4, 13 }, 1 } }, 0.5f);
	CHECK(grassDebris->RuntimeParticles.size() == 7);
	// A big dig sends at most 300 chunks.
	std::vector<std::pair<glm::ivec3, uint8_t>> lots;
	for (int i = 0; i < 400; i++)
		lots.push_back({ { i % 32, 5, i / 32 }, 2 });
	scene->SpawnVoxelDebris(ground, lots, 4.0f);
	ParticleEmitterComponent* dirtDebris = emitterNamed("Debris: Dirt");
	REQUIRE(dirtDebris);
	CHECK(dirtDebris->RuntimeParticles.size() == 300);

	// The chunks fall onto the ground (the floor's top is 4 voxels up) and come to rest there.
	for (int frame = 0; frame < 240; frame++)
		scene->OnUpdateRuntime(Timestep(1.0f / 60.0f));
	int resting = 0;
	for (const Particle& particle : grassDebris->RuntimeParticles)
	{
		CHECK(particle.Position.y > 3.9f);
		CHECK(particle.Position.y < 5.5f);
		resting += particle.Resting ? 1 : 0;
	}
	CHECK(resting > 0);
	scene->OnRuntimeStop();
}

TEST_CASE("A voxel terrain from another project isn't kept when the asset folder changes")
{
	// Two projects with a voxel file at the same path: ground 2 deep in one, 6 deep in the other.
	const std::filesystem::path root = BellowsTests::GetTestOutputDirectory() / "VoxelProjectSwitch";
	std::filesystem::remove_all(root);
	for (const auto& [name, depth] : { std::pair { "First", 2.0f }, std::pair { "Second", 6.0f } })
	{
		std::filesystem::create_directories(root / name / "Voxels");
		AssetManager::SetAssetDirectory(root / name);
		Ref<VoxelData> ground = CreateRef<VoxelData>(glm::ivec3(8, 8, 8));
		ground->SetBox({ 0.0f, 0.0f, 0.0f }, { 8.0f, depth, 8.0f }, 1, false);
		REQUIRE(AssetManager::SaveVoxels(ground, "Voxels/Ground.bvoxel"));
	}

	AssetManager::SetAssetDirectory(root / "First");
	REQUIRE(AssetManager::GetVoxels("Voxels/Ground.bvoxel"));
	CHECK_FALSE(AssetManager::GetVoxels("Voxels/Ground.bvoxel")->Get({ 4, 4, 4 }).IsSolid());
	AssetManager::SetAssetDirectory(root / "Second");
	REQUIRE(AssetManager::GetVoxels("Voxels/Ground.bvoxel"));
	CHECK(AssetManager::GetVoxels("Voxels/Ground.bvoxel")->Get({ 4, 4, 4 }).IsSolid());
	AssetManager::SetAssetDirectory({});
}
