#include <doctest/doctest.h>

#include "TestUtilities.h"

#include "Bellows/Core/Application.h"
#include "Bellows/Math/Math.h"
#include "Bellows/Renderer/Image.h"
#include "Bellows/Renderer/OcclusionBuffer.h"
#include "Bellows/Renderer/RenderDevice.h"
#include "Bellows/Renderer/Renderer.h"
#include "Bellows/Renderer/SceneRenderer.h"
#include "Bellows/Renderer/TerrainRenderData.h"
#include "Bellows/Scene/Components.h"
#include "Bellows/Scene/Entity.h"
#include "Bellows/Scene/Scene.h"
#include "Bellows/Scene/TerrainData.h"

#include <glm/gtc/matrix_transform.hpp>

#include <cmath>
#include <optional>
#include <random>
#include <vector>

using namespace Bellows;

namespace {

	// A camera at 'eye' looking at 'target', 60 degrees high, 16:9.
	glm::mat4 ViewProjection(const glm::vec3& eye, const glm::vec3& target)
	{
		const glm::mat4 view = glm::lookAt(eye, target, glm::vec3(0.0f, 1.0f, 0.0f));
		return Math::PerspectiveProjection(glm::radians(60.0f), 16.0f / 9.0f, 0.1f, 500.0f) * view;
	}

	// A rectangle in the plane through 'center' spanned by 'right' and 'up' (half sizes), facing right x up.
	struct Quad
	{
		std::vector<Vertex> Vertices;
		std::vector<uint32_t> Indices { 0, 1, 2, 0, 2, 3 };

		Quad(const glm::vec3& center, const glm::vec3& right, const glm::vec3& up)
		{
			for (const glm::vec2 corner : { glm::vec2(-1, -1), glm::vec2(1, -1), glm::vec2(1, 1), glm::vec2(-1, 1) })
			{
				Vertex vertex;
				vertex.Position = center + right * corner.x + up * corner.y;
				Vertices.push_back(vertex);
			}
		}
	};

	AABB Box(const glm::vec3& center, float halfSize)
	{
		return AABB(center - glm::vec3(halfSize), center + glm::vec3(halfSize));
	}

}

