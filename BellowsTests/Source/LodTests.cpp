#include <doctest/doctest.h>

#include "TestUtilities.h"

#include "Bellows/Asset/MeshImporter.h"
#include "Bellows/Core/Application.h"
#include "Bellows/Math/Math.h"
#include "Bellows/Renderer/Image.h"
#include "Bellows/Renderer/MeshLods.h"
#include "Bellows/Renderer/RenderDevice.h"
#include "Bellows/Renderer/Renderer.h"
#include "Bellows/Renderer/SceneRenderer.h"

#include <glm/gtc/matrix_transform.hpp>

#include <cmath>

using namespace Bellows;

TEST_CASE("Levels of detail: each simpler than the last, close to the shape, and none for small or skinned parts")
{
	// A smooth sphere of about 6,000 triangles, as an imported part would be.
	const Ref<Mesh> sphere = MeshFactory::CreateSphere(96, 32);
	std::vector<Vertex> vertices = sphere->GetVertices();
	std::vector<uint32_t> indices = sphere->GetIndices();
	std::vector<Submesh> submeshes = sphere->GetSubmeshes();
	const size_t fullCount = submeshes[0].IndexCount;
	REQUIRE(fullCount / 3 >= 4 * MeshLods::c_MinTriangles);

	// A second, skinned part and a third with few triangles share the buffers.
	Submesh skinned = submeshes[0];
	skinned.Skinned = true;
	Submesh small = submeshes[0];
	small.IndexCount = 3 * 100;
	submeshes.push_back(skinned);
	submeshes.push_back(small);

	MeshLods::Generate(vertices, indices, submeshes);
	const std::vector<SubmeshLod>& lods = submeshes[0].Lods;
	REQUIRE(lods.size() >= 2);
	CHECK(lods.size() <= MeshLods::c_MaxLevels);
	CHECK(submeshes[1].Lods.empty());
	CHECK(submeshes[2].Lods.empty());
	size_t previous = fullCount;
	float previousError = 0.0f;
	for (const SubmeshLod& lod : lods)
	{
		INFO("level with ", lod.IndexCount / 3, " triangles, error ", lod.Error);
		CHECK(lod.IndexCount % 3 == 0);
		CHECK(lod.IndexCount < previous);
		CHECK(lod.Error >= previousError);
		// The sphere has radius 0.5: a level strays at most a few hundredths of a unit.
		CHECK(lod.Error < 0.05f);
		REQUIRE(static_cast<size_t>(lod.BaseIndex) + lod.IndexCount <= indices.size());
		for (uint32_t i = 0; i < lod.IndexCount; i++)
			REQUIRE(indices[lod.BaseIndex + i] < submeshes[0].VertexCount);
		previous = lod.IndexCount;
		previousError = lod.Error;
	}
	// The full detail's own range is untouched.
	CHECK(std::equal(indices.begin(), indices.begin() + static_cast<std::ptrdiff_t>(fullCount), sphere->GetIndices().begin()));

	// Up close the full detail; further away simpler levels, as each strays less than a pixel.
	const float pixelsPerMeter = 540.0f;
	CHECK(MeshLods::Select(submeshes[0], 1.0f, 0.5f, pixelsPerMeter) == 0);
	uint32_t last = 0;
	for (float distance : { 2.0f, 8.0f, 30.0f, 120.0f, 500.0f })
	{
		const uint32_t level = MeshLods::Select(submeshes[0], 1.0f, distance, pixelsPerMeter);
		CHECK(level >= last);
		if (level > 0)
			CHECK(lods[level - 1].Error * pixelsPerMeter / distance <= MeshLods::c_MaxPixelError);
		last = level;
	}
	CHECK(last == lods.size());
	// A part scaled up ten times shows its error ten times larger, so it keeps more detail.
	CHECK(MeshLods::Select(submeshes[0], 10.0f, 30.0f, pixelsPerMeter) <= MeshLods::Select(submeshes[0], 1.0f, 30.0f, pixelsPerMeter));
}

