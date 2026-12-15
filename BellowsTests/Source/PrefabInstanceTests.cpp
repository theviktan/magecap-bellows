#include <doctest/doctest.h>

#include "TestUtilities.h"

#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Core/FileSystem.h"
#include "Bellows/Core/Log.h"
#include "Bellows/Scene/Components.h"
#include "Bellows/Scene/Entity.h"
#include "Bellows/Scene/PrefabInstances.h"
#include "Bellows/Scene/SceneSerializer.h"

#include <filesystem>
#include <string>
#include <vector>

using namespace Bellows;

namespace {

	// A project folder of its own for each test, emptied first.
	struct PrefabProject
	{
		std::filesystem::path Assets;

		explicit PrefabProject(const std::string& name)
			: Assets(BellowsTests::GetTestOutputDirectory() / name)
		{
			std::error_code error;
			std::filesystem::remove_all(Assets, error);
			std::filesystem::create_directories(Assets / "Prefabs");
			AssetManager::SetAssetDirectory(Assets);
		}
		~PrefabProject() { AssetManager::SetAssetDirectory({}); }

		std::filesystem::path operator/(const std::string& assetPath) const { return Assets / assetPath; }
	};

	Json ReadJson(const std::filesystem::path& path)
	{
		const std::optional<std::string> text = FileSystem::ReadTextFile(path);
		REQUIRE(text);
		return Json::parse(*text);
	}

	// The scene saved and loaded again, as opening it in the editor would.
	Ref<Scene> Reload(Scene& scene)
	{
		const Json json = SceneSerializer::SerializeToJson(scene);
		Ref<Scene> loaded = CreateRef<Scene>(scene.GetName());
		REQUIRE(SceneSerializer::DeserializeFromJson(*loaded, json));
		return loaded;
	}

	std::string LogSince(uint64_t sequence, LogLevel level)
	{
		std::string text;
		for (const LogMessage& message : Log::GetMessagesSince(sequence))
		{
			if (message.Level == level)
				text += message.Text + "\n";
		}
		return text;
	}

	// A cart: a body with a light on it and a lamp under it.
	Entity MakeCart(Scene& scene)
	{
		Entity cart = scene.CreateEntity("Cart");
		cart.AddComponent<PointLightComponent>().Intensity = 2.0f;
		Entity lamp = scene.CreateChildEntity(cart, "Lamp");
		lamp.GetTransform().Translation = { 0.0f, 2.0f, 0.0f };
		lamp.AddComponent<PointLightComponent>().Intensity = 5.0f;
		scene.CreateChildEntity(cart, "Wheel");
		return cart;
	}

}

TEST_CASE("A placed prefab is saved as one linked entry and shows the prefab's later changes")
{
	PrefabProject project("LinkedPrefabProject");
	Scene source("Source");
	REQUIRE(SceneSerializer::SavePrefab(MakeCart(source), project / "Prefabs/Cart.bprefab"));

	Scene scene("Level");
	Entity copy = SceneSerializer::InstantiatePrefab(scene, "Prefabs/Cart.bprefab");
	REQUIRE(copy);
	CHECK(copy.GetComponent<PrefabComponent>().Linked);
	REQUIRE(copy.GetChildren().size() == 2);
	const UUID lampID = copy.GetChildren()[0].GetUUID();

	// Saved: one entry naming the prefab, and nothing else while nothing differs.
	Json json = SceneSerializer::SerializeToJson(scene);
	CHECK(json["Version"] == SceneSerializer::SceneFormatVersion);
	REQUIRE(json["Entities"].size() == 1);
	const Json& entry = json["Entities"][0];
	CHECK(entry["ID"] == static_cast<uint64_t>(copy.GetUUID()));
	CHECK(entry["Instance"] == Json{ { "Prefab", "Prefabs/Cart.bprefab" } });

	// The prefab changes, saved with the same IDs as saving it from its own tab does; the copy shows it
	// when loaded, and its parts keep their IDs.
	const Json prefabFile = ReadJson(project / "Prefabs/Cart.bprefab");
	Ref<Scene> tab = CreateRef<Scene>("Tab");
	Entity tabRoot = SceneSerializer::DeserializeEntityTree(*tab, prefabFile["Entities"], false);
	tabRoot.GetChildren()[0].GetComponent<PointLightComponent>().Intensity = 9.0f;
	tab->CreateChildEntity(tabRoot, "Flag");
	REQUIRE(SceneSerializer::SavePrefab(tabRoot, project / "Prefabs/Cart.bprefab"));

	Ref<Scene> loaded = Reload(scene);
	Entity again = loaded->TryGetEntityByUUID(copy.GetUUID());
	REQUIRE(again);
	REQUIRE(again.GetChildren().size() == 3);
	CHECK(again.GetChildren()[0].GetUUID() == lampID);
	CHECK(again.GetChildren()[0].GetComponent<PointLightComponent>().Intensity == 9.0f);
	CHECK(again.GetChildren()[2].GetName() == "Flag");
}

