#include <doctest/doctest.h>

#include "TestUtilities.h"

#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Core/Application.h"
#include "Bellows/Core/FileSystem.h"
#include "Bellows/Physics/PhysicsWorld.h"
#include "Bellows/Renderer/Image.h"
#include "Bellows/Renderer/RenderDevice.h"
#include "Bellows/Renderer/Renderer.h"
#include "Bellows/Renderer/SceneRenderer.h"
#include "Bellows/Scene/Components.h"
#include "Bellows/Scene/Entity.h"
#include "Bellows/Scene/Scene.h"
#include "Bellows/Scene/SceneSerializer.h"
#include "Bellows/Scripting/ScriptEngine.h"

#include <glm/gtc/matrix_transform.hpp>

#include <string>
#include <utility>
#include <vector>

using namespace Bellows;

namespace {

	void MakeActiveProject(const std::string& name, const std::vector<std::pair<std::string, std::string>>& scripts)
	{
		const std::filesystem::path assets = BellowsTests::GetTestOutputDirectory() / name;
		for (const auto& [path, source] : scripts)
			REQUIRE(FileSystem::WriteTextFile(assets / path, source));
		AssetManager::SetAssetDirectory(assets);
	}

	void RunFrames(Scene& scene, int frames)
	{
		for (int i = 0; i < frames; i++)
			scene.OnUpdateRuntime(1.0f / 60.0f);
	}

}

TEST_CASE("An entity turned off is off with everything under it, wherever it moves, and stays off when saved")
{
	Ref<Scene> scene = CreateRef<Scene>("Active");
	Entity cart = scene->CreateEntity("Cart");
	Entity wheel = scene->CreateChildEntity(cart, "Wheel");
	Entity bolt = scene->CreateChildEntity(wheel, "Bolt");
	Entity crate = scene->CreateEntity("Crate");

	CHECK(scene->IsActiveInHierarchy(bolt));
	scene->SetActive(cart, false);
	CHECK_FALSE(cart.GetComponent<TagComponent>().Active);
	CHECK_FALSE(scene->IsActiveInHierarchy(cart));
	CHECK_FALSE(scene->IsActiveInHierarchy(bolt));
	CHECK(wheel.GetComponent<TagComponent>().Active);	// Its own switch is still on
	CHECK(scene->IsActiveInHierarchy(crate));

	// Moved out from under the cart, the wheel (and its bolt) is on again; moved under it, the crate is off.
	REQUIRE(scene->SetParent(wheel, crate));
	CHECK(scene->IsActiveInHierarchy(bolt));
	REQUIRE(scene->SetParent(crate, cart));
	CHECK_FALSE(scene->IsActiveInHierarchy(bolt));
	// A new child of an inactive entity starts off.
	CHECK_FALSE(scene->IsActiveInHierarchy(scene->CreateChildEntity(cart, "Spare")));

	// Systems get only the active entities.
	cart.AddComponent<MeshRendererComponent>();
	bolt.AddComponent<MeshRendererComponent>();
	Entity lamp = scene->CreateEntity("Lamp");
	lamp.AddComponent<MeshRendererComponent>();
	std::vector<std::string> drawn;
	for (entt::entity handle : scene->GetActiveEntitiesWith<MeshRendererComponent>())
		drawn.push_back(Entity(handle, scene.get()).GetName());
	CHECK(drawn == std::vector<std::string> { "Lamp" });

	// Saved and loaded, and copied for play, the switch stays off.
	const std::filesystem::path path = BellowsTests::GetTestOutputDirectory() / "Active" / "Active.bscene";
	REQUIRE(SceneSerializer::Serialize(*scene, path));
	Ref<Scene> loaded = CreateRef<Scene>();
	REQUIRE(SceneSerializer::Deserialize(*loaded, path));
	CHECK_FALSE(loaded->FindEntityByName("Cart").GetComponent<TagComponent>().Active);
	CHECK_FALSE(loaded->IsActiveInHierarchy(loaded->FindEntityByName("Bolt")));
	CHECK(loaded->FindEntityByName("Lamp").GetComponent<TagComponent>().Active);
	Ref<Scene> copy = Scene::Copy(loaded);
	CHECK_FALSE(copy->IsActiveInHierarchy(copy->FindEntityByName("Bolt")));
	scene->SetActive(cart, true);
	CHECK(scene->IsActiveInHierarchy(bolt));
}

TEST_CASE("An inactive body leaves the simulation and comes back when turned on")
{
	Ref<Scene> scene = CreateRef<Scene>("Active physics");
	Entity floor = scene->CreateEntity("Floor");
	floor.AddComponent<RigidBodyComponent>().Type = RigidBodyType::Static;
	floor.AddComponent<BoxColliderComponent>().HalfExtents = { 10.0f, 0.5f, 10.0f };
	floor.GetTransform().Translation = { 0.0f, -0.5f, 0.0f };
	Entity ball = scene->CreateEntity("Ball");
	ball.GetTransform().Translation = { 0.0f, 5.0f, 0.0f };
	ball.AddComponent<RigidBodyComponent>().Type = RigidBodyType::Dynamic;
	ball.AddComponent<SphereColliderComponent>().Radius = 0.5f;
	scene->SetActive(ball, false);
	scene->OnRuntimeStart();

	// Off: no body, so it doesn't fall and a ray passes where it is.
	RunFrames(*scene, 30);
	CHECK_FALSE(scene->GetPhysicsWorld()->HasBody(ball));
	CHECK(ball.GetTransform().Translation.y == doctest::Approx(5.0f));
	RaycastHit hit;
	REQUIRE(scene->GetPhysicsWorld()->Raycast({ 0.0f, 10.0f, 0.0f }, { 0.0f, -1.0f, 0.0f }, 20.0f, hit));
	CHECK(hit.Entity == floor.GetUUID());

	// On: it falls; off again in mid-air, it stops where it is.
	scene->SetActive(ball, true);
	RunFrames(*scene, 20);
	CHECK(scene->GetPhysicsWorld()->HasBody(ball));
	const float falling = ball.GetTransform().Translation.y;
	CHECK(falling < 4.9f);
	scene->SetActive(ball, false);
	RunFrames(*scene, 20);
	CHECK_FALSE(scene->GetPhysicsWorld()->HasBody(ball));
	CHECK(ball.GetTransform().Translation.y == doctest::Approx(falling));
	scene->OnRuntimeStop();
}

