#include <doctest/doctest.h>

#include "TestUtilities.h"

#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Core/FileSystem.h"
#include "Bellows/Scene/Entity.h"
#include "Bellows/Scene/Scene.h"
#include "Bellows/Scripting/ForgeScriptBindings.h"
#include "Bellows/Scripting/ScriptApi.h"
#include "Bellows/Scripting/ScriptEngine.h"

#include <cmath>
#include <limits>

using namespace Bellows;

namespace {

	// A throwaway project folder with the given scripts (path -> source).
	void MakeForgeProject(const std::string& name, const std::vector<std::pair<std::string, std::string>>& scripts)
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

	Entity AddScripted(Scene& scene, const std::string& name, const std::string& scriptPath)
	{
		Entity entity = scene.CreateEntity(name);
		entity.AddComponent<ScriptComponent>().ScriptPath = scriptPath;
		return entity;
	}

}

TEST_CASE("ForgeScript scripts run their lifecycle events on entities")
{
	REQUIRE(ScriptEngine::IsInitialized());
	ScriptEngine::ResetErrorCount();
	MakeForgeProject("ForgeLifecycle", {
		{ "Scripts/Mover.forge",
			"set speed to 2\n"
			"set label to \"default\"\n"
			"set updates to 0\n"
			"\n"
			"when created\n"
			"\tset my name to \"Created:{label}\"\n"
			"\tcreate_entity(\"SpawnedByForge\")\n"
			"\tstart spawn_later()\n"
			"end\n"
			"\n"
			"function spawn_later()\n"
			"\twait 0.5 seconds\n"
			"\tcreate_entity(\"AfterWait\")\n"
			"end\n"
			"\n"
			"when update with delta\n"
			"\tadd 1 to updates\n"
			"\tself.translate(vector(speed * delta, 0, 0))\n"
			"end\n"
			"\n"
			"when destroyed\n"
			"\tcreate_entity(\"DestroyMarker {updates}\")\n"
			"end\n" },
		{ "Scripts/Listener.forge",
			"when created\n"
			"\ttrigger listener ready with my name\n"
			"end\n"
			"when listener ready with who\n"
			"\tset my name to \"Heard \" + who\n"
			"end\n" } });

	Ref<Scene> scene = CreateRef<Scene>();
	Entity mover = AddScripted(*scene, "Mover", "Scripts/Mover.forge");
	ScriptComponent& script = mover.GetComponent<ScriptComponent>();
	script.Fields["speed"] = 6.0;
	script.Fields["label"] = std::string("custom");
	Entity listener = AddScripted(*scene, "Listener", "Scripts/Listener.forge");

	scene->OnRuntimeStart();
	CHECK_EQ(mover.GetName(), std::string("Created:custom"));
	CHECK(scene->FindEntityByName("SpawnedByForge"));
	// 'trigger' reaches every script, including the one that sent it.
	CHECK_EQ(listener.GetName(), std::string("Heard Listener"));
	CHECK_FALSE(scene->FindEntityByName("AfterWait"));

	RunFrames(*scene, 60);
	CHECK(scene->FindEntityByName("AfterWait"));
	CHECK(mover.GetTransform().Translation.x == doctest::Approx(6.0f).epsilon(0.01));

	scene->DestroyEntity(mover);
	RunFrames(*scene, 1);
	CHECK(scene->FindEntityByName("DestroyMarker 60"));
	scene->OnRuntimeStop();
	CHECK_EQ(ScriptEngine::GetErrorCount(), 0u);
	AssetManager::SetAssetDirectory({});
}