TEST_CASE("A linked copy keeps what's changed on it as overrides, through prefab changes")
{
	PrefabProject project("PrefabOverridesProject");
	Scene source("Source");
	REQUIRE(SceneSerializer::SavePrefab(MakeCart(source), project / "Prefabs/Cart.bprefab"));

	Scene scene("Level");
	Entity copy = SceneSerializer::InstantiatePrefab(scene, "Prefabs/Cart.bprefab");
	REQUIRE(copy);
	Entity lamp = copy.GetChildren()[0];
	Entity wheel = copy.GetChildren()[1];
	copy.GetTransform().Translation = { 4.0f, 0.0f, -2.0f };
	copy.GetComponent<TagComponent>().Tag = "Red Cart";
	lamp.GetComponent<PointLightComponent>().Intensity = 1.5f;
	lamp.AddComponent<BoxColliderComponent>();
	copy.RemoveComponent<PointLightComponent>();
	scene.DestroyEntity(wheel);
	Entity cargo = scene.CreateChildEntity(lamp, "Cargo");
	cargo.AddComponent<SphereColliderComponent>().Radius = 0.25f;

	const Json json = SceneSerializer::SerializeToJson(scene);
	REQUIRE(json["Entities"].size() == 1);
	const Json& spec = json["Entities"][0]["Instance"];
	CHECK(spec["Removed"].size() == 1);
	REQUIRE(spec["Added"].size() == 1);
	CHECK(spec["Added"][0]["Name"] == "Cargo");
	CHECK(spec["Added"][0]["Parent"] == static_cast<uint64_t>(lamp.GetUUID()));
	bool removedLight = false, addedCollider = false, renamed = false;
	for (const Json& change : spec["Overrides"])
	{
		removedLight |= change.value("RemoveComponent", std::string()) == "PointLight" && change["Target"].empty();
		addedCollider |= change.value("AddComponent", std::string()) == "BoxCollider";
		renamed |= change.value("Key", std::string()) == "Name" && change["Value"] == "Red Cart";
	}
	CHECK(removedLight);
	CHECK(addedCollider);
	CHECK(renamed);

	// The prefab's lamp gets brighter and its wheel taller: the copy keeps its own lamp light, and its
	// wheel stays removed.
	{
		Ref<Scene> tab = CreateRef<Scene>("Tab");
		Entity root = SceneSerializer::DeserializeEntityTree(*tab, ReadJson(project / "Prefabs/Cart.bprefab")["Entities"], false);
		root.GetChildren()[0].GetComponent<PointLightComponent>().Intensity = 20.0f;
		root.GetChildren()[0].GetComponent<PointLightComponent>().Range = 30.0f;
		REQUIRE(SceneSerializer::SavePrefab(root, project / "Prefabs/Cart.bprefab"));
	}
	Ref<Scene> loaded = CreateRef<Scene>("Loaded");
	REQUIRE(SceneSerializer::DeserializeFromJson(*loaded, json));
	Entity again = loaded->TryGetEntityByUUID(copy.GetUUID());
	REQUIRE(again);
	CHECK(again.GetName() == "Red Cart");
	CHECK(again.GetTransform().Translation == glm::vec3(4.0f, 0.0f, -2.0f));
	CHECK_FALSE(again.HasComponent<PointLightComponent>());
	REQUIRE(again.GetChildren().size() == 1);
	Entity lampAgain = again.GetChildren()[0];
	CHECK(lampAgain.GetUUID() == lamp.GetUUID());
	CHECK(lampAgain.GetComponent<PointLightComponent>().Intensity == 1.5f);
	CHECK(lampAgain.GetComponent<PointLightComponent>().Range == 30.0f);
	CHECK(lampAgain.HasComponent<BoxColliderComponent>());
	REQUIRE(lampAgain.GetChildren().size() == 1);
	CHECK(lampAgain.GetChildren()[0].GetUUID() == cargo.GetUUID());
	CHECK(lampAgain.GetChildren()[0].GetComponent<SphereColliderComponent>().Radius == 0.25f);

	// Saved again unchanged, the entry is the same.
	CHECK(SceneSerializer::SerializeToJson(*loaded)["Entities"] == json["Entities"]);
}

TEST_CASE("Overrides of a part the prefab no longer has are kept and saved again")
{
	PrefabProject project("PrefabKeptProject");
	Scene source("Source");
	REQUIRE(SceneSerializer::SavePrefab(MakeCart(source), project / "Prefabs/Cart.bprefab"));

	Scene scene("Level");
	Entity copy = SceneSerializer::InstantiatePrefab(scene, "Prefabs/Cart.bprefab");
	copy.GetChildren()[0].GetComponent<PointLightComponent>().Intensity = 0.5f;
	const Json json = SceneSerializer::SerializeToJson(scene);

	// The prefab loses its lamp's light.
	{
		Ref<Scene> tab = CreateRef<Scene>("Tab");
		Entity root = SceneSerializer::DeserializeEntityTree(*tab, ReadJson(project / "Prefabs/Cart.bprefab")["Entities"], false);
		root.GetChildren()[0].RemoveComponent<PointLightComponent>();
		REQUIRE(SceneSerializer::SavePrefab(root, project / "Prefabs/Cart.bprefab"));
	}
	Ref<Scene> loaded = CreateRef<Scene>("Loaded");
	REQUIRE(SceneSerializer::DeserializeFromJson(*loaded, json));
	Entity again = loaded->TryGetEntityByUUID(copy.GetUUID());
	CHECK_FALSE(again.GetChildren()[0].HasComponent<PointLightComponent>());
	CHECK_FALSE(again.GetComponent<PrefabComponent>().KeptOverrides.empty());
	const Json resaved = SceneSerializer::SerializeToJson(*loaded);
	bool keptIntensity = false;
	for (const Json& change : resaved["Entities"][0]["Instance"]["Overrides"])
		keptIntensity |= change.value("Key", std::string()) == "Intensity" && change["Value"] == 0.5;
	CHECK(keptIntensity);
}