TEST_CASE("Occlusion: a box behind a wall is hidden; beside, in front, behind the camera or seen past its back it isn't")
{
	OcclusionBuffer buffer;
	const glm::vec3 eye(0.0f, 0.0f, 0.0f);
	const glm::mat4 viewProjection = ViewProjection(eye, glm::vec3(0.0f, 0.0f, -1.0f));
	// A 10 by 10 m wall 10 m ahead, its front toward the camera.
	const Quad wall(glm::vec3(0.0f, 0.0f, -10.0f), glm::vec3(5.0f, 0.0f, 0.0f), glm::vec3(0.0f, 5.0f, 0.0f));

	buffer.Begin(1280, 720, viewProjection);
	buffer.AddOccluder(wall.Vertices, wall.Indices, 0, glm::mat4(1.0f), false, false);
	buffer.Finish();
	REQUIRE(buffer.GetTriangleCount() == 2);

	CHECK(buffer.IsOccluded(Box(glm::vec3(0.0f, 0.0f, -15.0f), 1.0f)));
	CHECK(buffer.IsOccluded(Box(glm::vec3(2.0f, -2.0f, -40.0f), 3.0f)));
	// Peeking out past the wall's edge, in front of it, larger than it, or across the near plane.
	CHECK_FALSE(buffer.IsOccluded(Box(glm::vec3(7.0f, 0.0f, -15.0f), 1.0f)));
	CHECK_FALSE(buffer.IsOccluded(Box(glm::vec3(0.0f, 0.0f, -5.0f), 1.0f)));
	CHECK_FALSE(buffer.IsOccluded(Box(glm::vec3(0.0f, 0.0f, -30.0f), 20.0f)));
	CHECK_FALSE(buffer.IsOccluded(Box(glm::vec3(0.0f, 0.0f, 0.0f), 1.0f)));
	// Touching the wall from behind: not clearly behind it.
	CHECK_FALSE(buffer.IsOccluded(AABB(glm::vec3(-1.0f, -1.0f, -11.0f), glm::vec3(1.0f, 1.0f, -10.0f))));

	// Seen from behind, a one-sided wall isn't drawn by the GPU, so it hides nothing; a two-sided one does.
	const glm::mat4 fromBehind = ViewProjection(glm::vec3(0.0f, 0.0f, -20.0f), glm::vec3(0.0f, 0.0f, 0.0f));
	buffer.Begin(1280, 720, fromBehind);
	buffer.AddOccluder(wall.Vertices, wall.Indices, 0, glm::mat4(1.0f), false, false);
	buffer.Finish();
	CHECK(buffer.GetTriangleCount() == 0);
	CHECK_FALSE(buffer.IsOccluded(Box(glm::vec3(0.0f, 0.0f, 5.0f), 1.0f)));
	buffer.Begin(1280, 720, fromBehind);
	buffer.AddOccluder(wall.Vertices, wall.Indices, 0, glm::mat4(1.0f), false, true);
	buffer.Finish();
	CHECK(buffer.IsOccluded(Box(glm::vec3(0.0f, 0.0f, 5.0f), 1.0f)));

	// A mirrored draw winds the other way: its front is what was the back.
	buffer.Begin(1280, 720, fromBehind);
	buffer.AddOccluder(wall.Vertices, wall.Indices, 0, glm::mat4(1.0f), true, false);
	buffer.Finish();
	CHECK(buffer.IsOccluded(Box(glm::vec3(0.0f, 0.0f, 5.0f), 1.0f)));
}

TEST_CASE("Occlusion: a texel counts only when every pixel center in it is covered, by one triangle or several")
{
	OcclusionBuffer buffer;
	// A 16 by 16 pixel view is 2 by 2 texels. A triangle over its lower left half covers the lower left
	// texel's centers; the two texels its long edge crosses keep some uncovered, so they hide nothing.
	const glm::mat4 identity(1.0f);
	std::vector<Vertex> vertices(4);
	vertices[0].Position = glm::vec3(-1.0f, -1.0f, 0.5f);
	vertices[1].Position = glm::vec3(1.0f, -1.0f, 0.5f);
	vertices[2].Position = glm::vec3(1.0f, 1.0f, 0.5f);
	vertices[3].Position = glm::vec3(-1.0f, 1.0f, 0.5f);
	const std::vector<uint32_t> half { 0, 1, 3 };
	buffer.Begin(16, 16, identity);
	buffer.AddOccluder(vertices, half, 0, identity, false, false);
	buffer.Finish();
	REQUIRE(buffer.GetWidth() == 2);
	CHECK(buffer.GetDepth(0, 0) == doctest::Approx(0.5f));
	CHECK(buffer.GetDepth(1, 0) == OcclusionBuffer::c_Empty);
	CHECK(buffer.GetDepth(0, 1) == OcclusionBuffer::c_Empty);
	CHECK(buffer.GetDepth(1, 1) == OcclusionBuffer::c_Empty);

	// Both halves together leave no center uncovered, along their shared edge too.
	const std::vector<uint32_t> both { 0, 1, 3, 1, 2, 3 };
	buffer.Begin(16, 16, identity);
	buffer.AddOccluder(vertices, both, 0, identity, false, false);
	buffer.Finish();
	for (uint32_t y = 0; y < 2; y++)
	{
		for (uint32_t x = 0; x < 2; x++)
			CHECK(buffer.GetDepth(x, y) == doctest::Approx(0.5f));
	}

	// A view that isn't a whole number of texels: the last texels have fewer pixels, all covered.
	buffer.Begin(13, 11, identity);
	buffer.AddOccluder(vertices, both, 0, identity, false, false);
	buffer.Finish();
	CHECK(buffer.GetDepth(1, 1) == doctest::Approx(0.5f));

	// Ground 2 m below a camera looking a little down: its near triangles reach behind the camera.
	const glm::vec3 eye(0.0f, 2.0f, 0.0f);
	const glm::mat4 viewProjection = ViewProjection(eye, glm::vec3(0.0f, 0.0f, -30.0f));
	const Quad ground(glm::vec3(0.0f), glm::vec3(200.0f, 0.0f, 0.0f), glm::vec3(0.0f, 0.0f, -200.0f));
	buffer.Begin(1280, 720, viewProjection);
	buffer.AddOccluder(ground.Vertices, ground.Indices, 0, identity, false, false);
	buffer.Finish();
	REQUIRE(buffer.GetTriangleCount() > 0);
	CHECK(buffer.IsOccluded(AABB(glm::vec3(-1.0f, -3.0f, -21.0f), glm::vec3(1.0f, -1.0f, -19.0f))));
	CHECK_FALSE(buffer.IsOccluded(AABB(glm::vec3(-1.0f, 0.0f, -21.0f), glm::vec3(1.0f, 2.0f, -19.0f))));
	CHECK_FALSE(buffer.IsOccluded(AABB(glm::vec3(-1.0f, -0.5f, -21.0f), glm::vec3(1.0f, 0.1f, -19.0f))));
}