TEST_CASE("A dropdown's 'changed' reaches ForgeScript counted from 1; other events' numbers as they are")
{
	REQUIRE(ScriptEngine::IsInitialized());
	ScriptEngine::ResetErrorCount();
	MakeForgeProject("ForgeDropdownChanged", {
		{ "Scripts/Menu.forge",
			"set heard to []\n"
			"when changed with option, who\n"
			"\tadd \"changed {option}\" to heard\n"
			"\tset my name to heard.join(\", \")\n"
			"end\n"
			"when picked with number, who\n"
			"\tadd \"picked {number}\" to heard\n"
			"\tset my name to heard.join(\", \")\n"
			"end\n" } });

	Ref<Scene> scene = CreateRef<Scene>();
	Entity menu = AddScripted(*scene, "Menu", "Scripts/Menu.forge");
	menu.AddComponent<UIDropdownComponent>().Options = { "Low", "Medium", "High" };
	scene->OnRuntimeStart();
	// As the scene raises it: the option's engine number (from 0) marked as a position, then the widget.
	Scripting::EmitScriptEventFrom(Scripting::ScriptEntity(menu), "changed", { 2.0, Scripting::ScriptEntity(menu) }, 0);
	Scripting::EmitScriptEventFrom(Scripting::ScriptEntity(menu), "picked", { 2.0, Scripting::ScriptEntity(menu) });
	CHECK_EQ(menu.GetName(), std::string("changed 3, picked 2"));
	scene->OnRuntimeStop();
	CHECK_EQ(ScriptEngine::GetErrorCount(), 0u);
	AssetManager::SetAssetDirectory({});
}

TEST_CASE("ForgeScript scripts get destroyed when play stops and reload after an edit")
{
	ScriptEngine::ResetErrorCount();
	MakeForgeProject("ForgeReload", { { "Scripts/Counter.forge",
		"when created\n\tset my name to \"first\"\nend\n"
		"when destroyed\n\tcreate_entity(\"Stopped\")\nend\n" } });

	Ref<Scene> scene = CreateRef<Scene>();
	Entity entity = AddScripted(*scene, "Counter", "Scripts/Counter.forge");
	scene->OnRuntimeStart();
	CHECK_EQ(entity.GetName(), std::string("first"));
	scene->OnRuntimeStop();
	CHECK(scene->FindEntityByName("Stopped"));

	// Each play session reads the script again, so edits made while stopped take effect.
	REQUIRE(FileSystem::WriteTextFile(AssetManager::GetAbsolutePath("Scripts/Counter.forge"),
		"when created\n\tset my name to \"second\"\nend\n"));
	scene->OnRuntimeStart();
	CHECK_EQ(entity.GetName(), std::string("second"));
	scene->OnRuntimeStop();
	CHECK_EQ(ScriptEngine::GetErrorCount(), 0u);
	AssetManager::SetAssetDirectory({});
}

TEST_CASE("ForgeScript errors are reported with their line and never crash the engine")
{
	ScriptEngine::ResetErrorCount();
	MakeForgeProject("ForgeErrors", {
		{ "Scripts/Broken.forge", "when created\n\tset x to\nend\n" },
		{ "Scripts/Faulty.forge",
			"set count to 0\n"
			"when update with delta\n"
			"\tadd 1 to count\n"
			"\tsay nothing + 1\n"
			"end\n" },
		{ "Scripts/Forever.forge", "when created\n\trepeat forever\n\t\tset busy to true\n\tend\nend\n" } });

	Ref<Scene> scene = CreateRef<Scene>();
	Entity broken = AddScripted(*scene, "Broken", "Scripts/Broken.forge");
	Entity faulty = AddScripted(*scene, "Faulty", "Scripts/Faulty.forge");
	AddScripted(*scene, "Forever", "Scripts/Forever.forge");
	AddScripted(*scene, "Missing", "Scripts/Missing.forge");

	scene->OnRuntimeStart();
	// The syntax mistake, the endless loop and the missing file.
	CHECK_EQ(ScriptEngine::GetErrorCount(), 3u);

	RunFrames(*scene, 30);
	// The failing update stops after ten errors, so the console stays readable.
	CHECK_EQ(ScriptEngine::GetErrorCount(), 13u);
	CHECK(ScriptEngine::GetLastError().find("Faulty.forge") != std::string::npos);
	CHECK(ScriptEngine::GetLastError().find("line 4") != std::string::npos);
	// A reset forgets the last error too, so a later test's message can't show this one.
	ScriptEngine::ResetErrorCount();
	CHECK_EQ(ScriptEngine::GetErrorCount(), 0u);
	CHECK(ScriptEngine::GetLastError().empty());
	scene->OnRuntimeStop();
	CHECK(broken);
	CHECK(faulty);
	AssetManager::SetAssetDirectory({});
}