TEST_CASE("Nested prefabs: a prefab's copies inside another prefab stay linked to their own file")
{
	PrefabProject project("NestedPrefabProject");
	{
		Scene source("Source");
		Entity wheel = source.CreateEntity("Wheel");
		wheel.AddComponent<SphereColliderComponent>().Radius = 0.4f;
		source.CreateChildEntity(wheel, "Hub");
		REQUIRE(SceneSerializer::SavePrefab(wheel, project / "Prefabs/Wheel.bprefab"));
	}
	{
		Scene source("Source");
		Entity car = source.CreateEntity("Car");
		Entity front = SceneSerializer::InstantiatePrefab(source, "Prefabs/Wheel.bprefab", car);
		Entity back = SceneSerializer::InstantiatePrefab(source, "Prefabs/Wheel.bprefab", car);
		REQUIRE(front);
		REQUIRE(back);
		front.GetTransform().Translation.z = 1.0f;
		back.GetTransform().Translation.z = -1.0f;
		back.GetComponent<SphereColliderComponent>().Radius = 0.6f;
		REQUIRE(SceneSerializer::SavePrefab(car, project / "Prefabs/Car.bprefab"));
	}
	// The car file holds the wheels as entries, not copies of their entities.
	const Json carFile = ReadJson(project / "Prefabs/Car.bprefab");
	REQUIRE(carFile["Entities"].size() == 3);
	CHECK(carFile["Entities"][1]["Instance"]["Prefab"] == "Prefabs/Wheel.bprefab");

	Scene scene("Level");
	Entity car = SceneSerializer::InstantiatePrefab(scene, "Prefabs/Car.bprefab");
	REQUIRE(car);
	REQUIRE(car.GetChildren().size() == 2);
	Entity front = car.GetChildren()[0];
	Entity back = car.GetChildren()[1];
	CHECK(front.GetComponent<PrefabComponent>().Linked);
	CHECK(front.GetComponent<PrefabComponent>().PrefabPath == "Prefabs/Wheel.bprefab");
	CHECK(back.GetComponent<SphereColliderComponent>().Radius == 0.6f);
	CHECK(front.GetChildren().size() == 1);
	// The scene changes the front wheel's hub.
	front.GetChildren()[0].GetTransform().Scale = glm::vec3(2.0f);
	const UUID hubID = front.GetChildren()[0].GetUUID();

	const Json json = SceneSerializer::SerializeToJson(scene);
	REQUIRE(json["Entities"].size() == 1);
	const Json& changes = json["Entities"][0]["Instance"]["Overrides"];
	REQUIRE(changes.size() == 1);
	CHECK(changes[0]["Target"].size() == 2);

	// The wheel prefab changes: both wheels in the scene show it, the back keeps the car's radius, and
	// the front hub keeps the scene's scale.
	{
		Ref<Scene> tab = CreateRef<Scene>("Tab");
		Entity root = SceneSerializer::DeserializeEntityTree(*tab, ReadJson(project / "Prefabs/Wheel.bprefab")["Entities"], false);
		root.GetComponent<SphereColliderComponent>().Radius = 0.45f;
		tab->CreateChildEntity(root, "Bolt");
		REQUIRE(SceneSerializer::SavePrefab(root, project / "Prefabs/Wheel.bprefab"));
	}
	Ref<Scene> loaded = CreateRef<Scene>("Loaded");
	REQUIRE(SceneSerializer::DeserializeFromJson(*loaded, json));
	Entity carAgain = loaded->TryGetEntityByUUID(car.GetUUID());
	REQUIRE(carAgain);
	Entity frontAgain = carAgain.GetChildren()[0];
	Entity backAgain = carAgain.GetChildren()[1];
	CHECK(frontAgain.GetComponent<SphereColliderComponent>().Radius == 0.45f);
	CHECK(backAgain.GetComponent<SphereColliderComponent>().Radius == 0.6f);
	REQUIRE(frontAgain.GetChildren().size() == 2);
	CHECK(frontAgain.GetChildren()[0].GetUUID() == hubID);
	CHECK(frontAgain.GetChildren()[0].GetTransform().Scale == glm::vec3(2.0f));
	CHECK(frontAgain.GetChildren()[1].GetName() == "Bolt");
	CHECK(backAgain.GetChildren()[0].GetTransform().Scale == glm::vec3(1.0f));
	CHECK(SceneSerializer::SerializeToJson(*loaded)["Entities"] == json["Entities"]);

	// A wheel copied out of the car stays linked to the wheel, keeping how it looked.
	const Json copied = SceneSerializer::SerializeEntityTree(frontAgain);
	REQUIRE(copied.size() == 1);
	CHECK(copied[0]["Instance"]["Prefab"] == "Prefabs/Wheel.bprefab");
	Entity pasted = SceneSerializer::DeserializeEntityTree(*loaded, copied, true);
	REQUIRE(pasted);
	CHECK(pasted.GetComponent<PrefabComponent>().Linked);
	REQUIRE(pasted.GetChildren().size() == 2);
	CHECK(pasted.GetChildren()[0].GetTransform().Scale == glm::vec3(2.0f));
	CHECK(pasted.GetChildren()[0].GetUUID() != hubID);
}

