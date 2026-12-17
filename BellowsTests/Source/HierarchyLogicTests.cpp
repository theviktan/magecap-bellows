#include <doctest/doctest.h>

#include "HierarchyLogic.h"

#include "Bellows/Scene/Entity.h"
#include "Bellows/Scene/Scene.h"

#include <string>
#include <vector>

using namespace Bellows;

TEST_CASE("Hierarchy search: words, tag:, has: and group:")
{
	using namespace HierarchyLogic;
	const Filter filter = ParseFilter("  Crate tag:Heavy has:physics has:wings group:docks ");
	CHECK(filter.Words == std::vector<std::string>{ "crate" });
	CHECK(filter.Tags == std::vector<std::string>{ "heavy" });
	CHECK(filter.Has == std::vector<std::string>{ "physics" });
	CHECK(filter.Unknown == std::vector<std::string>{ "wings" });
	CHECK(filter.Groups == std::vector<std::string>{ "docks" });
	CHECK(filter.IsActive());
	CHECK_FALSE(ParseFilter("   ").IsActive());
	CHECK(ParseFilter("tag:").Words == std::vector<std::string>{ "tag:" });

	Scene scene("Search");
	const UUID docks = scene.CreateGroup("Docks").ID;
	Entity crate = scene.CreateEntity("Big Crate");
	crate.AddComponent<RigidBodyComponent>();
	crate.GetComponent<TagComponent>().Tags = { "heavy" };
	scene.SetEntityGroup(crate, docks);
	Entity lid = scene.CreateChildEntity(crate, "Lid");
	Entity lamp = scene.CreateEntity("Lamp");
	lamp.AddComponent<PointLightComponent>();

	CHECK(Matches(scene, crate, ParseFilter("crate tag:HEAVY has:physics group:Docks")));
	CHECK_FALSE(Matches(scene, crate, ParseFilter("crate has:light")));
	CHECK(Matches(scene, lid, ParseFilter("group:docks")));
	CHECK_FALSE(Matches(scene, lamp, ParseFilter("group:docks")));
	CHECK(Matches(scene, lamp, ParseFilter("has:light lam")));
	CHECK(Matches(scene, crate, ParseFilter("has:tag")));
	CHECK_FALSE(Matches(scene, lamp, ParseFilter("has:tag")));

	Entity comet = scene.CreateEntity("Comet");
	comet.AddComponent<TrailComponent>();
	CHECK(ParseFilter("has:trail").Unknown.empty());
	CHECK(Matches(scene, comet, ParseFilter("has:trail")));
	CHECK_FALSE(Matches(scene, lamp, ParseFilter("has:trail")));
	Entity laser = scene.CreateEntity("Laser");
	laser.AddComponent<BeamComponent>();
	CHECK(ParseFilter("has:beam").Unknown.empty());
	CHECK(Matches(scene, laser, ParseFilter("has:beam")));
	CHECK_FALSE(Matches(scene, comet, ParseFilter("has:beam")));
	Entity shockwave = scene.CreateEntity("Shockwave");
	shockwave.AddComponent<EffectShapeComponent>();
	CHECK(ParseFilter("has:effectshape").Unknown.empty());
	CHECK(Matches(scene, shockwave, ParseFilter("has:effectshape")));
	CHECK_FALSE(Matches(scene, laser, ParseFilter("has:effectshape")));
	Entity hero = scene.CreateEntity("Hero");
	hero.AddComponent<SpriteRendererComponent>();
	CHECK(ParseFilter("has:sprite").Unknown.empty());
	CHECK(Matches(scene, hero, ParseFilter("has:sprite")));
	CHECK_FALSE(Matches(scene, shockwave, ParseFilter("has:sprite")));
	Entity level = scene.CreateEntity("Level");
	level.AddComponent<TileMapComponent>();
	CHECK(ParseFilter("has:tilemap").Unknown.empty());
	CHECK(Matches(scene, level, ParseFilter("has:tilemap")));
	CHECK_FALSE(Matches(scene, hero, ParseFilter("has:tilemap")));
	// has:path finds every part of paths; has:effect an Effect and an effect's layers.
	Entity rail = scene.CreateEntity("Rail");
	rail.AddComponent<PathComponent>();
	Entity cart = scene.CreateEntity("Cart");
	cart.AddComponent<PathFollowerComponent>();
	Entity road = scene.CreateEntity("Road");
	road.AddComponent<PathMeshComponent>();
	Entity trees = scene.CreateEntity("Trees");
	trees.AddComponent<PathSpawnerComponent>();
	CHECK(ParseFilter("has:path").Unknown.empty());
	for (Entity part : { rail, cart, road, trees })
		CHECK(Matches(scene, part, ParseFilter("has:path")));
	CHECK_FALSE(Matches(scene, level, ParseFilter("has:path")));
	Entity boom = scene.CreateEntity("Boom");
	boom.AddComponent<EffectComponent>();
	Entity sparks = scene.CreateEntity("Sparks");
	sparks.AddComponent<EffectLayerComponent>();
	CHECK(ParseFilter("has:effect").Unknown.empty());
	CHECK(Matches(scene, boom, ParseFilter("has:effect")));
	CHECK(Matches(scene, sparks, ParseFilter("has:effect")));
	CHECK_FALSE(Matches(scene, shockwave, ParseFilter("has:effect")));
	CHECK_FALSE(Matches(scene, boom, ParseFilter("has:effectshape")));
	// has:animation finds sprite animation as well as 3D.
	CHECK_FALSE(Matches(scene, hero, ParseFilter("has:animation")));
	hero.AddComponent<SpriteAnimatorComponent>();
	CHECK(Matches(scene, hero, ParseFilter("has:animation")));
}