TEST_CASE("ForgeScript script info lists top-level settings as Inspector fields")
{
	MakeForgeProject("ForgeInfo", {
		{ "Scripts/Player.forge",
			"set speed to 4.5\n"
			"set lives to 3\n"
			"set title to \"Hero\"\n"
			"set flying to no\n"
			"set spawn to vector(1, 2, 3)\n"
			"set tint to [1, 0, 0]\n"
			"set _hidden to 1\n"
			"set jump as number to 2\n"
			"set coins as list of number to 0\n"
			"set name as text to \"Ace\"\n"
			"set target as Entity to nothing\n"
			"when update with delta\n\tset local to 1\nend\n" },
		{ "Scripts/Broken.forge", "set to 5\n" } });

	ScriptClassInfo info;
	REQUIRE(ScriptEngine::GetClassInfo("Scripts/Player.forge", "", info));
	CHECK_EQ(info.ClassName, std::string("Player"));
	REQUIRE_EQ(info.Fields.size(), static_cast<size_t>(10));
	CHECK_EQ(info.Fields[0].Name, std::string("speed"));
	CHECK_EQ(std::get<double>(info.Fields[0].DefaultValue), 4.5);
	CHECK_EQ(std::get<int64_t>(info.Fields[1].DefaultValue), 3);
	CHECK_EQ(std::get<std::string>(info.Fields[2].DefaultValue), std::string("Hero"));
	CHECK_FALSE(std::get<bool>(info.Fields[3].DefaultValue));
	CHECK_EQ(std::get<glm::vec3>(info.Fields[4].DefaultValue), glm::vec3(1.0f, 2.0f, 3.0f));
	CHECK_EQ(std::get<glm::vec4>(info.Fields[5].DefaultValue), glm::vec4(1.0f, 0.0f, 0.0f, 1.0f));
	// A line's type decides the field: 'as number' is any number, though it starts whole. A type that
	// doesn't match its value ('list of number' set to 0, the checker's warning) leaves the value to decide.
	CHECK_EQ(std::get<double>(info.Fields[6].DefaultValue), 2.0);
	CHECK_EQ(std::get<int64_t>(info.Fields[7].DefaultValue), 0);
	CHECK_EQ(std::get<std::string>(info.Fields[8].DefaultValue), std::string("Ace"));
	// A setting that holds an entity is an entity field, empty to start.
	CHECK_EQ(info.Fields[9].Name, std::string("target"));
	REQUIRE(std::holds_alternative<ScriptFieldEntity>(info.Fields[9].DefaultValue));
	CHECK_EQ(static_cast<uint64_t>(std::get<ScriptFieldEntity>(info.Fields[9].DefaultValue).ID), 0u);

	CHECK_FALSE(ScriptEngine::GetClassInfo("Scripts/Broken.forge", "", info));
	CHECK(ScriptEngine::GetLastError().find("line 1") != std::string::npos);
	CHECK_FALSE(ScriptEngine::GetClassInfo("Scripts/Nowhere.forge", "", info));
	AssetManager::SetAssetDirectory({});
}

