#include <doctest/doctest.h>

#include "TestUtilities.h"

#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Asset/RuntimeMeshes.h"
#include "Bellows/Core/Application.h"
#include "Bellows/Physics/PhysicsWorld.h"
#include "Bellows/Renderer/Image.h"
#include "Bellows/Renderer/Material.h"
#include "Bellows/Renderer/RenderDevice.h"
#include "Bellows/Renderer/Renderer.h"
#include "Bellows/Renderer/SceneRenderer.h"
#include "Bellows/Scene/Components.h"
#include "Bellows/Scene/Entity.h"
#include "Bellows/Scene/Scene.h"
#include "Bellows/Scripting/ScriptEngine.h"

#include <glm/gtc/matrix_transform.hpp>

#include <cmath>
#include <filesystem>
#include <string>
#include <vector>

using namespace Bellows;

namespace {

	// Each test starts with no script meshes, and leaves none behind.
	struct CleanRuntimeMeshes
	{
		CleanRuntimeMeshes() { RuntimeMeshes::Clear(); }
		~CleanRuntimeMeshes() { RuntimeMeshes::Clear(); }
	};

	// A flat square 'size' meters across at height 'y', facing up: four points, two triangles.
	std::vector<glm::vec3> SquarePoints(float size, float y)
	{
		const float half = size * 0.5f;
		return { { -half, y, half }, { half, y, half }, { half, y, -half }, { -half, y, -half } };
	}

	const std::vector<uint32_t> c_SquareTriangles = { 0, 1, 2, 0, 2, 3 };

}