namespace {

	// The distance along the ray to a triangle it hits, as the GPU would see the triangle (front faces).
	std::optional<float> RayHit(const glm::vec3& origin, const glm::vec3& direction, const glm::vec3& a, const glm::vec3& b, const glm::vec3& c,
		bool doubleSided, bool mirrored)
	{
		const glm::vec3 edge1 = b - a;
		const glm::vec3 edge2 = c - a;
		const glm::vec3 p = glm::cross(direction, edge2);
		const float determinant = glm::dot(edge1, p);
		// Counter-clockwise seen from the ray's start (a positive determinant): the ray meets its front,
		// or its back when the draw is mirrored.
		if (std::abs(determinant) < 1e-9f || (!doubleSided && (determinant < 0.0f) != mirrored))
			return std::nullopt;
		const float inverse = 1.0f / determinant;
		const glm::vec3 s = origin - a;
		const float u = glm::dot(s, p) * inverse;
		const glm::vec3 q = glm::cross(s, edge1);
		const float v = glm::dot(direction, q) * inverse;
		if (u < 0.0f || v < 0.0f || u + v > 1.0f)
			return std::nullopt;
		const float t = glm::dot(edge2, q) * inverse;
		return t > 0.0f ? std::optional<float>(t) : std::nullopt;
	}

}