TEST_CASE("[gpu] An imported model draws fewer triangles far away and looks the same")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();

	const Ref<Mesh> bottle = MeshImporter::ImportGLTF(BellowsTests::GetSourceDirectory() / "Projects" / "FeatureTest" / "Assets" / "Models" / "WaterBottle.glb");
	REQUIRE(bottle);
	REQUIRE_FALSE(bottle->GetSubmeshes()[0].Lods.empty());
	// The same model without its levels of detail, drawn in full wherever it is.
	std::vector<Submesh> fullSubmeshes = bottle->GetSubmeshes();
	for (Submesh& submesh : fullSubmeshes)
		submesh.Lods.clear();
	const Ref<Mesh> full = CreateRef<Mesh>("Full", bottle->GetVertices(), bottle->GetIndices(), fullSubmeshes, bottle->GetMaterials());

	// The bottle (about 0.26 m tall) 'distance' meters in front of a camera with a 50 degree view.
	auto render = [&](const Ref<Mesh>& mesh, float distance, uint32_t size, uint64_t& triangles) -> Image
	{
		SceneRenderer renderer;
		renderer.SetViewportSize(size, size);
		RenderCamera camera;
		camera.Position = glm::vec3(0.0f, 0.0f, distance);
		camera.View = glm::lookAt(camera.Position, glm::vec3(0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
		camera.NearClip = 0.05f;
		camera.FarClip = 100.0f;
		camera.Projection = Math::PerspectiveProjection(glm::radians(50.0f), 1.0f, camera.NearClip, camera.FarClip);
		renderer.BeginScene(camera);
		renderer.SubmitDirectionalLight({ glm::normalize(glm::vec3(-0.4f, -0.6f, -0.7f)), glm::vec3(1.0f), 3.0f, false });
		if (mesh)
			renderer.SubmitMesh(mesh, glm::mat4(1.0f), 1);
		renderer.EndScene();
		triangles = renderer.GetStatistics().Triangles;
		return Renderer::ReadbackTexture(renderer.GetFinalImage());
	};

	// Filling a large view, it's drawn in full.
	uint64_t closeLod = 0, closeFull = 0;
	render(bottle, 0.35f, 1024, closeLod);
	render(full, 0.35f, 1024, closeFull);
	CHECK(closeLod == closeFull);

	// A few meters off, a simpler level: far fewer triangles, and a picture that differs by at most an
	// edge pixel here and there.
	for (float distance : { 3.0f, 8.0f })
	{
		uint64_t lodTriangles = 0, fullTriangles = 0;
		const Image lodImage = render(bottle, distance, 256, lodTriangles);
		const Image fullImage = render(full, distance, 256, fullTriangles);
		REQUIRE(lodImage.IsValid());
		uint64_t none = 0;
		const Image emptyImage = render(nullptr, distance, 256, none);
		REQUIRE(fullImage.IsValid());
		REQUIRE(emptyImage.IsValid());
		int bottlePixels = 0, changed = 0;
		for (int y = 0; y < 256; y++)
		{
			for (int x = 0; x < 256; x++)
			{
				const glm::vec3 a = glm::vec3(lodImage.GetAverageColor(x, y, 1, 1));
				const glm::vec3 b = glm::vec3(fullImage.GetAverageColor(x, y, 1, 1));
				const glm::vec3 behind = glm::vec3(emptyImage.GetAverageColor(x, y, 1, 1));
				if (std::max({ std::abs(b.r - behind.r), std::abs(b.g - behind.g), std::abs(b.b - behind.b) }) > 0.02f)
					bottlePixels++;
				if (std::max({ std::abs(a.r - b.r), std::abs(a.g - b.g), std::abs(a.b - b.b) }) > 0.1f)
					changed++;
			}
		}
		INFO("at ", distance, " m: ", lodTriangles, " triangles drawn instead of ", fullTriangles, "; ", changed, " of ", bottlePixels,
			" bottle pixels changed");
		CHECK(bottlePixels > 20);
		CHECK(lodTriangles * 2 <= fullTriangles);
		CHECK(changed <= std::max(2, bottlePixels / 20));
		if (distance == 3.0f)
		{
			lodImage.SavePNG(BellowsTests::GetTestOutputDirectory() / "LodBottle3m.png");
			fullImage.SavePNG(BellowsTests::GetTestOutputDirectory() / "FullBottle3m.png");
		}
	}
	CHECK(RenderDevice::GetValidationErrorCount() == 0);
}