TEST_CASE("A script mesh is built from points and triangles, and found by its name or its path")
{
	CleanRuntimeMeshes clean;
	std::string error;
	Ref<RuntimeMesh> mesh = RuntimeMeshes::Create("Floor", error);
	REQUIRE(mesh);
	CHECK(error.empty());
	CHECK(mesh->GetPath() == "Runtime/Meshes/Floor.glb");
	CHECK(RuntimeMeshes::IsPath(mesh->GetPath()));
	CHECK_FALSE(RuntimeMeshes::IsPath("Runtime/Meshes/.glb"));
	CHECK_FALSE(RuntimeMeshes::IsPath("Models/Floor.glb"));
	CHECK(AssetManager::GetAssetType(mesh->GetPath()) == AssetType::Mesh);
	CHECK(RuntimeMeshes::Find("Floor") == mesh);
	CHECK(RuntimeMeshes::Find("Runtime/Meshes/Floor.glb") == mesh);
	CHECK(RuntimeMeshes::Find("Wall") == nullptr);
	CHECK(AssetManager::GetMesh(mesh->GetPath()) == mesh->GetMesh());

	// Empty, it has nothing to draw.
	CHECK(mesh->GetMesh()->GetVertices().empty());
	CHECK(mesh->GetMesh()->GetIndices().empty());

	REQUIRE(mesh->Set(SquarePoints(2.0f, 0.5f), c_SquareTriangles, {}, {}).empty());
	const Mesh& built = *mesh->GetMesh();
	REQUIRE(built.GetVertices().size() == 4);
	CHECK(built.GetIndices() == c_SquareTriangles);
	REQUIRE(built.GetSubmeshes().size() == 1);
	CHECK(built.GetSubmeshes()[0].IndexCount == 6);
	CHECK(built.GetBoundingBox().Min == glm::vec3(-1.0f, 0.5f, -1.0f));
	CHECK(built.GetBoundingBox().Max == glm::vec3(1.0f, 0.5f, 1.0f));
	// Counter-clockwise seen from above: the worked-out normals face up.
	CHECK(mesh->HasAutoNormals());
	for (const Vertex& vertex : built.GetVertices())
		CHECK(glm::length(vertex.Normal - glm::vec3(0.0f, 1.0f, 0.0f)) < 1e-5f);
	const uint64_t version = built.GetVersion();

	// Moving the points keeps the triangles and works the normals out again: lifting one corner tilts it.
	std::vector<glm::vec3> moved = SquarePoints(2.0f, 0.5f);
	moved[1].y = 2.5f;
	REQUIRE(mesh->SetPoints(moved).empty());
	CHECK(built.GetVersion() > version);
	CHECK(built.GetIndices() == c_SquareTriangles);
	CHECK(built.GetBoundingBox().Max.y == 2.5f);
	CHECK(built.GetVertices()[3].Normal.y > 0.99f);		// On the triangle that stayed flat only
	CHECK(built.GetVertices()[1].Normal.y < 0.9f);
	CHECK(built.GetVertices()[1].Normal.x < -0.1f);

	// Normals of its own are kept until the next Set.
	REQUIRE(mesh->SetNormals(std::vector<glm::vec3>(4, glm::vec3(0.0f, 0.0f, 2.0f))).empty());
	CHECK_FALSE(mesh->HasAutoNormals());
	REQUIRE(mesh->SetPoints(SquarePoints(2.0f, 0.0f)).empty());
	CHECK(built.GetVertices()[0].Normal == glm::vec3(0.0f, 0.0f, 1.0f));	// Normalized
	REQUIRE(mesh->SetUVs({ { 0.0f, 0.0f }, { 1.0f, 0.0f }, { 1.0f, 1.0f }, { 0.0f, 1.0f } }).empty());
	CHECK(built.GetVertices()[2].TexCoord == glm::vec2(1.0f, 1.0f));
	// Point colors: one per point, or none.
	CHECK(built.GetColors().empty());
	const std::vector<glm::vec4> colors = { { 1, 0, 0, 1 }, { 0, 1, 0, 1 }, { 0, 0, 1, 1 }, { 1, 1, 1, 0.5f } };
	REQUIRE(mesh->SetColors(colors).empty());
	CHECK(built.GetColors() == colors);
	CHECK(mesh->SetColors({ { 1, 0, 0, 1 } }).find("one color per point") != std::string::npos);
	REQUIRE(mesh->SetPoints(SquarePoints(2.0f, 0.0f)).empty());
	CHECK(built.GetColors() == colors);		// Moving the points keeps them
	REQUIRE(mesh->SetColors({}).empty());
	CHECK(built.GetColors().empty());

	// Mistakes change nothing and say what's wrong.
	const uint64_t before = built.GetVersion();
	CHECK(mesh->SetPoints(SquarePoints(2.0f, 0.0f)).empty());
	CHECK(mesh->SetPoints({ { 0.0f, 0.0f, 0.0f } }).find("keeps how many there are (4, not 1)") != std::string::npos);
	CHECK(mesh->Set(SquarePoints(1.0f, 0.0f), { 0, 1, 4 }, {}, {}).find("uses point 4, but there are only 4 points") != std::string::npos);
	CHECK(mesh->Set(SquarePoints(1.0f, 0.0f), { 0, 1 }, {}, {}).find("whole number of triangles") != std::string::npos);
	CHECK(mesh->Set(SquarePoints(1.0f, 0.0f), c_SquareTriangles, { { 0.0f, 1.0f, 0.0f } }, {}).find("one normal per point") != std::string::npos);
	CHECK(mesh->SetPoints({ { NAN, 0.0f, 0.0f }, {}, {}, {} }).find("ordinary numbers") != std::string::npos);
	CHECK(built.GetVersion() == before + 1);
	CHECK(built.GetVertices().size() == 4);

	// Making it again by name gives the same one, emptied.
	CHECK(RuntimeMeshes::Create("Floor", error) == mesh);
	CHECK(mesh->GetPoints().empty());
	CHECK(built.GetIndices().empty());
	CHECK(RuntimeMeshes::GetNames() == std::vector<std::string> { "Floor" });
	CHECK(RuntimeMeshes::Remove("Floor"));
	CHECK(RuntimeMeshes::Find("Floor") == nullptr);
	CHECK_FALSE(RuntimeMeshes::Create("a/b", error));
	CHECK(error.find("can't have /") != std::string::npos);
}