TEST_CASE("Scripts on an inactive entity hold: they start when it's turned on, and pause when it's turned off")
{
	REQUIRE(ScriptEngine::IsInitialized());
	ScriptEngine::ResetErrorCount();
	MakeActiveProject("ActiveScripts", {
		{ "Scripts/Counter.forge",
			"set ticks to 0\n"
			"when created\n"
			"\tset my name to \"Started\"\n"
			"end\n"
			"when update with delta\n"
			"\tadd 1 to ticks\n"
			"\tset my position to vector(ticks, 0, 0)\n"
			"end\n" },
		{ "Scripts/Waiter.forge",
			"when created\n"
			"\twait 0.5 seconds\n"
			"\tset my name to \"Waited\"\n"
			"end\n" },
		{ "Scripts/Counter.py",
			"import bellows\n\n"
			"class Counter(bellows.Script):\n"
			"    def on_update(self, dt):\n"
			"        self.entity.translate(bellows.Vec3(0.0, 1.0, 0.0))\n" } });

	Ref<Scene> scene = CreateRef<Scene>("Active scripts");
	Entity counter = scene->CreateEntity("Counter");
	counter.AddComponent<ScriptComponent>().ScriptPath = "Scripts/Counter.forge";
	Entity waiter = scene->CreateEntity("Waiter");
	waiter.AddComponent<ScriptComponent>().ScriptPath = "Scripts/Waiter.forge";
	Entity climber = scene->CreateEntity("Climber");
	climber.AddComponent<ScriptComponent>().ScriptPath = "Scripts/Counter.py";
	scene->SetActive(counter, false);
	scene->OnRuntimeStart();
	// Made a frame later than the waiter, its half-second wait ends after the others are held.
	RunFrames(*scene, 1);
	Entity sprinter = scene->CreateEntity("Sprinter");
	sprinter.AddComponent<ScriptComponent>().ScriptPath = "Scripts/Waiter.forge";

	// The counter hasn't started; the others run.
	RunFrames(*scene, 9);
	CHECK(counter.GetName() == "Counter");
	CHECK(counter.GetTransform().Translation.x == doctest::Approx(0.0f));
	CHECK(climber.GetTransform().Translation.y == doctest::Approx(10.0f));

	// Turned on, it starts ('created') and updates.
	scene->SetActive(counter, true);
	RunFrames(*scene, 5);
	CHECK(counter.GetName() == "Started");
	const float counted = counter.GetTransform().Translation.x;
	CHECK(counted >= 4.0f);

	// Turned off, its updates hold, the Python script's too, and a wait under way holds with them.
	scene->SetActive(counter, false);
	scene->SetActive(climber, false);
	scene->SetActive(waiter, false);
	// Meanwhile an active entity's wait ends on time: not before half a second, and by a few frames after.
	RunFrames(*scene, 10);
	CHECK(sprinter.GetName() == "Sprinter");
	RunFrames(*scene, 10);
	CHECK(sprinter.GetName() == "Waited");
	RunFrames(*scene, 40);
	CHECK(counter.GetTransform().Translation.x == doctest::Approx(counted));
	CHECK(climber.GetTransform().Translation.y == doctest::Approx(15.0f));
	CHECK(waiter.GetName() == "Waiter");

	// Turned on again, everything picks up where it was.
	scene->SetActive(waiter, true);
	scene->SetActive(counter, true);
	RunFrames(*scene, 40);
	CHECK(waiter.GetName() == "Waited");
	CHECK(counter.GetTransform().Translation.x > counted);
	scene->OnRuntimeStop();
	CHECK_EQ(ScriptEngine::GetErrorCount(), 0u);
	AssetManager::SetAssetDirectory({});
}

TEST_CASE("[gpu] An inactive entity isn't drawn")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();

	Ref<Scene> scene = CreateRef<Scene>("Active render");
	SceneRendererSettings& settings = scene->GetSettings().Rendering;
	settings.BloomEnabled = false;
	settings.FXAAEnabled = false;
	settings.Vignette = 0.0f;
	Entity box = scene->CreateEntity("Box");
	box.AddComponent<MeshRendererComponent>().MeshPath = "Builtin/Cube";

	SceneRenderer renderer;
	renderer.SetViewportSize(64, 64);
	RenderCamera camera;
	camera.Position = glm::vec3(0.0f, 0.0f, 4.0f);
	camera.View = glm::lookAt(camera.Position, glm::vec3(0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
	camera.Projection = glm::perspective(glm::radians(45.0f), 1.0f, 0.1f, 50.0f);
	auto render = [&]()
	{
		for (int frame = 0; frame < 2; frame++)
			scene->OnRender(renderer, camera);
		return renderer.ReadEntityID(32, 32);
	};

	CHECK(render() == box.GetRenderID());
	scene->SetActive(box, false);
	CHECK(render() == 0u);
	scene->SetActive(box, true);
	CHECK(render() == box.GetRenderID());
	CHECK(RenderDevice::GetValidationErrorCount() == 0);
}