TEST_CASE("Variants follow their base and keep their own changes")
{
	PrefabProject project("PrefabVariantProject");
	Scene source("Source");
	REQUIRE(SceneSerializer::SavePrefab(MakeCart(source), project / "Prefabs/Cart.bprefab"));

	// A variant made from a linked copy: a dimmer body light and a crate on top.
	{
		Scene tab("Tab");
		Entity copy = SceneSerializer::InstantiatePrefab(tab, "Prefabs/Cart.bprefab");
		copy.GetComponent<PointLightComponent>().Intensity = 0.25f;
		Entity crate = tab.CreateChildEntity(copy.GetChildren()[0], "Crate");
		crate.AddComponent<BoxColliderComponent>();
		REQUIRE(SceneSerializer::SavePrefabVariant(copy, project / "Prefabs/Cart Loaded.bprefab"));
	}
	const Json variantFile = ReadJson(project / "Prefabs/Cart Loaded.bprefab");
	CHECK(variantFile["Base"] == "Prefabs/Cart.bprefab");
	CHECK_FALSE(variantFile.contains("Entities"));
	REQUIRE(variantFile["Added"].size() == 1);

	// The base's lamp changes; the variant shows it, with its own changes on top.
	{
		Ref<Scene> tab = CreateRef<Scene>("Tab");
		Entity root = SceneSerializer::DeserializeEntityTree(*tab, ReadJson(project / "Prefabs/Cart.bprefab")["Entities"], false);
		root.GetChildren()[0].GetTransform().Translation.y = 3.0f;
		root.GetComponent<PointLightComponent>().Range = 12.0f;
		REQUIRE(SceneSerializer::SavePrefab(root, project / "Prefabs/Cart.bprefab"));
	}
	Scene scene("Level");
	Entity loaded = SceneSerializer::InstantiatePrefab(scene, "Prefabs/Cart Loaded.bprefab");
	REQUIRE(loaded);
	CHECK(loaded.GetComponent<PointLightComponent>().Intensity == 0.25f);
	CHECK(loaded.GetComponent<PointLightComponent>().Range == 12.0f);
	REQUIRE(loaded.GetChildren().size() == 2);
	Entity lamp = loaded.GetChildren()[0];
	CHECK(lamp.GetTransform().Translation.y == 3.0f);
	REQUIRE(lamp.GetChildren().size() == 1);
	CHECK(lamp.GetChildren()[0].GetName() == "Crate");
	CHECK(lamp.GetChildren()[0].HasComponent<BoxColliderComponent>());

	// A copy of the variant in a scene is saved against the variant, and loads the same.
	lamp.GetChildren()[0].GetTransform().Translation.x = 0.5f;
	Ref<Scene> again = Reload(scene);
	Entity copyAgain = again->TryGetEntityByUUID(loaded.GetUUID());
	REQUIRE(copyAgain);
	CHECK(copyAgain.GetComponent<PrefabComponent>().PrefabPath == "Prefabs/Cart Loaded.bprefab");
	CHECK(copyAgain.GetChildren()[0].GetChildren()[0].GetTransform().Translation.x == 0.5f);
	CHECK(copyAgain.GetChildren()[0].GetChildren()[0].GetUUID() == lamp.GetChildren()[0].GetUUID());
}

TEST_CASE("A prefab that would contain itself is refused when saved and stops expanding when loaded")
{
	PrefabProject project("PrefabLoopProject");
	{
		Scene source("Source");
		REQUIRE(SceneSerializer::SavePrefab(source.CreateEntity("Box"), project / "Prefabs/Box.bprefab"));
	}
	{
		Scene source("Source");
		Entity crate = source.CreateEntity("Crate");
		REQUIRE(SceneSerializer::InstantiatePrefab(source, "Prefabs/Box.bprefab", crate));
		REQUIRE(SceneSerializer::SavePrefab(crate, project / "Prefabs/Crate.bprefab"));
	}
	// Saving the box with a crate (which holds a box) inside it is refused, with the loop named.
	{
		Ref<Scene> tab = CreateRef<Scene>("Tab");
		Entity box = SceneSerializer::DeserializeEntityTree(*tab, ReadJson(project / "Prefabs/Box.bprefab")["Entities"], false);
		REQUIRE(SceneSerializer::InstantiatePrefab(*tab, "Prefabs/Crate.bprefab", box));
		const uint64_t before = Log::GetLatestSequence();
		CHECK_FALSE(SceneSerializer::SavePrefab(box, project / "Prefabs/Box.bprefab"));
		CHECK(LogSince(before, LogLevel::Error).find("Prefabs/Box.bprefab → Prefabs/Crate.bprefab → Prefabs/Box.bprefab") != std::string::npos);
	}
	// A file made that way by hand loads, expanding no deeper than the loop.
	Json box = ReadJson(project / "Prefabs/Box.bprefab");
	const uint64_t boxID = box["Entities"][0]["ID"];
	box["Entities"].push_back({ { "ID", 77 }, { "Parent", boxID }, { "Instance", { { "Prefab", "Prefabs/Crate.bprefab" } } } });
	REQUIRE(FileSystem::WriteTextFile(project / "Prefabs/Box.bprefab", box.dump()));
	const uint64_t before = Log::GetLatestSequence();
	Scene scene("Level");
	Entity placed = SceneSerializer::InstantiatePrefab(scene, "Prefabs/Box.bprefab");
	REQUIRE(placed);
	CHECK(LogSince(before, LogLevel::Error).find("contains itself") != std::string::npos);
	CHECK(scene.GetEntityCount() <= 4);
}