TEST_CASE("A static body with a mesh collider collides with a script mesh as it is each step")
{
	CleanRuntimeMeshes clean;
	std::string error;
	Ref<RuntimeMesh> floorMesh = RuntimeMeshes::Create("Floor", error);
	REQUIRE(floorMesh);

	Ref<Scene> scene = CreateRef<Scene>();
	Entity floor = scene->CreateEntity("Floor");
	floor.AddComponent<MeshRendererComponent>().MeshPath = floorMesh->GetPath();
	floor.AddComponent<RigidBodyComponent>().Type = RigidBodyType::Static;
	floor.AddComponent<MeshColliderComponent>();
	Entity box = scene->CreateEntity("Box");
	box.GetTransform().Translation = { 0.0f, 3.0f, 0.0f };
	box.AddComponent<RigidBodyComponent>();
	box.AddComponent<BoxColliderComponent>();

	// The mesh has no triangles yet: the floor's body is there all the same, waiting.
	scene->OnRuntimeStart();
	PhysicsWorld& physics = *scene->GetPhysicsWorld();
	CHECK(physics.GetBodyCount() == 2);

	int enters = 0, exits = 0;
	const float timestep = scene->GetSettings().FixedTimestep;
	auto step = [&](int steps)
	{
		for (int i = 0; i < steps; i++)
		{
			scene->OnUpdateRuntime(timestep);
			for (const ContactEvent& event : physics.GetContactEvents())
			{
				const bool withFloor = event.EntityA == floor.GetUUID() || event.EntityB == floor.GetUUID();
				enters += event.Type == ContactEventType::CollisionEnter && withFloor ? 1 : 0;
				exits += event.Type == ContactEventType::CollisionExit && withFloor ? 1 : 0;
			}
		}
	};

	// Built while the box falls, the floor catches it.
	step(6);
	REQUIRE(floorMesh->Set(SquarePoints(20.0f, 0.0f), c_SquareTriangles, {}, {}).empty());
	step(300);
	CHECK(box.GetTransform().Translation.y == doctest::Approx(0.5f).epsilon(0.02));
	CHECK(enters == 1);
	CHECK(exits == 0);

	// Moving the floor's points a little every step, under a box that's asleep by now: the box rides it,
	// with no exit and enter while it stays on.
	for (int i = 1; i <= 60; i++)
	{
		REQUIRE(floorMesh->SetPoints(SquarePoints(20.0f, 0.01f * static_cast<float>(i))).empty());
		step(1);
	}
	step(60);
	CHECK(box.GetTransform().Translation.y == doctest::Approx(1.1f).epsilon(0.03));
	CHECK(enters == 1);
	CHECK(exits == 0);

	// Lowered from under it, the box wakes, falls and lands again.
	REQUIRE(floorMesh->SetPoints(SquarePoints(20.0f, -3.0f)).empty());
	step(240);
	CHECK(box.GetTransform().Translation.y == doctest::Approx(-2.5f).epsilon(0.02));
	CHECK(exits == 1);
	CHECK(enters == 2);
	CHECK(physics.GetBodyCount() == 2);
	scene->OnRuntimeStop();
}