TEST_CASE("ForgeScript entity settings read the entity picked in the Inspector")
{
	ScriptEngine::ResetErrorCount();
	MakeForgeProject("ForgeEntityFields", { { "Scripts/Door.forge",
		"set key as Entity to nothing\n"
		"set spare as Entity to nothing\n"
		"set lost as Entity to nothing\n"
		"set unset as Entity to nothing\n"
		"function describe(e)\n"
		"\tif e is nothing then\n"
		"\t\treturn \"none\"\n"
		"\tend\n"
		"\treturn e.name\n"
		"end\n"
		"when created\n"
		"\tset my name to \"{describe(key)} {describe(spare)} {describe(lost)} {describe(unset)}\"\n"
		"\tkey.translate(vector(1, 0, 0))\n"
		"end\n" } });

	Ref<Scene> scene = CreateRef<Scene>();
	Entity key = scene->CreateEntity("Gold Key");
	Entity gone = scene->CreateEntity("Gone");
	const UUID goneID = gone.GetUUID();
	scene->DestroyEntity(gone);
	Entity door = AddScripted(*scene, "Door", "Scripts/Door.forge");
	ScriptComponent& script = door.GetComponent<ScriptComponent>();
	script.Fields["key"] = ScriptFieldEntity { key.GetUUID() };
	script.Fields["spare"] = ScriptFieldEntity {};
	script.Fields["lost"] = ScriptFieldEntity { goneID };

	scene->OnRuntimeStart();
	// The field is the entity itself: the script reads its name and moves it. Empty, deleted and unset
	// fields read as nothing.
	CHECK_EQ(door.GetName(), std::string("Gold Key none none none"));
	CHECK(key.GetTransform().Translation.x == doctest::Approx(1.0f));
	scene->OnRuntimeStop();
	CHECK_EQ(ScriptEngine::GetErrorCount(), 0u);
	AssetManager::SetAssetDirectory({});
}

TEST_CASE("ForgeScript scripts receive physics events")
{
	ScriptEngine::ResetErrorCount();
	MakeForgeProject("ForgePhysics", { { "Scripts/Ball.forge",
		"set hits to []\n"
		"set steps to 0\n"
		"when physics update with delta\n\tadd 1 to steps\nend\n"
		"when collided with other\n\tadd other.name to hits\nend\n"
		"when destroyed\n\tcreate_entity(\"Hits {hits} after {steps}\")\nend\n" } });

	Ref<Scene> scene = CreateRef<Scene>();
	Entity ground = scene->CreateEntity("Ground");
	ground.GetTransform().Translation = { 0.0f, -0.5f, 0.0f };
	ground.AddComponent<RigidBodyComponent>().Type = RigidBodyType::Static;
	ground.AddComponent<BoxColliderComponent>().HalfExtents = { 10.0f, 0.5f, 10.0f };
	Entity ball = AddScripted(*scene, "Ball", "Scripts/Ball.forge");
	ball.GetTransform().Translation = { 0.0f, 2.0f, 0.0f };
	ball.AddComponent<RigidBodyComponent>();
	ball.AddComponent<SphereColliderComponent>();

	scene->OnRuntimeStart();
	RunFrames(*scene, 120);
	scene->OnRuntimeStop();

	bool found = false;
	for (entt::entity handle : scene->GetAllEntitiesWith<TagComponent>())
	{
		const std::string name = Entity(handle, scene.get()).GetName();
		if (name.rfind("Hits [\"Ground\"] after ", 0) == 0)
			found = name != "Hits [\"Ground\"] after 0";
	}
	CHECK(found);
	CHECK_EQ(ScriptEngine::GetErrorCount(), 0u);
	AssetManager::SetAssetDirectory({});
}