TEST_CASE("Occlusion: every box called hidden is hidden at every point, for many random scenes")
{
	std::mt19937 random(20261209);
	std::uniform_real_distribution<float> unit(0.0f, 1.0f);
	const auto range = [&](float low, float high) { return low + (high - low) * unit(random); };

	int hiddenBoxes = 0;
	for (int scene = 0; scene < 40; scene++)
	{
		const glm::vec3 eye(range(-5.0f, 5.0f), range(0.5f, 6.0f), range(-5.0f, 5.0f));
		const glm::vec3 target(range(-10.0f, 10.0f), range(0.0f, 3.0f), -30.0f);
		const glm::mat4 viewProjection = ViewProjection(eye, target);

		// Walls and slabs in front of the camera, some two-sided, some mirrored, some turned away.
		std::vector<Vertex> vertices;
		std::vector<uint32_t> indices;
		std::vector<bool> twoSided;
		std::vector<bool> mirroredDraws;
		OcclusionBuffer buffer;
		buffer.Begin(640, 360, viewProjection);
		for (int occluder = 0; occluder < 12; occluder++)
		{
			const glm::vec3 center(range(-15.0f, 15.0f), range(-1.0f, 5.0f), range(-25.0f, -5.0f));
			const glm::vec3 right = glm::normalize(glm::vec3(range(-1.0f, 1.0f), range(-0.3f, 0.3f), range(-1.0f, 1.0f))) * range(1.0f, 6.0f);
			const glm::vec3 up = glm::normalize(glm::cross(right, glm::vec3(range(-1.0f, 1.0f), range(-1.0f, 1.0f), range(-1.0f, 1.0f)))) * range(1.0f, 6.0f);
			// Built around the origin, then placed by its draw's transform: turned, and for some mirrored.
			const Quad quad(glm::vec3(0.0f), right, up);
			const bool doubleSided = unit(random) < 0.3f;
			const bool mirrored = unit(random) < 0.25f;
			glm::mat4 transform = glm::rotate(glm::translate(glm::mat4(1.0f), center), range(0.0f, 6.28f), glm::vec3(0.0f, 1.0f, 0.0f));
			if (mirrored)
				transform = glm::scale(transform, glm::vec3(-1.0f, 1.0f, 1.0f));
			const uint32_t first = static_cast<uint32_t>(vertices.size());
			for (Vertex vertex : quad.Vertices)
			{
				vertex.Position = glm::vec3(transform * glm::vec4(vertex.Position, 1.0f));
				vertices.push_back(vertex);
			}
			for (uint32_t index : quad.Indices)
				indices.push_back(first + index);
			twoSided.push_back(doubleSided);
			mirroredDraws.push_back(mirrored);
			buffer.AddOccluder(quad.Vertices, quad.Indices, 0, transform, mirrored, doubleSided);
		}
		buffer.Finish();

		for (int box = 0; box < 60; box++)
		{
			const AABB bounds = Box(glm::vec3(range(-20.0f, 20.0f), range(-2.0f, 6.0f), range(-40.0f, -8.0f)), range(0.1f, 2.0f));
			if (!buffer.IsOccluded(bounds))
				continue;
			hiddenBoxes++;
			// Corners and random points of the box: each one's ray from the camera meets
			// some occluder's front before it.
			std::vector<glm::vec3> points;
			for (int corner = 0; corner < 8; corner++)
				points.emplace_back((corner & 1) ? bounds.Max.x : bounds.Min.x, (corner & 2) ? bounds.Max.y : bounds.Min.y, (corner & 4) ? bounds.Max.z : bounds.Min.z);
			for (int i = 0; i < 200; i++)
				points.push_back(glm::mix(bounds.Min, bounds.Max, glm::vec3(unit(random), unit(random), unit(random))));
			for (const glm::vec3& point : points)
			{
				// Off the view, nothing is seen anyway.
				const glm::vec4 clip = viewProjection * glm::vec4(point, 1.0f);
				if (std::abs(clip.x) > clip.w || std::abs(clip.y) > clip.w || clip.z < 0.0f || clip.z > clip.w)
					continue;
				const glm::vec3 direction = point - eye;
				bool blocked = false;
				for (size_t i = 0; i < indices.size() && !blocked; i += 3)
				{
					const std::optional<float> hit = RayHit(eye, direction, vertices[indices[i]].Position, vertices[indices[i + 1]].Position,
						vertices[indices[i + 2]].Position, twoSided[i / 6], mirroredDraws[i / 6]);
					blocked = hit && *hit < 1.0f;
				}
				CAPTURE(scene);
				CAPTURE(box);
				REQUIRE(blocked);
			}
		}
	}
	// The scenes do hide boxes, so the check above checked something.
	CHECK(hiddenBoxes > 50);
}

namespace {

	struct TownImage
	{
		Image Picture;
		SceneRendererStatistics Statistics;
	};