TEST_CASE("Entities are classified for the By type view, the first kind that fits winning")
{
	using namespace HierarchyLogic;
	Scene scene("Kinds");
	Entity scripted = scene.CreateEntity("Guard");
	scripted.AddComponent<MeshRendererComponent>();
	scripted.AddComponent<ScriptComponent>().ScriptPath = "Scripts/Guard.forge";
	Entity sun = scene.CreateEntity("Sun");
	sun.AddComponent<DirectionalLightComponent>();
	Entity camera = scene.CreateEntity("Camera");
	camera.AddComponent<CameraComponent>();
	Entity speaker = scene.CreateEntity("Speaker");
	speaker.AddComponent<AudioSourceComponent>();
	Entity radio = scene.CreateEntity("Radio");
	radio.AddComponent<AudioSourceComponent>();
	radio.AddComponent<MeshRendererComponent>();
	Entity ball = scene.CreateEntity("Ball");
	ball.AddComponent<MeshRendererComponent>();
	ball.AddComponent<RigidBodyComponent>();
	Entity empty = scene.CreateEntity("Empty");

	CHECK(Classify(scripted) == EntityKind::Scripted);
	CHECK(Classify(sun) == EntityKind::Light);
	CHECK(Classify(camera) == EntityKind::Camera);
	CHECK(Classify(speaker) == EntityKind::Audio);
	CHECK(Classify(radio) == EntityKind::Mesh);
	CHECK(Classify(ball) == EntityKind::Physics);
	CHECK(Classify(empty) == EntityKind::Other);
	CHECK(std::string(KindName(EntityKind::Light)) == "Lights");
}

TEST_CASE("Numbered sibling names share a stack name")
{
	using HierarchyLogic::StackName;
	CHECK(StackName("Crate 0-1") == "Crate");
	CHECK(StackName("Crate (2)") == "Crate");
	CHECK(StackName("SM_Env_Flower_57") == "SM_Env_Flower");
	CHECK(StackName("Orbiting Light 3") == "Orbiting Light");
	CHECK(StackName("Lantern").empty());
	CHECK(StackName("42").empty());
	CHECK(StackName("Wall (left)").empty());
}