TEST_CASE("ForgeScript scripts hear when a collision ends")
{
	// 'when collision ends with other' (the Contracts' entity script events): the ball lands on the
	// ground, and 10 steps later the script lifts it away, which ends the contact. (A body that comes to
	// rest goes to sleep about half a second later, and that ends its contacts too, so the lift comes
	// well before.)
	ScriptEngine::ResetErrorCount();
	MakeForgeProject("ForgeCollisionEnds", { { "Scripts/Ball.forge",
		"set steps to 0\n"
		"set landed_at to 0\n"
		"set lifted_at to 0\n"
		"set ended to []\n"
		"when physics update with delta\n"
		"\tadd 1 to steps\n"
		"\tif landed_at is above 0 and lifted_at is 0 and steps is landed_at + 10 then\n"
		"\t\tset lifted_at to steps\n"
		"\t\tset my position to vector(0, 50, 0)\n"
		"\tend\n"
		"end\n"
		"when collided with other\n"
		"\tif landed_at is 0 then set landed_at to steps end\n"
		"end\n"
		"when collision ends with other\n"
		"\tif lifted_at is above 0 then add other.name to ended end\n"
		"end\n"
		"when destroyed\n"
		"\tcreate_entity(\"Landed {landed_at is above 0}, lifted {lifted_at is above 0}, ended {ended}\")\n"
		"end\n" } });

	Ref<Scene> scene = CreateRef<Scene>();
	Entity ground = scene->CreateEntity("Ground");
	ground.GetTransform().Translation = { 0.0f, -0.5f, 0.0f };
	ground.AddComponent<RigidBodyComponent>().Type = RigidBodyType::Static;
	ground.AddComponent<BoxColliderComponent>().HalfExtents = { 10.0f, 0.5f, 10.0f };
	Entity ball = AddScripted(*scene, "Ball", "Scripts/Ball.forge");
	ball.GetTransform().Translation = { 0.0f, 2.0f, 0.0f };
	ball.AddComponent<RigidBodyComponent>();
	ball.AddComponent<SphereColliderComponent>();

	scene->OnRuntimeStart();
	RunFrames(*scene, 120);
	scene->OnRuntimeStop();

	std::string report;
	for (entt::entity handle : scene->GetAllEntitiesWith<TagComponent>())
	{
		const std::string name = Entity(handle, scene.get()).GetName();
		if (name.rfind("Landed ", 0) == 0)
			report = name;
	}
	CHECK_EQ(report, std::string("Landed true, lifted true, ended [\"Ground\"]"));
	CHECK_EQ(ScriptEngine::GetErrorCount(), 0u);
	AssetManager::SetAssetDirectory({});
}

TEST_CASE("ForgeScript sees frame timing as numbers")
{
	// Regression: frame() returned an unsigned 64-bit value, which ForgeScript shows as text (like IDs).
	ScriptEngine::ResetErrorCount();
	MakeForgeProject("ForgeTiming", { { "Scripts/Clock.forge",
		"when update with delta\n"
		"\tif frame() is above 0 and time() is above 0 and delta_time() is above 0 then set my name to \"ticking\" end\n"
		"end\n" } });

	Ref<Scene> scene = CreateRef<Scene>();
	Entity clock = AddScripted(*scene, "Clock", "Scripts/Clock.forge");
	scene->OnRuntimeStart();
	RunFrames(*scene, 3);
	scene->OnRuntimeStop();
	CHECK_EQ(clock.GetName(), std::string("ticking"));
	CHECK_EQ(ScriptEngine::GetErrorCount(), 0u);
	AssetManager::SetAssetDirectory({});
}

TEST_CASE("Script field overrides of another number type are shown and applied as the field's type")
{
	// Regression: set_field("walk_speed", 10.0) on "set walk_speed to 4" ran with 10, but the Inspector showed 4.
	ScriptEngine::ResetErrorCount();
	MakeForgeProject("ForgeFieldTypes", { { "Scripts/Walker.forge",
		"set walk_speed to 4\n"
		"set turn_speed to 90.0\n"
		"when created\n\tset my name to \"{walk_speed} {turn_speed}\"\nend\n" } });

	ScriptClassInfo info;
	REQUIRE(ScriptEngine::GetClassInfo("Scripts/Walker.forge", "", info));
	REQUIRE_EQ(info.Fields.size(), static_cast<size_t>(2));

	ScriptFieldValue shown;
	REQUIRE(ConvertScriptFieldValue(ScriptFieldValue(10.0), info.Fields[0].DefaultValue, shown));
	CHECK_EQ(std::get<int64_t>(shown), 10);
	REQUIRE(ConvertScriptFieldValue(ScriptFieldValue(2.6), info.Fields[0].DefaultValue, shown));
	CHECK_EQ(std::get<int64_t>(shown), 3);
	REQUIRE(ConvertScriptFieldValue(ScriptFieldValue(int64_t(45)), info.Fields[1].DefaultValue, shown));
	CHECK_EQ(std::get<double>(shown), 45.0);
	CHECK_FALSE(ConvertScriptFieldValue(ScriptFieldValue(std::string("fast")), info.Fields[0].DefaultValue, shown));
	CHECK_FALSE(ConvertScriptFieldValue(ScriptFieldValue(true), info.Fields[1].DefaultValue, shown));

	Ref<Scene> scene = CreateRef<Scene>();
	Entity walker = AddScripted(*scene, "Walker", "Scripts/Walker.forge");
	ScriptComponent& script = walker.GetComponent<ScriptComponent>();
	script.Fields["walk_speed"] = 10.0;
	script.Fields["turn_speed"] = int64_t(45);
	scene->OnRuntimeStart();
	CHECK_EQ(walker.GetName(), std::string("10 45"));
	scene->OnRuntimeStop();
	CHECK_EQ(ScriptEngine::GetErrorCount(), 0u);
	AssetManager::SetAssetDirectory({});
}