	// A town block seen from the street: a row of buildings in front, tall ones and low ones the houses
	// behind show over, with narrow gaps between, and 400 houses behind them; 'offset' moves all of it
	// (and the camera) far from the origin.
	TownImage RenderTown(bool occlusionCulling, const glm::vec3& offset)
	{
		SceneRenderer renderer;
		renderer.SetViewportSize(320, 180);
		SceneRendererSettings& settings = renderer.GetSettings();
		settings.OcclusionCulling = occlusionCulling;
		settings.BloomEnabled = false;
		settings.SSAOEnabled = false;
		settings.Vignette = 0.0f;

		RenderCamera camera;
		camera.Position = offset + glm::vec3(0.0f, 3.0f, 14.0f);
		camera.View = glm::lookAt(camera.Position, offset + glm::vec3(0.0f, 3.0f, 0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
		camera.NearClip = 0.1f;
		camera.FarClip = 500.0f;
		camera.Projection = Math::PerspectiveProjection(glm::radians(60.0f), 16.0f / 9.0f, camera.NearClip, camera.FarClip);
		renderer.BeginScene(camera);
		renderer.SubmitDirectionalLight({ glm::normalize(glm::vec3(-0.4f, -0.8f, -0.5f)), glm::vec3(1.0f), 3.0f, true });

		const Ref<Mesh> cube = Renderer::GetPrimitiveMesh(PrimitiveMesh::Cube);
		uint32_t id = 1;
		renderer.SubmitMesh(cube, glm::translate(glm::mat4(1.0f), offset + glm::vec3(0.0f, -0.5f, -50.0f)) * glm::scale(glm::mat4(1.0f), glm::vec3(200.0f, 1.0f, 200.0f)), id++);
		for (int i = -4; i <= 4; i++)
		{
			const float height = (i % 2 == 0) ? 20.0f : 3.5f;
			const glm::vec3 position = offset + glm::vec3(i * 6.0f, height * 0.5f, 0.0f);
			renderer.SubmitMesh(cube, glm::translate(glm::mat4(1.0f), position) * glm::scale(glm::mat4(1.0f), glm::vec3(5.8f, height, 4.0f)), id++);
		}
		for (int row = 0; row < 20; row++)
		{
			for (int column = 0; column < 20; column++)
			{
				const float height = 3.0f + static_cast<float>((row * 7 + column * 3) % 5);
				const glm::vec3 position = offset + glm::vec3(-19.0f + column * 2.0f, height * 0.5f, -8.0f - row * 3.0f);
				renderer.SubmitMesh(cube, glm::translate(glm::mat4(1.0f), position) * glm::scale(glm::mat4(1.0f), glm::vec3(1.5f, height, 1.5f)), id++);
			}
		}
		renderer.EndScene();
		return { Renderer::ReadbackTexture(renderer.GetFinalImage()), renderer.GetStatistics() };
	}

}

TEST_CASE("[gpu] Occlusion culling leaves out the houses behind a row of buildings, and the picture stays the same")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();

	for (const glm::vec3 offset : { glm::vec3(0.0f), glm::vec3(10000.0f, 0.0f, -10000.0f) })
	{
		CAPTURE(offset.x);
		const TownImage culled = RenderTown(true, offset);
		const TownImage full = RenderTown(false, offset);
		REQUIRE(culled.Picture.IsValid());
		CHECK(culled.Picture.Pixels == full.Picture.Pixels);
		CHECK(full.Statistics.OccludedDraws == 0);
		CHECK(culled.Statistics.OccluderTriangles > 0);
		// Most of the 400 houses are behind the buildings; those over the low ones and in the gaps show.
		CHECK(culled.Statistics.OccludedDraws > 250);
		CHECK(culled.Statistics.OccludedDraws < 400);
		CHECK(culled.Statistics.Triangles < full.Statistics.Triangles);
		if (offset.x == 0.0f)
		{
			culled.Picture.SavePNG(BellowsTests::GetTestOutputDirectory() / "OcclusionTown.png");
			MESSAGE("Hidden draws: " << culled.Statistics.OccludedDraws << ", occluder triangles: " << culled.Statistics.OccluderTriangles);
		}
	}
	CHECK(RenderDevice::GetValidationErrorCount() == 0);
}

TEST_CASE("[gpu] A terrain's ridge hides the houses behind it, and the picture stays the same")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();
	constexpr uint32_t width = 320, height = 180;