TEST_CASE("Organize suggests groups for top-level lights, cameras, UI and sound, and applies them")
{
	using namespace HierarchyLogic;
	Scene scene("Organize");
	Entity sun = scene.CreateEntity("Sun");
	sun.AddComponent<DirectionalLightComponent>();
	Entity camera = scene.CreateEntity("Main Camera");
	camera.AddComponent<CameraComponent>();
	Entity hud = scene.CreateEntity("HUD");
	hud.AddComponent<UICanvasComponent>();
	Entity music = scene.CreateEntity("Music");
	music.AddComponent<AudioSourceComponent>();
	Entity torch = scene.CreateEntity("Scripted Torch");
	torch.AddComponent<PointLightComponent>();
	torch.AddComponent<ScriptComponent>().ScriptPath = "Scripts/Torch.forge";
	Entity lamp = scene.CreateChildEntity(scene.CreateEntity("House"), "Lamp");
	lamp.AddComponent<PointLightComponent>();
	SceneGroup& lighting = scene.CreateGroup("lighting");
	const UUID lightingID = lighting.ID;
	Entity filed = scene.CreateEntity("Filed Light");
	filed.AddComponent<PointLightComponent>();
	scene.SetEntityGroup(filed, lightingID);

	const std::vector<OrganizeMove> moves = SuggestOrganize(scene);
	REQUIRE(moves.size() == 4);
	CHECK(moves[0].Entity == sun.GetUUID());
	CHECK(moves[0].Group == "lighting");		// The scene's own group, in its own spelling
	CHECK_FALSE(moves[0].NewGroup);
	CHECK(moves[1].Group == "Cameras");
	CHECK(moves[1].NewGroup);
	CHECK(moves[2].Group == "UI");
	CHECK(moves[3].Group == "Audio");

	CHECK(ApplyOrganize(scene, moves) == 4);
	CHECK(scene.GetEntityGroup(sun) == lightingID);
	REQUIRE(scene.FindGroup("Cameras"));
	CHECK(scene.FindGroup("Cameras")->Icon == "camera");
	CHECK(scene.GetEntityGroup(camera) == scene.FindGroup("Cameras")->ID);
	CHECK_FALSE(scene.GetEntityGroup(torch).IsValid());
	CHECK_FALSE(scene.GetEntityGroup(lamp).IsValid());
	CHECK(SuggestOrganize(scene).empty());
}

TEST_CASE("Shift+click selects the listed entities from the anchor to the clicked one")
{
	using namespace HierarchyLogic;
	const std::vector<UUID> listed { UUID(1), UUID(2), UUID(3), UUID(4), UUID(2), UUID(5) };
	CHECK(SelectRange(listed, UUID(2), UUID(4)) == std::vector<UUID>{ UUID(2), UUID(3), UUID(4) });
	// Upward works the same, still in list order.
	CHECK(SelectRange(listed, UUID(4), UUID(1)) == std::vector<UUID>{ UUID(1), UUID(2), UUID(3), UUID(4) });
	CHECK(SelectRange(listed, UUID(3), UUID(3)) == std::vector<UUID>{ UUID(3) });
	// An entity listed twice (Pinned) is selected once.
	CHECK(SelectRange(listed, UUID(1), UUID(5)) == std::vector<UUID>{ UUID(1), UUID(2), UUID(3), UUID(4), UUID(5) });
	// An anchor that isn't listed (in a closed parent) selects only the clicked entity.
	CHECK(SelectRange(listed, UUID(9), UUID(3)) == std::vector<UUID>{ UUID(3) });
}

TEST_CASE("Dragging a selection moves its topmost entities; their children come along")
{
	using namespace HierarchyLogic;
	Scene scene("Drag");
	Entity cart = scene.CreateEntity("Cart");
	Entity wheel = scene.CreateEntity("Wheel");
	Entity bolt = scene.CreateEntity("Bolt");
	Entity crate = scene.CreateEntity("Crate");
	REQUIRE(scene.SetParent(wheel, cart));
	REQUIRE(scene.SetParent(bolt, wheel));

	// The bolt is under the selected cart (two levels up), so it isn't moved on its own.
	const std::vector<Entity> moved = TopmostEntities(scene, { bolt.GetUUID(), cart.GetUUID(), crate.GetUUID(), UUID(12345) });
	CHECK(moved == std::vector<Entity>{ cart, crate });
	CHECK(TopmostEntities(scene, { wheel.GetUUID(), wheel.GetUUID() }) == std::vector<Entity>{ wheel });
	CHECK(TopmostEntities(scene, {}).empty());
}
