#include <doctest/doctest.h>

#include "TestUtilities.h"

#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Core/FileSystem.h"
#include "Bellows/Scene/Entity.h"
#include "Bellows/Scene/SceneSerializer.h"
#include "Bellows/Scripting/ScriptEngine.h"

using namespace Bellows;

namespace {

	// A door whose 'key' setting holds another entity. It names what it reads in a new entity, so a
	// test can see it without reaching into Python.
	constexpr const char* c_DoorScript = R"PY(
import bellows

class Door(bellows.Script):
    key: bellows.Entity = None
    speed: float = 1.0

    def on_create(self):
        bellows.create_entity("Read:" + (self.key.name if self.key else "None"))
)PY";

	std::filesystem::path UseDoorProject(const char* name)
	{
		const std::filesystem::path assets = BellowsTests::GetTestOutputDirectory() / name;
		REQUIRE(FileSystem::WriteTextFile(assets / "Scripts/Door.py", c_DoorScript));
		AssetManager::SetAssetDirectory(assets);
		return assets;
	}

	UUID FieldEntity(Entity entity, const std::string& field)
	{
		return std::get<ScriptFieldEntity>(entity.GetComponent<ScriptComponent>().Fields.at(field)).ID;
	}

	Entity ChildNamed(Entity parent, const std::string& name)
	{
		for (Entity child : parent.GetChildren())
		{
			if (child.GetName() == name)
				return child;
		}
		return {};
	}

}

TEST_CASE("Script class info offers a bellows.Entity annotation as an entity field, none by default")
{
	UseDoorProject("EntityFieldInfo");
	ScriptClassInfo info;
	const bool found = ScriptEngine::GetClassInfo("Scripts/Door.py", "Door", info);
	INFO(ScriptEngine::GetLastError());
	REQUIRE(found);
	REQUIRE(info.Fields.size() == 2);
	CHECK(info.Fields[0].Name == "key");
	REQUIRE(std::holds_alternative<ScriptFieldEntity>(info.Fields[0].DefaultValue));
	CHECK(std::get<ScriptFieldEntity>(info.Fields[0].DefaultValue).ID == 0);
	CHECK(GetScriptFieldType(info.Fields[0].DefaultValue) == ScriptFieldType::Entity);
	CHECK(std::string(ScriptFieldTypeToString(ScriptFieldType::Entity)) == "Entity");
	AssetManager::SetAssetDirectory({});
}

TEST_CASE("A Python script reads its entity field as that entity, or None when unset or deleted")
{
	ScriptEngine::ResetErrorCount();
	UseDoorProject("EntityFieldRead");

	Ref<Scene> scene = CreateRef<Scene>();
	Entity key = scene->CreateEntity("Gold Key");
	Entity gone = scene->CreateEntity("Lost Key");
	Entity set = scene->CreateEntity("Set Door");
	set.AddComponent<ScriptComponent>().ScriptPath = "Scripts/Door.py";
	set.GetComponent<ScriptComponent>().Fields["key"] = ScriptFieldEntity { key.GetUUID() };
	Entity unset = scene->CreateEntity("Unset Door");
	unset.AddComponent<ScriptComponent>().ScriptPath = "Scripts/Door.py";
	Entity cleared = scene->CreateEntity("Cleared Door");
	cleared.AddComponent<ScriptComponent>().ScriptPath = "Scripts/Door.py";
	cleared.GetComponent<ScriptComponent>().Fields["key"] = ScriptFieldEntity {};
	Entity missing = scene->CreateEntity("Missing Door");
	missing.AddComponent<ScriptComponent>().ScriptPath = "Scripts/Door.py";
	missing.GetComponent<ScriptComponent>().Fields["key"] = ScriptFieldEntity { gone.GetUUID() };
	scene->DestroyEntity(gone);

	scene->OnRuntimeStart();
	CHECK(scene->FindEntityByName("Read:Gold Key"));
	int none = 0;
	for (entt::entity handle : scene->GetAllEntitiesWith<TagComponent>())
		none += Entity(handle, scene.get()).GetName() == "Read:None" ? 1 : 0;
	CHECK(none == 3);

	// From outside: 'fields' gives the entity or None, and set_field takes an Entity or None.
	ScriptEngine::SetContextScene(scene.get());
	std::string output;
	REQUIRE(ScriptEngine::ExecuteSource(
		"door = bellows.find_entity('Set Door').get_component('Script')\n"
		"print(door.fields['key'].name, bellows.find_entity('Missing Door').get_component('Script').fields['key'])\n"
		"door.set_field('key', None)\n"
		"print(door.fields['key'])\n"
		"door.set_field('key', bellows.find_entity('Unset Door'))\n"
		"print(door.fields['key'].name)", output));
	INFO(output);
	CHECK(output.find("Gold Key None\nNone\nUnset Door") != std::string::npos);
	CHECK(FieldEntity(set, "key") == unset.GetUUID());

	// An entity of another scene can't be held.
	Ref<Scene> other = CreateRef<Scene>();
	other->CreateEntity("Stranger");
	ScriptEngine::SetContextScene(other.get());
	REQUIRE(ScriptEngine::ExecuteSource("stranger = bellows.find_entity('Stranger')", output));
	ScriptEngine::SetContextScene(scene.get());
	CHECK_FALSE(ScriptEngine::ExecuteSource("door.set_field('key', stranger)", output));
	CHECK(output.find("same scene") != std::string::npos);
	CHECK(FieldEntity(set, "key") == unset.GetUUID());

	scene->OnRuntimeStop();
	ScriptEngine::SetContextScene(nullptr);
	CHECK(ScriptEngine::GetErrorCount() == 0);
	AssetManager::SetAssetDirectory({});
}