TEST_CASE("A copy of a missing prefab keeps its entry and is saved back unchanged")
{
	PrefabProject project("MissingPrefabProject");
	const Json json = Json::parse(R"({ "Scene": "Level", "Version": 2, "Entities": [
		{ "ID": 500, "Name": "Old Tower", "Parent": 0, "Instance": { "Prefab": "Prefabs/Gone.bprefab",
			"Overrides": [ { "Target": [], "Component": "Transform", "Key": "Translation", "Value": [ 1.0, 2.0, 3.0 ] },
				{ "Target": [ 9 ], "Component": "PointLight", "Key": "Intensity", "Value": 4.0 } ],
			"Removed": [ [ 12 ] ] } },
		{ "ID": 501, "Name": "Sign", "Parent": 500 } ] })");
	const uint64_t before = Log::GetLatestSequence();
	Scene scene("Level");
	REQUIRE(SceneSerializer::DeserializeFromJson(scene, json));
	CHECK(LogSince(before, LogLevel::Error).find("Prefabs/Gone.bprefab") != std::string::npos);
	Entity tower = scene.TryGetEntityByUUID(UUID(500));
	REQUIRE(tower);
	CHECK(tower.GetName() == "Old Tower");
	CHECK(tower.GetTransform().Translation == glm::vec3(1.0f, 2.0f, 3.0f));
	CHECK_FALSE(tower.GetComponent<PrefabComponent>().Unexpanded.empty());
	REQUIRE(tower.GetChildren().size() == 1);

	const Json saved = SceneSerializer::SerializeToJson(scene);
	REQUIRE(saved["Entities"].size() == 2);
	CHECK(saved["Entities"][0]["Instance"] == json["Entities"][0]["Instance"]);
	CHECK(saved["Entities"][1]["Name"] == "Sign");
}

TEST_CASE("Prefab copies from older scenes stay copies, saved whole")
{
	PrefabProject project("OldPrefabCopiesProject");
	Scene source("Source");
	REQUIRE(SceneSerializer::SavePrefab(MakeCart(source), project / "Prefabs/Cart.bprefab"));
	const Json json = Json::parse(R"({ "Scene": "Old", "Version": 1, "Entities": [
		{ "ID": 10, "Name": "Cart", "Parent": 0, "Prefab": { "Prefab": "Prefabs/Cart.bprefab" } },
		{ "ID": 11, "Name": "Lamp", "Parent": 10 } ] })");
	Scene scene("Old");
	REQUIRE(SceneSerializer::DeserializeFromJson(scene, json));
	Entity cart = scene.TryGetEntityByUUID(UUID(10));
	REQUIRE(cart);
	CHECK(cart.GetComponent<PrefabComponent>().PrefabPath == "Prefabs/Cart.bprefab");
	CHECK_FALSE(cart.GetComponent<PrefabComponent>().Linked);
	REQUIRE(cart.GetChildren().size() == 1);

	const Json saved = SceneSerializer::SerializeToJson(scene);
	REQUIRE(saved["Entities"].size() == 2);
	CHECK_FALSE(saved["Entities"][0].contains("Instance"));
	CHECK(saved["Entities"][0]["Prefab"] == Json{ { "Prefab", "Prefabs/Cart.bprefab" } });
}

TEST_CASE("Duplicating a linked copy keeps it linked, with its overrides, and references follow it")
{
	PrefabProject project("DuplicatePrefabProject");
	Scene source("Source");
	REQUIRE(SceneSerializer::SavePrefab(MakeCart(source), project / "Prefabs/Cart.bprefab"));

	Scene scene("Level");
	Entity copy = SceneSerializer::InstantiatePrefab(scene, "Prefabs/Cart.bprefab");
	Entity lamp = copy.GetChildren()[0];
	lamp.GetComponent<PointLightComponent>().Intensity = 7.0f;
	// The cart's own body light aims a beam at its lamp.
	copy.AddComponent<BeamComponent>().Target = lamp.GetUUID();

	const Json tree = SceneSerializer::SerializeEntityTree(copy);
	REQUIRE(tree.size() == 1);
	Entity twin = SceneSerializer::DeserializeEntityTree(scene, tree, true);
	REQUIRE(twin);
	CHECK(twin.GetUUID() != copy.GetUUID());
	CHECK(twin.GetComponent<PrefabComponent>().Linked);
	REQUIRE(twin.GetChildren().size() == 2);
	Entity twinLamp = twin.GetChildren()[0];
	CHECK(twinLamp.GetUUID() != lamp.GetUUID());
	CHECK(twinLamp.GetComponent<PointLightComponent>().Intensity == 7.0f);
	CHECK(twin.GetComponent<BeamComponent>().Target == twinLamp.GetUUID());
	CHECK(copy.GetComponent<BeamComponent>().Target == lamp.GetUUID());

	// Both save as linked entries; the twin's lamp is still a part, not something added.
	const Json json = SceneSerializer::SerializeToJson(scene);
	REQUIRE(json["Entities"].size() == 2);
	CHECK_FALSE(json["Entities"][1]["Instance"].contains("Added"));
	CHECK_FALSE(json["Entities"][1]["Instance"].contains("Removed"));
}