TEST_CASE("Python builds, changes, reads back and saves a mesh, which loads again as a model")
{
	CleanRuntimeMeshes clean;
	const std::filesystem::path assets = BellowsTests::GetTestOutputDirectory() / "RuntimeMeshScripts";
	std::filesystem::remove_all(assets);
	std::filesystem::create_directories(assets);
	AssetManager::SetAssetDirectory(assets);
	ScriptEngine::ResetErrorCount();

	std::string output;
	REQUIRE(ScriptEngine::ExecuteSource(
		"m = bellows.Mesh('Ramp')\n"
		"m.build([(0, 0, 0), (2, 0, 0), (2, 1, -2), (0, 1, -2)], [0, 1, 2, 0, 2, 3], uvs=[(0, 0, 0), (1, 0, 0), (1, 1, 0), (0, 1, 0)])\n"
		"print(m.name, m.path, m.point_count, m.triangle_count, repr(m))\n"
		"print(m.triangles, [round(n.y, 3) for n in m.normals], [tuple(round(c, 3) for c in uv) for uv in m.uvs])\n"
		"m.points = [(p.x, p.y + 1, p.z) for p in m.points]\n"
		"m.colors = [(1, 0, 0, 1), (0, 1, 0, 1), (0, 0, 1, 1), (1, 1, 1, 0.5)]\n"
		"print('colors', [tuple(round(c, 3) for c in color) for color in m.colors])\n"
		"print([round(p.y, 3) for p in m.points])\n"
		"print(bellows.Mesh.find('Ramp').path, bellows.Mesh.find('Nothing'), bellows.Mesh.find('Ramp') == m, len({m, bellows.Mesh.find('Ramp')}))\n"
		"m.save('Models/Ramp.glb')\n", output));
	INFO(output);
	CHECK(output.find("Ramp Runtime/Meshes/Ramp.glb 4 2 Mesh('Ramp')") != std::string::npos);
	// The ramp climbs 1 in 2 toward -Z, so its normals lean back: y = 2 / sqrt(5).
	CHECK(output.find("[0, 1, 2, 0, 2, 3] [0.894, 0.894, 0.894, 0.894] [(0.0, 0.0, 0.0), (1.0, 0.0, 0.0), (1.0, 1.0, 0.0), (0.0, 1.0, 0.0)]") != std::string::npos);
	CHECK(output.find("[1.0, 1.0, 2.0, 2.0]") != std::string::npos);
	CHECK(output.find("colors [(1.0, 0.0, 0.0, 1.0), (0.0, 1.0, 0.0, 1.0), (0.0, 0.0, 1.0, 1.0), (1.0, 1.0, 1.0, 0.5)]") != std::string::npos);
	CHECK(output.find("Runtime/Meshes/Ramp.glb None True 1") != std::string::npos);

	// The saved model loads as any model does, with the same points, triangles and UVs.
	REQUIRE(std::filesystem::exists(assets / "Models" / "Ramp.glb"));
	Ref<Mesh> loaded = AssetManager::GetMesh("Models/Ramp.glb");
	REQUIRE(loaded);
	const Ref<RuntimeMesh> made = RuntimeMeshes::Find("Ramp");
	REQUIRE(made);
	const Mesh& original = *made->GetMesh();
	REQUIRE(loaded->GetSubmeshes().size() == 1);
	const Submesh& part = loaded->GetSubmeshes()[0];
	REQUIRE(part.IndexCount == 6);
	for (uint32_t i = 0; i < part.IndexCount; i++)
	{
		const Vertex& a = loaded->GetVertices()[part.BaseVertex + loaded->GetIndices()[part.BaseIndex + i]];
		const Vertex& b = original.GetVertices()[original.GetIndices()[i]];
		const glm::vec3 position = glm::vec3(part.Transform * glm::vec4(a.Position, 1.0f));
		CAPTURE(i);
		CHECK(glm::length(position - b.Position) < 1e-5f);
		CHECK(glm::length(a.TexCoord - b.TexCoord) < 1e-5f);
		CHECK(glm::length(glm::mat3(part.Transform) * a.Normal - b.Normal) < 1e-4f);
	}
	// Its point colors come back too, each point's own.
	REQUIRE(loaded->GetColors().size() == loaded->GetVertices().size());
	for (uint32_t i = 0; i < part.IndexCount; i++)
	{
		CAPTURE(i);
		CHECK(loaded->GetColors()[part.BaseVertex + loaded->GetIndices()[part.BaseIndex + i]] == original.GetColors()[original.GetIndices()[i]]);
	}

	// Mistakes are reported in words.
	for (const char* bad : {
		"m.points = [(0, 0, 0)]",
		"m.build([(0, 0, 0)], [0, 0, 1])",
		"m.build([(0, 0, 0)], [0, 0, -1])",
		"m.build([(0, 0, 0)], [0, 0])",
		"m.normals = [(0, 1, 0)]",
		"m.colors = [(1, 0, 0, 1)]",
		"bellows.Mesh('')",
		"m.save('Models/Ramp.obj')",
		"m.save('Runtime/Meshes/Other.glb')" })
	{
		CAPTURE(bad);
		REQUIRE(ScriptEngine::ExecuteSource(std::string("try:\n    ") + bad + "\nexcept ValueError as e:\n    print('REFUSED', e)\n", output));
		CHECK(output.find("REFUSED") != std::string::npos);
	}
	REQUIRE(ScriptEngine::ExecuteSource("try:\n    m.build([(0, 0, 0)], [0, 0, 1])\nexcept ValueError as e:\n    print(e)\n", output));
	// Python counts the points from 0 (ForgeScript from 1: FeatureTest.forge checks its message).
	CHECK(output.find("A triangle uses point 1, but the points are 0 to 0") != std::string::npos);

	// An empty mesh has nothing to save; remove() frees the name.
	REQUIRE(ScriptEngine::ExecuteSource("e = bellows.Mesh('Empty')\ntry:\n    e.save('Models/Empty.glb')\nexcept RuntimeError as x:\n    print('NOT SAVED', x)\n", output));
	CHECK(output.find("NOT SAVED The mesh 'Empty' has no triangles to save") != std::string::npos);
	REQUIRE(ScriptEngine::ExecuteSource("m.remove()\nprint(bellows.Mesh.find('Ramp'))\n", output));
	CHECK(output.find("None") != std::string::npos);
	CHECK(ScriptEngine::GetErrorCount() == 0);
}