	Ref<Scene> scene = CreateRef<Scene>("Ridge");
	SceneRendererSettings& settings = scene->GetSettings().Rendering;
	settings.BloomEnabled = false;
	settings.SSAOEnabled = false;
	settings.Vignette = 0.0f;
	Entity sun = scene->CreateEntity("Sun");
	sun.AddComponent<DirectionalLightComponent>().Intensity = 3.0f;
	sun.GetTransform().SetRotationEuler(glm::radians(glm::vec3(-35.0f, 120.0f, 0.0f)));
	Entity ground = scene->CreateEntity("Ground");
	ground.AddComponent<TerrainComponent>().Size = 64.0f;
	// A ridge across the terrain, 5.5 m in front of the origin, a little lower toward its right end.
	TerrainData* data = scene->GetTerrainData(ground);
	REQUIRE(data);
	for (float x = 0.0f; x <= 256.0f; x += 4.0f)
		data->ApplyBrush(TerrainBrush::Raise, { x, 150.0f }, 12.0f, x < 200.0f ? 2.0f : 1.0f);
	REQUIRE(data->SampleHeight(128.0f, 150.0f) > 3.0f);

	// 120 houses behind it, standing on the ground.
	for (int row = 0; row < 12; row++)
	{
		for (int column = 0; column < 10; column++)
		{
			Entity house = scene->CreateEntity("House");
			house.AddComponent<MeshRendererComponent>().MeshPath = "Builtin/Cube";
			const glm::vec3 position(-10.0f + column * 2.2f, 0.5f, -2.0f - row * 2.0f);
			house.GetTransform().Translation = glm::vec3(position.x, data->SampleHeight((position.x + 32.0f) * 4.0f, (position.z + 32.0f) * 4.0f) + 0.5f, position.z);
		}
	}

	RenderCamera camera;
	camera.Position = glm::vec3(0.0f, 2.5f, 30.0f);
	camera.View = glm::lookAt(camera.Position, glm::vec3(0.0f, 2.0f, 0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
	camera.NearClip = 0.1f;
	camera.FarClip = 300.0f;
	camera.Projection = Math::PerspectiveProjection(glm::radians(55.0f), static_cast<float>(width) / height, camera.NearClip, camera.FarClip);

	const auto render = [&](bool occlusionCulling, SceneRendererStatistics& statistics)
	{
		settings.OcclusionCulling = occlusionCulling;
		SceneRenderer renderer;
		renderer.SetViewportSize(width, height);
		for (int frame = 0; frame < 2; frame++)
			scene->OnRender(renderer, camera);
		statistics = renderer.GetStatistics();
		return Renderer::ReadbackTexture(renderer.GetFinalImage());
	};
	SceneRendererStatistics culledStatistics, fullStatistics;
	const Image culled = render(true, culledStatistics);
	const Image full = render(false, fullStatistics);
	REQUIRE(culled.IsValid());
	culled.SavePNG(BellowsTests::GetTestOutputDirectory() / "OcclusionRidge.png");
	CHECK(culled.Pixels == full.Pixels);
	// Most of the houses, and the ground beyond the ridge.
	MESSAGE("Hidden behind the ridge: " << culledStatistics.OccludedDraws << " draws (120 houses and 16 pieces of ground in all)");
	CHECK(culledStatistics.OccludedDraws > 100);
	CHECK(fullStatistics.OccludedDraws == 0);
	CHECK(RenderDevice::GetValidationErrorCount() == 0);
}

TEST_CASE("[gpu] Occlusion: a terrain's low surfaces hide only what its ground hides, from cameras above it")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());