TEST_CASE("Parts of a linked copy get the same IDs from the copy's ID and their path")
{
	CHECK(PrefabInstances::PartID(42, {}) == 42u);
	CHECK(PrefabInstances::PartID(42, { 7 }) != 7u);
	CHECK(PrefabInstances::PartID(42, { 7, 9 }) == PrefabInstances::PartID(PrefabInstances::PartID(42, { 7 }), { 9 }));
	CHECK(PrefabInstances::PartID(42, { 7, 9 }) != PrefabInstances::PartID(42, { 9, 7 }));
	CHECK(PrefabInstances::PartID(43, { 7 }) != PrefabInstances::PartID(42, { 7 }));
}

TEST_CASE("A copy's overrides are listed, and each can be reverted, keeping where the copy was placed")
{
	PrefabProject project("PrefabRevertProject");
	Scene source("Source");
	REQUIRE(SceneSerializer::SavePrefab(MakeCart(source), project / "Prefabs/Cart.bprefab"));

	Scene scene("Level");
	Entity group = scene.CreateEntity("Street");
	scene.CreateChildEntity(group, "Before");
	Entity copy = SceneSerializer::InstantiatePrefab(scene, "Prefabs/Cart.bprefab", group);
	scene.CreateChildEntity(group, "After");
	copy.GetTransform().Translation = { 3.0f, 0.0f, 0.0f };
	copy.GetComponent<TagComponent>().Tag = "Cart 2";
	Entity lamp = copy.GetChildren()[0];
	lamp.GetComponent<PointLightComponent>().Intensity = 1.0f;
	scene.CreateChildEntity(lamp, "Sticker");
	scene.DestroyEntity(copy.GetChildren()[1]);

	// Placement (name, position) isn't listed; the light, the added sticker and the removed wheel are.
	const UUID copyID = copy.GetUUID();
	std::vector<PrefabInstances::Override> list = PrefabInstances::ListOverrides(copy);
	REQUIRE(list.size() == 3);
	CHECK(list[0].Type == PrefabInstances::Override::Kind::Changed);
	CHECK(list[0].Entity == "Lamp");
	CHECK(list[0].What == "PointLight > Intensity");
	CHECK(list[0].Target == lamp.GetUUID());
	CHECK(list[1].Type == PrefabInstances::Override::Kind::Added);
	CHECK(list[1].Entity == "Sticker");
	CHECK(list[2].Type == PrefabInstances::Override::Kind::Removed);
	CHECK(list[2].Entity == "Wheel");

	// Bringing the wheel back keeps the rest, and the copy stays in its place among its siblings.
	Entity again = PrefabInstances::RevertOverride(copy, list[2]);
	REQUIRE(again);
	CHECK(again.GetUUID() == copyID);
	CHECK(group.GetChildren()[1] == again);
	REQUIRE(again.GetChildren().size() == 2);
	CHECK(again.GetChildren()[1].GetName() == "Wheel");
	CHECK(again.GetChildren()[0].GetComponent<PointLightComponent>().Intensity == 1.0f);
	CHECK(again.GetChildren()[0].GetChildren().size() == 1);

	// Revert All: the prefab's own lamp, no sticker, but still named and placed as it was.
	Entity reverted = PrefabInstances::RevertAll(again);
	REQUIRE(reverted);
	CHECK(reverted.GetName() == "Cart 2");
	CHECK(reverted.GetTransform().Translation == glm::vec3(3.0f, 0.0f, 0.0f));
	CHECK(reverted.GetChildren()[0].GetComponent<PointLightComponent>().Intensity == 5.0f);
	CHECK(reverted.GetChildren()[0].GetChildren().empty());
	CHECK(PrefabInstances::ListOverrides(reverted).empty());
	CHECK(group.GetChildren()[1] == reverted);
}