TEST_CASE("ForgeScript reads engine floats as the numbers they were written as")
{
	// The float 0.1 is 0.100000001490116 exactly; scripts see the number its shortest text means.
	CHECK_EQ(Scripting::ForgeScriptNumber(0.1f), 0.1);
	CHECK_EQ(Scripting::ForgeScriptNumber(1.0f / 60.0f), 0.016666668);
	CHECK_EQ(Scripting::ForgeScriptNumber(-2.5f), -2.5);
	CHECK_EQ(Scripting::ForgeScriptNumber(16777216.0f), 16777216.0);
	CHECK(std::isinf(Scripting::ForgeScriptNumber(std::numeric_limits<float>::infinity())));
	CHECK(std::isnan(Scripting::ForgeScriptNumber(std::numeric_limits<float>::quiet_NaN())));
	// Turned back into a float, it is the same float, for every kind of float.
	for (float value : { 0.1f, 1.0f / 3.0f, 3.14159265f, 1e-38f, 1e-45f, 3.4e38f, -123.456f, 0.0f, -0.0f })
		CHECK_EQ(static_cast<float>(Scripting::ForgeScriptNumber(value)), value);

	ScriptEngine::ResetErrorCount();
	MakeForgeProject("ForgeFloats", { { "Scripts/Floats.forge",
		"when created\n"
		"\tset my position to vector(0.1, 0.2, 0.3)\n"
		"end\n"
		"when update with delta\n"
		"\tset my name to \"{my position} {delta} {my position.x is 0.1}\"\n"
		"end\n" } });
	Ref<Scene> scene = CreateRef<Scene>();
	Entity floats = AddScripted(*scene, "Floats", "Scripts/Floats.forge");
	scene->OnRuntimeStart();
	RunFrames(*scene, 1);
	scene->OnRuntimeStop();
	CHECK_EQ(floats.GetName(), std::string("(0.1, 0.2, 0.3) 0.016666668 true"));
	CHECK_EQ(ScriptEngine::GetErrorCount(), 0u);
	AssetManager::SetAssetDirectory({});
}