	// Rolling hills and a cliff.
	TerrainData data(128);
	data.ApplyBrush(TerrainBrush::Raise, { 40.0f, 60.0f }, 30.0f, 3.0f);
	data.ApplyBrush(TerrainBrush::Raise, { 90.0f, 40.0f }, 20.0f, 6.0f);
	data.ApplyBrush(TerrainBrush::Raise, { 70.0f, 100.0f }, 6.0f, 8.0f);
	TerrainComponent component;
	component.Size = 64.0f;
	TerrainRenderData terrain;
	terrain.Update(data, component);

	std::mt19937 random(9122026);
	std::uniform_real_distribution<float> unit(0.0f, 1.0f);
	const auto range = [&](float low, float high) { return low + (high - low) * unit(random); };
	const auto groundAt = [&](float x, float z) { return data.SampleHeight((x + 32.0f) * 2.0f, (z + 32.0f) * 2.0f); };

	int hiddenBoxes = 0;
	int camerasUsed = 0;
	for (int view = 0; view < 30; view++)
	{
		const glm::vec2 spot(range(-28.0f, 28.0f), range(-28.0f, 28.0f));
		const glm::vec3 eye(spot.x, groundAt(spot.x, spot.y) + range(0.3f, 4.0f), spot.y);
		const glm::vec3 target(range(-30.0f, 30.0f), range(-2.0f, 4.0f), range(-30.0f, 30.0f));
		if (glm::length(target - eye) < 5.0f)
			continue;
		const glm::mat4 viewProjection = ViewProjection(eye, target);
		if (!terrain.CanHideWithLowSurfaces(eye, 0.1f))
			continue;
		camerasUsed++;

		OcclusionBuffer buffer;
		buffer.Begin(640, 360, viewProjection);
		for (const TerrainRenderData::Chunk& chunk : terrain.GetChunks())
			buffer.AddOccluder(chunk.LowVertices, chunk.LowIndices, 0, glm::mat4(1.0f), false, false);
		buffer.Finish();

		for (int box = 0; box < 80; box++)
		{
			const glm::vec2 at(range(-31.0f, 31.0f), range(-31.0f, 31.0f));
			const AABB bounds = Box(glm::vec3(at.x, groundAt(at.x, at.y) + range(-0.5f, 2.0f), at.y), range(0.2f, 1.0f));
			if (!buffer.IsOccluded(bounds))
				continue;
			hiddenBoxes++;
			for (int i = 0; i < 60; i++)
			{
				const glm::vec3 point = glm::mix(bounds.Min, bounds.Max, glm::vec3(unit(random), unit(random), unit(random)));
				const glm::vec4 clip = viewProjection * glm::vec4(point, 1.0f);
				if (std::abs(clip.x) > clip.w || std::abs(clip.y) > clip.w || clip.z < 0.0f || clip.z > clip.w)
					continue;
				// The real ground, as drawn, stands between.
				bool blocked = false;
				for (const TerrainRenderData::Chunk& chunk : terrain.GetChunks())
				{
					const std::vector<Vertex>& vertices = chunk.ChunkMesh->GetVertices();
					const std::vector<uint32_t>& indices = chunk.ChunkMesh->GetIndices();
					for (size_t t = 0; t < indices.size() && !blocked; t += 3)
					{
						const std::optional<float> hit = RayHit(eye, point - eye, vertices[indices[t]].Position, vertices[indices[t + 1]].Position,
							vertices[indices[t + 2]].Position, false, false);
						blocked = hit && *hit < 1.0f;
					}
					if (blocked)
						break;
				}
				CAPTURE(view);
				CAPTURE(box);
				REQUIRE(blocked);
			}
		}
	}
	CHECK(camerasUsed > 10);
	CHECK(hiddenBoxes > 30);
	MESSAGE("Cameras: " << camerasUsed << ", boxes hidden by the low surfaces: " << hiddenBoxes);