TEST_CASE("Apply to Prefab writes a copy into its prefab under the prefab's own IDs")
{
	PrefabProject project("PrefabApplyProject");
	Scene source("Source");
	REQUIRE(SceneSerializer::SavePrefab(MakeCart(source), project / "Prefabs/Cart.bprefab"));
	const Json before = ReadJson(project / "Prefabs/Cart.bprefab");

	Scene scene("Level");
	Entity copy = SceneSerializer::InstantiatePrefab(scene, "Prefabs/Cart.bprefab");
	Entity other = SceneSerializer::InstantiatePrefab(scene, "Prefabs/Cart.bprefab");
	copy.GetTransform().Translation = { 8.0f, 0.0f, 1.0f };
	copy.GetChildren()[0].GetComponent<PointLightComponent>().Intensity = 3.0f;
	Entity basket = scene.CreateChildEntity(copy, "Basket");
	Entity spotlight = scene.CreateEntity("Spotlight");
	spotlight.AddComponent<BeamComponent>().Target = basket.GetUUID();
	std::string error;
	REQUIRE(PrefabInstances::ApplyToPrefab(copy, error));
	// The basket is the prefab's now, with a part's ID; the spotlight still aims at it.
	REQUIRE(copy.GetChildren().size() == 3);
	CHECK(copy.GetChildren()[2].GetName() == "Basket");
	CHECK(spotlight.GetComponent<BeamComponent>().Target == copy.GetChildren()[2].GetUUID());
	CHECK(PrefabInstances::ListOverrides(copy).empty());

	// The file keeps its IDs and its root's place; the lamp and the new basket are in it.
	const Json after = ReadJson(project / "Prefabs/Cart.bprefab");
	REQUIRE(after["Entities"].size() == 4);
	CHECK(after["Entities"][0]["ID"] == before["Entities"][0]["ID"]);
	CHECK(after["Entities"][1]["ID"] == before["Entities"][1]["ID"]);
	CHECK(after["Entities"][0]["Transform"]["Translation"] == Json::array({ 0.0, 0.0, 0.0 }));
	CHECK(after["Entities"][1]["PointLight"]["Intensity"] == 3.0);

	// Both copies show it once the scene loads again; the applied one has nothing left to list.
	Ref<Scene> loaded = Reload(scene);
	Entity copyAgain = loaded->TryGetEntityByUUID(copy.GetUUID());
	Entity otherAgain = loaded->TryGetEntityByUUID(other.GetUUID());
	CHECK(PrefabInstances::ListOverrides(copyAgain).empty());
	CHECK(copyAgain.GetTransform().Translation == glm::vec3(8.0f, 0.0f, 1.0f));
	REQUIRE(otherAgain.GetChildren().size() == 3);
	CHECK(otherAgain.GetChildren()[0].GetComponent<PointLightComponent>().Intensity == 3.0f);
	CHECK(otherAgain.GetChildren()[2].GetName() == "Basket");
	CHECK(otherAgain.GetTransform().Translation == glm::vec3(0.0f));
}

TEST_CASE("Apply to Prefab on a copy of a variant writes the variant, not its base")
{
	PrefabProject project("PrefabApplyVariantProject");
	Scene source("Source");
	REQUIRE(SceneSerializer::SavePrefab(MakeCart(source), project / "Prefabs/Cart.bprefab"));
	std::string error;
	REQUIRE(PrefabInstances::CreateVariant("Prefabs/Cart.bprefab", "Prefabs/Cart Blue.bprefab", error));
	CHECK_FALSE(PrefabInstances::CreateVariant("Prefabs/Cart.bprefab", "Prefabs/Cart Blue.bprefab", error));
	CHECK(error.find("already exists") != std::string::npos);
	const std::string baseBefore = *FileSystem::ReadTextFile(project / "Prefabs/Cart.bprefab");

	Scene scene("Level");
	Entity copy = SceneSerializer::InstantiatePrefab(scene, "Prefabs/Cart Blue.bprefab");
	REQUIRE(copy);
	copy.GetTransform().Translation = { 2.0f, 0.0f, 0.0f };
	copy.GetComponent<PointLightComponent>().Intensity = 0.75f;
	scene.CreateChildEntity(copy, "Flag");
	REQUIRE(PrefabInstances::ApplyToPrefab(copy, error));
	CHECK(*FileSystem::ReadTextFile(project / "Prefabs/Cart.bprefab") == baseBefore);

	const Json variant = ReadJson(project / "Prefabs/Cart Blue.bprefab");
	CHECK(variant["Base"] == "Prefabs/Cart.bprefab");
	REQUIRE(variant["Overrides"].size() == 1);
	CHECK(variant["Overrides"][0]["Key"] == "Intensity");
	REQUIRE(variant["Added"].size() == 1);

	// Applied again with the flag kept, the flag keeps its ID in the variant.
	Ref<Scene> loaded = Reload(scene);
	Entity copyAgain = loaded->TryGetEntityByUUID(copy.GetUUID());
	CHECK(PrefabInstances::ListOverrides(copyAgain).empty());
	copyAgain.GetComponent<PointLightComponent>().Range = 4.0f;
	REQUIRE(PrefabInstances::ApplyToPrefab(copyAgain, error));
	const Json again = ReadJson(project / "Prefabs/Cart Blue.bprefab");
	REQUIRE(again["Added"].size() == 1);
	CHECK(again["Added"][0]["ID"] == variant["Added"][0]["ID"]);
	CHECK(again["Overrides"].size() == 2);
}