TEST_CASE("Setting an entity's position keeps its rotation, so a script can move and turn it every frame")
{
	// Starting Bellows, Lesson 2: setting the position rebuilt the rotation from a quaternion, which folds
	// Euler angles, so turning 3 degrees a frame stopped near 90.
	REQUIRE(ScriptEngine::IsInitialized());
	ScriptEngine::ResetErrorCount();
	MakeForgeProject("ForgeMoveAndTurn", {
		{ "Scripts/Cube.forge",
			"set time to 0\n"
			"when update with delta\n"
			"\tadd delta to time\n"
			"\tset my position to vector(0, 1 + sin(time), 0)\n"
			"\tset my rotation to my rotation + vector(0, 3, 0)\n"
			"end\n" } });

	Ref<Scene> scene = CreateRef<Scene>();
	Entity cube = AddScripted(*scene, "Cube", "Scripts/Cube.forge");
	scene->OnRuntimeStart();
	RunFrames(*scene, 50);
	CHECK(glm::degrees(cube.GetTransform().GetRotationEuler().y) == doctest::Approx(150.0f).epsilon(0.001));
	CHECK(cube.GetTransform().GetRotationEuler().x == doctest::Approx(0.0f));
	CHECK(cube.GetTransform().GetRotationEuler().z == doctest::Approx(0.0f));
	scene->OnRuntimeStop();
	CHECK_EQ(ScriptEngine::GetErrorCount(), 0u);

	// Under a moved, turned and scaled parent, the world position lands where it's asked for, and the
	// child's own rotation and scale are untouched.
	Entity parent = scene->CreateEntity("Parent");
	parent.GetTransform().Translation = glm::vec3(5.0f, 0.0f, -2.0f);
	parent.GetTransform().SetRotationEuler(glm::radians(glm::vec3(0.0f, 90.0f, 0.0f)));
	parent.GetTransform().Scale = glm::vec3(2.0f);
	Entity child = scene->CreateEntity("Child");
	REQUIRE(scene->SetParent(child, parent, false));
	child.GetTransform().SetRotationEuler(glm::radians(glm::vec3(10.0f, 120.0f, 0.0f)));
	child.GetTransform().Scale = glm::vec3(0.5f, 1.0f, 3.0f);
	Scripting::SetWorldPosition(Scripting::ScriptEntity(child), glm::vec3(1.0f, 2.0f, 3.0f));
	const glm::vec3 world = scene->GetWorldPosition(child);
	CHECK(world.x == doctest::Approx(1.0f));
	CHECK(world.y == doctest::Approx(2.0f));
	CHECK(world.z == doctest::Approx(3.0f));
	CHECK(glm::degrees(child.GetTransform().GetRotationEuler().y) == doctest::Approx(120.0f));
	CHECK(child.GetTransform().Scale.z == doctest::Approx(3.0f));
	AssetManager::SetAssetDirectory({});
}

TEST_CASE("ForgeScript worker scripts answer an entity's script, and can't use the engine")
{
	// 'start worker' (ForgeScript 1.10.0): the planner adds up what it's told on its own VM (on this thread
	// here, since tests have no Application and so no worker threads), and the entity's script uses the
	// answer. Its engine call is a mistake that names the rule.
	ScriptEngine::ResetErrorCount();
	MakeForgeProject("ForgeWorkers", {
		{ "Scripts/Mayor.forge",
			"set planner to start worker \"Scripts/Planner.forge\"\n"
			"tell planner count with [1, 2, 3, 4]\n"
			"tell planner build\n"
			"when planner says counted with total\n"
			"\tset my position to vector(total, 0, 0)\n"
			"end\n" },
		{ "Scripts/Planner.forge",
			"when count with numbers\n"
			"\tset total to 0\n"
			"\tfor each n in numbers do\n"
			"\t\tadd n to total\n"
			"\tend\n"
			"\treply counted with total\n"
			"end\n"
			"when build\n"
			"\tcreate_entity(\"Town Hall\")\n"
			"end\n" } });

	Ref<Scene> scene = CreateRef<Scene>();
	Entity mayor = AddScripted(*scene, "Mayor", "Scripts/Mayor.forge");
	scene->OnRuntimeStart();
	RunFrames(*scene, 3);
	CHECK_EQ(mayor.GetTransform().Translation.x, doctest::Approx(10.0f));
	bool built = false;
	for (entt::entity handle : scene->GetAllEntitiesWith<TagComponent>())
		built = built || Entity(handle, scene.get()).GetName() == "Town Hall";
	CHECK_FALSE(built);
	CHECK_EQ(ScriptEngine::GetErrorCount(), 1u);
	CHECK(ScriptEngine::GetLastError().find("'create_entity' can't be used in a worker: it's part of the game engine") != std::string::npos);
	scene->OnRuntimeStop();
	AssetManager::SetAssetDirectory({});
}