TEST_CASE("Entity fields are saved by ID and follow the copy when duplicated, pasted or placed as a prefab")
{
	const std::filesystem::path assets = UseDoorProject("EntityFieldCopies");

	Scene scene;
	Entity outside = scene.CreateEntity("Outside");
	Entity house = scene.CreateEntity("House");
	Entity door = scene.CreateChildEntity(house, "Door");
	Entity key = scene.CreateChildEntity(house, "Key");
	auto& script = door.AddComponent<ScriptComponent>();
	script.ScriptPath = "Scripts/Door.py";
	script.Fields["key"] = ScriptFieldEntity { key.GetUUID() };
	script.Fields["guard"] = ScriptFieldEntity { outside.GetUUID() };
	script.Fields["nobody"] = ScriptFieldEntity {};

	// Saved as {"Type": "Entity", "Value": <id>}; loading keeps the ID.
	const Json saved = SceneSerializer::SerializeEntityTree(house);
	const Json& keyJson = saved[1]["Script"]["Fields"]["key"];
	CHECK(keyJson["Type"] == "Entity");
	CHECK(keyJson["Value"].get<uint64_t>() == static_cast<uint64_t>(key.GetUUID()));

	// Duplicated: the key inside the copy is the copy's key; the guard outside it stays the same.
	Entity houseCopy = scene.DuplicateEntity(house);
	Entity doorCopy = ChildNamed(houseCopy, "Door");
	Entity keyCopy = ChildNamed(houseCopy, "Key");
	REQUIRE(doorCopy);
	REQUIRE(keyCopy);
	CHECK(FieldEntity(doorCopy, "key") == keyCopy.GetUUID());
	CHECK(FieldEntity(doorCopy, "guard") == outside.GetUUID());
	CHECK(FieldEntity(doorCopy, "nobody") == 0);
	CHECK(FieldEntity(door, "key") == key.GetUUID());

	// The door alone keeps its key: the key isn't part of what was copied.
	Entity doorAlone = scene.DuplicateEntity(door);
	CHECK(FieldEntity(doorAlone, "key") == key.GetUUID());

	// Pasted (new IDs): the same rule.
	Entity pasted = SceneSerializer::DeserializeEntityTree(scene, saved, true);
	REQUIRE(pasted);
	CHECK(FieldEntity(ChildNamed(pasted, "Door"), "key") == ChildNamed(pasted, "Key").GetUUID());
	CHECK(FieldEntity(ChildNamed(pasted, "Door"), "guard") == outside.GetUUID());
	CHECK(FieldEntity(ChildNamed(pasted, "Door"), "nobody") == 0);

	// A prefab placed twice: each door holds its own key.
	REQUIRE(SceneSerializer::SavePrefab(house, assets / "Prefabs/House.bprefab"));
	Entity first = SceneSerializer::InstantiatePrefab(scene, "Prefabs/House.bprefab");
	Entity second = SceneSerializer::InstantiatePrefab(scene, "Prefabs/House.bprefab");
	REQUIRE(first);
	REQUIRE(second);
	CHECK(FieldEntity(ChildNamed(first, "Door"), "key") == ChildNamed(first, "Key").GetUUID());
	CHECK(FieldEntity(ChildNamed(second, "Door"), "key") == ChildNamed(second, "Key").GetUUID());
	CHECK(FieldEntity(ChildNamed(first, "Door"), "key") != FieldEntity(ChildNamed(second, "Door"), "key"));

	// The play copy of the scene keeps every ID, so its fields need no change.
	Ref<Scene> source = CreateRef<Scene>();
	Entity a = source->CreateEntity("A");
	Entity b = source->CreateEntity("B");
	a.AddComponent<ScriptComponent>().Fields["other"] = ScriptFieldEntity { b.GetUUID() };
	Ref<Scene> copy = Scene::Copy(source);
	CHECK(FieldEntity(copy->TryGetEntityByUUID(a.GetUUID()), "other") == b.GetUUID());

	// A broken value is skipped, not loaded as some other entity.
	Json broken = saved;
	broken[1]["Script"]["Fields"]["key"]["Value"] = "not an id";
	Entity brokenRoot = SceneSerializer::DeserializeEntityTree(scene, broken, true);
	REQUIRE(brokenRoot);
	CHECK_FALSE(ChildNamed(brokenRoot, "Door").GetComponent<ScriptComponent>().Fields.contains("key"));
	AssetManager::SetAssetDirectory({});
}