TEST_CASE("Linking a plain copy matches its entities by name and keeps references to them")
{
	PrefabProject project("PrefabLinkProject");
	Scene source("Source");
	REQUIRE(SceneSerializer::SavePrefab(MakeCart(source), project / "Prefabs/Cart.bprefab"));

	// A copy as an older scene has it: plain entities with their own IDs, one of them changed.
	const Json json = Json::parse(R"({ "Scene": "Old", "Version": 1, "Entities": [
		{ "ID": 10, "Name": "Cart", "Parent": 0, "Prefab": { "Prefab": "Prefabs/Cart.bprefab" },
			"Transform": { "Translation": [5, 0, 0] }, "PointLight": { "Intensity": 2.0 } },
		{ "ID": 11, "Name": "Lamp", "Parent": 10, "Transform": { "Translation": [0, 2, 0] }, "PointLight": { "Intensity": 6.0 } },
		{ "ID": 12, "Name": "Wheel", "Parent": 10 },
		{ "ID": 13, "Name": "Spare", "Parent": 10 },
		{ "ID": 20, "Name": "Spotlight", "Parent": 0, "Beam": { "Target": 11 } } ] })");
	Scene scene("Old");
	REQUIRE(SceneSerializer::DeserializeFromJson(scene, json));
	std::string error;
	Entity linked = PrefabInstances::Link(scene.TryGetEntityByUUID(UUID(10)), "Prefabs/Cart.bprefab", error);
	REQUIRE(linked);
	CHECK(linked.GetUUID() == UUID(10));
	CHECK(linked.GetComponent<PrefabComponent>().Linked);
	CHECK(linked.GetTransform().Translation == glm::vec3(5.0f, 0.0f, 0.0f));
	REQUIRE(linked.GetChildren().size() == 3);
	Entity lamp = linked.GetChildren()[0];
	CHECK(lamp.GetName() == "Lamp");
	CHECK(lamp.GetUUID() != UUID(11));
	CHECK(lamp.GetComponent<PointLightComponent>().Intensity == 6.0f);
	CHECK(scene.TryGetEntityByUUID(UUID(20)).GetComponent<BeamComponent>().Target == lamp.GetUUID());

	std::vector<PrefabInstances::Override> list = PrefabInstances::ListOverrides(linked);
	REQUIRE(list.size() == 2);
	CHECK(list[0].What == "PointLight > Intensity");
	CHECK(list[1].Type == PrefabInstances::Override::Kind::Added);
	CHECK(list[1].Entity == "Spare");

	// Saved, the copy is one entry, and the spotlight still aims at the lamp after loading.
	Ref<Scene> loaded = Reload(scene);
	Entity lampAgain = loaded->TryGetEntityByUUID(lamp.GetUUID());
	REQUIRE(lampAgain);
	CHECK(loaded->TryGetEntityByUUID(UUID(20)).GetComponent<BeamComponent>().Target == lamp.GetUUID());
}

TEST_CASE("An entity saved as a prefab can be linked to it in place, with the copies under it nested")
{
	PrefabProject project("PrefabSaveLinkProject");
	Scene scene("Level");
	{
		Scene source("Source");
		REQUIRE(SceneSerializer::SavePrefab(source.CreateEntity("Wheel"), project / "Prefabs/Wheel.bprefab"));
	}
	Entity car = scene.CreateEntity("Car");
	Entity body = scene.CreateChildEntity(car, "Body");
	Entity wheel = SceneSerializer::InstantiatePrefab(scene, "Prefabs/Wheel.bprefab", car);
	REQUIRE(SceneSerializer::SavePrefab(car, project / "Prefabs/Car.bprefab"));
	const UUID bodyID = body.GetUUID(), wheelID = wheel.GetUUID();

	std::string error;
	Entity linked = PrefabInstances::Link(car, "Prefabs/Car.bprefab", error);
	REQUIRE(linked);
	CHECK(PrefabInstances::ListOverrides(linked).empty());
	REQUIRE(linked.GetChildren().size() == 2);
	CHECK(linked.GetChildren()[0].GetName() == "Body");
	CHECK(linked.GetChildren()[0].GetUUID() != bodyID);
	CHECK(linked.GetChildren()[1].GetComponent<PrefabComponent>().PrefabPath == "Prefabs/Wheel.bprefab");
	CHECK(linked.GetChildren()[1].GetUUID() != wheelID);
	const Json saved = SceneSerializer::SerializeToJson(scene);
	REQUIRE(saved["Entities"].size() == 1);
	CHECK(saved["Entities"][0]["Instance"] == Json{ { "Prefab", "Prefabs/Car.bprefab" } });
}

TEST_CASE("Unlinking a copy keeps how it looks and saves it whole")
{
	PrefabProject project("PrefabUnlinkProject");
	Scene source("Source");
	REQUIRE(SceneSerializer::SavePrefab(MakeCart(source), project / "Prefabs/Cart.bprefab"));
	Scene scene("Level");
	Entity copy = SceneSerializer::InstantiatePrefab(scene, "Prefabs/Cart.bprefab");
	copy.GetChildren()[0].GetComponent<PointLightComponent>().Intensity = 0.5f;
	PrefabInstances::Unlink(copy);
	CHECK_FALSE(copy.GetComponent<PrefabComponent>().Linked);
	CHECK(PrefabInstances::FindCopy(copy.GetChildren()[0]) == Entity());
	const Json saved = SceneSerializer::SerializeToJson(scene);
	REQUIRE(saved["Entities"].size() == 3);
	CHECK_FALSE(saved["Entities"][0].contains("Instance"));
	CHECK(saved["Entities"][1]["PointLight"]["Intensity"] == 0.5);
}