TEST_CASE("[gpu] A Mesh Renderer draws a script mesh, and its changes from the next frame")
{
	CleanRuntimeMeshes clean;
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();
	AssetManager::SetAssetDirectory(BellowsTests::GetTestOutputDirectory() / "RuntimeMeshRender");

	// An unlit red material, so the picture's red is the mesh.
	Ref<Material> material = CreateRef<Material>("Red");
	material->EditProperties().Unlit = true;
	material->EditProperties().AlbedoColor = glm::vec4(1.0f, 0.0f, 0.0f, 1.0f);
	AssetManager::RegisterMaterial("Materials/Red.bmat", material);

	std::string error;
	Ref<RuntimeMesh> shape = RuntimeMeshes::Create("Shape", error);
	REQUIRE(shape);
	// A square facing the camera (+Z) over the left half of the view.
	auto square = [](float left, float right, float bottom, float top)
	{
		return std::vector<glm::vec3> { { left, bottom, 0.0f }, { right, bottom, 0.0f }, { right, top, 0.0f }, { left, top, 0.0f } };
	};
	REQUIRE(shape->Set(square(-1.0f, -0.1f, -0.5f, 0.5f), c_SquareTriangles, {}, {}).empty());

	Ref<Scene> scene = CreateRef<Scene>("Script mesh");
	SceneRendererSettings& settings = scene->GetSettings().Rendering;
	settings.BloomEnabled = false;
	settings.FXAAEnabled = false;
	settings.Vignette = 0.0f;
	Entity entity = scene->CreateEntity("Shape");
	auto& meshRenderer = entity.AddComponent<MeshRendererComponent>();
	meshRenderer.MeshPath = shape->GetPath();
	meshRenderer.MaterialPath = "Materials/Red.bmat";

	constexpr uint32_t width = 160, height = 160;
	SceneRenderer renderer;
	renderer.SetViewportSize(width, height);
	RenderCamera camera;
	camera.Position = glm::vec3(0.0f, 0.0f, 2.5f);
	camera.View = glm::lookAt(camera.Position, glm::vec3(0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
	camera.Projection = glm::perspective(glm::radians(45.0f), 1.0f, 0.1f, 10.0f);
	auto render = [&]()
	{
		for (int frame = 0; frame < 2; frame++)
			scene->OnRender(renderer, camera);
		return Renderer::ReadbackTexture(renderer.GetFinalImage());
	};
	const glm::ivec2 left(width / 2 - 30, height / 2), right(width / 2 + 30, height / 2), high(width / 2 + 30, height / 2 - 55);
	auto redAt = [](const Image& image, glm::ivec2 at)
	{
		const glm::vec4 color = image.GetAverageColor(at.x - 2, at.y - 2, 5, 5);
		return color.r > 0.6f && color.g < 0.2f && color.b < 0.2f;
	};

	const Image first = render();
	REQUIRE(first.IsValid());
	first.SavePNG(BellowsTests::GetTestOutputDirectory() / "RuntimeMeshFirst.png");
	CHECK(redAt(first, left));
	CHECK_FALSE(redAt(first, right));

	// Moved to the right half, it's drawn there on the next frame, from the same buffers.
	const nvrhi::IBuffer* vertexBuffer = shape->GetMesh()->GetVertexBuffer();
	REQUIRE(shape->SetPoints(square(0.1f, 1.0f, -0.5f, 0.5f)).empty());
	const Image moved = render();
	moved.SavePNG(BellowsTests::GetTestOutputDirectory() / "RuntimeMeshMoved.png");
	CHECK_FALSE(redAt(moved, left));
	CHECK(redAt(moved, right));
	CHECK_FALSE(redAt(moved, high));
	CHECK(shape->GetMesh()->GetVertexBuffer() == vertexBuffer);

	// Point colors multiply the material's color: green points on the red material draw black, and on a
	// white material green.
	REQUIRE(shape->SetColors(std::vector<glm::vec4>(4, glm::vec4(0.0f, 1.0f, 0.0f, 1.0f))).empty());
	const Image tinted = render();
	const glm::vec4 dark = tinted.GetAverageColor(right.x - 2, right.y - 2, 5, 5);
	INFO("on red ", dark.r, " ", dark.g, " ", dark.b);
	CHECK(dark.r < 0.1f);
	CHECK(dark.g < 0.1f);
	material->EditProperties().AlbedoColor = glm::vec4(1.0f);
	const Image green = render();
	green.SavePNG(BellowsTests::GetTestOutputDirectory() / "RuntimeMeshColors.png");
	const glm::vec4 bright = green.GetAverageColor(right.x - 2, right.y - 2, 5, 5);
	INFO("on white ", bright.r, " ", bright.g, " ", bright.b);
	CHECK(bright.g > 0.6f);
	CHECK(bright.g > bright.r + 0.3f);	// Tone mapping lifts the other channels of a bright green a little
	CHECK(bright.b < 0.2f);
	material->EditProperties().AlbedoColor = glm::vec4(1.0f, 0.0f, 0.0f, 1.0f);
	REQUIRE(shape->SetColors({}).empty());
	CHECK(redAt(render(), right));

	// Built again with more points (a second square above), it outgrows its buffers and is drawn whole.
	std::vector<glm::vec3> points = square(0.1f, 1.0f, -0.5f, 0.5f);
	const std::vector<glm::vec3> above = square(0.1f, 1.0f, 0.6f, 0.9f);
	points.insert(points.end(), above.begin(), above.end());
	std::vector<uint32_t> triangles = c_SquareTriangles;
	for (uint32_t index : c_SquareTriangles)
		triangles.push_back(index + 4);
	for (int copy = 0; copy < 8; copy++)	// The same two squares many times over, to grow well past the room left
	{
		for (size_t i = 0; i < 8; i++)
			points.push_back(points[i]);
		for (size_t i = 0; i < 12; i++)
			triangles.push_back(triangles[i] + 8 * static_cast<uint32_t>(copy + 1));
	}
	REQUIRE(shape->Set(points, triangles, {}, {}).empty());
	const Image grown = render();
	grown.SavePNG(BellowsTests::GetTestOutputDirectory() / "RuntimeMeshGrown.png");
	CHECK(redAt(grown, right));
	CHECK(redAt(grown, high));
	CHECK(shape->GetMesh()->GetVertexBuffer() != vertexBuffer);

	// Emptied, nothing is drawn.
	shape->Clear();
	const Image empty = render();
	CHECK_FALSE(redAt(empty, right));
	CHECK_FALSE(redAt(empty, high));
	CHECK(RenderDevice::GetValidationErrorCount() == 0);
}