	// With a hole anywhere, a sight line could dive under the ground: the low surfaces aren't used.
	data.SetHoles({ 10.0f, 10.0f }, 2.0f, true);
	terrain.Update(data, component);
	CHECK_FALSE(terrain.CanHideWithLowSurfaces(glm::vec3(0.0f, 20.0f, 0.0f), 0.1f));
}

TEST_CASE("The near plane's reach is its corners' distance, past the near distance")
{
	// RA's numbers (board seq 3755): at 60 degrees up and down, 16:9, the corners are 1.5449 times the near
	// distance away; straight down they're 1.1547 times.
	const glm::mat4 projection = Math::PerspectiveProjection(glm::radians(60.0f), 16.0f / 9.0f, 0.1f, 100.0f);
	CHECK(TerrainRenderData::NearPlaneReach(0.1f, projection) == doctest::Approx(0.15449f).epsilon(1e-3));
	const float tanHalf = std::tan(glm::radians(30.0f));
	CHECK(0.1f * std::sqrt(1.0f + tanHalf * tanHalf) == doctest::Approx(0.11547f).epsilon(1e-3));
	CHECK(TerrainRenderData::NearPlaneReach(0.1f, projection) > 0.1f * std::sqrt(1.0f + tanHalf * tanHalf));
}

TEST_CASE("[gpu] A terrain's low surfaces are left out where the near plane reaches past the cells next to the eye")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());

	// A 4 m terrain of 256 cells (1.6 cm each; a low cell is 6.25 cm): flat, with a ridge 6 cm high 13 to 15 cm
	// along +X from the middle, past the low cells next to the eye's (which reach 12.5 cm that way).
	TerrainData data(256);
	TerrainComponent component;
	component.Size = 4.0f;
	const float cellSize = component.Size / 256.0f;
	TerrainRenderData flat;
	flat.Update(data, component);
	for (uint32_t z = 0; z < data.GetSampleCount(); z++)
	{
		for (uint32_t x = 0; x < data.GetSampleCount(); x++)
		{
			const glm::vec2 offset = glm::vec2(static_cast<float>(x), static_cast<float>(z)) * cellSize - glm::vec2(2.0f);
			if (offset.x > 0.13f && offset.x < 0.15f && std::abs(offset.y) < 0.02f)
				data.SetHeight(x, z, 0.06f);
		}
	}
	TerrainRenderData ridge;
	ridge.Update(data, component);

	// The eye 20 cm up in the middle, near plane 0.1 m at 60 degrees and 16:9: its corners reach 15.4 cm.
	const glm::mat4 projection = Math::PerspectiveProjection(glm::radians(60.0f), 16.0f / 9.0f, 0.1f, 100.0f);
	const float reach = TerrainRenderData::NearPlaneReach(0.1f, projection);
	const glm::vec3 eye(0.0f, 0.2f, 0.0f);
	CHECK(flat.CanHideWithLowSurfaces(eye, reach));
	// The ridge is within the plane's reach and less than its reach below the eye: the full ground draws.
	CHECK_FALSE(ridge.CanHideWithLowSurfaces(eye, reach));
	// Higher up, the ridge is far enough below.
	CHECK(ridge.CanHideWithLowSurfaces(glm::vec3(0.0f, 0.3f, 0.0f), reach));
}

TEST_CASE("Occlusion culling needs a GPU that snaps triangles to 1/64 pixel or finer")
{
	CHECK_FALSE(OcclusionBuffer::SupportsSubpixelBits(4));
	CHECK_FALSE(OcclusionBuffer::SupportsSubpixelBits(5));
	CHECK(OcclusionBuffer::SupportsSubpixelBits(6));
	CHECK(OcclusionBuffer::SupportsSubpixelBits(8));
}
