#include <doctest/doctest.h>

#include "TestUtilities.h"

#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Core/FileSystem.h"
#include "Bellows/Scene/Entity.h"
#include "Bellows/Scene/Scene.h"
#include "Bellows/Scene/SpriteFrames.h"
#include "Bellows/Scripting/ForgeScriptBindings.h"
#include "Bellows/Scripting/ScriptApi.h"
#include "Bellows/Scripting/ScriptApiDefinition.h"

#include "ForgeScript/Compiler/Phrase.h"

#include <fstream>
#include <regex>
#include <set>
#include <sstream>

using namespace Bellows;

namespace {

	// A ForgeScript VM with the engine API, printing into a string, acting on one scene.
	struct ForgeScriptHarness
	{
		ForgeScript::VM Machine;
		std::string Output;
		std::vector<std::string> Errors;

		explicit ForgeScriptHarness(Scene& scene, const ForgeScript::VMConfig& config = ForgeScript::VMConfig())
			: Machine(config)
		{
			Machine.SetPrintHandler([this](const std::string& text) { Output += text + "\n"; });
			Machine.SetErrorHandler([this](const ForgeScript::ScriptError& error) { Errors.push_back(error.ToString()); });
			Scripting::RegisterForgeScriptApi(Machine);
			Scripting::SetContextScene(&scene);
		}

		~ForgeScriptHarness()
		{
			Scripting::SetContextScene(nullptr);
		}

		std::string AllErrors() const
		{
			std::string text;
			for (const std::string& error : Errors)
				text += error + "\n";
			return text;
		}
	};

}

TEST_CASE("ForgeScript reads and changes entities through the shared API")
{
	Ref<Scene> scene = CreateRef<Scene>();
	Entity crate = scene->CreateEntity("Crate");
	crate.GetComponent<TransformComponent>().Translation = glm::vec3(1.0f, 2.0f, 3.0f);
	crate.AddComponent<MeshRendererComponent>().MeshPath = "Builtin/Cube";

	ForgeScriptHarness h(*scene);
	ForgeScript::Module* module = h.Machine.CreateModule("crate.forge");
	h.Machine.SetGlobal(module, "self", Scripting::MakeForgeScriptEntity(h.Machine, Scripting::ScriptEntity(crate)));
	ForgeScript::LoadResult result = h.Machine.RunInModule(module,
		"say my name\n"
		"say self\n"
		"say my position\n"
		"set my position.x to 10\n"
		"add 1 to my transform.position.y\n"
		"set my scale to vector(2, 2, 2)\n"
		"say my components\n"
		"say my get_component(\"MeshRenderer\").mesh\n"
		"say my get_component(\"RigidBody\")\n"
		"set body to self.add_component(\"RigidBody\")\n"
		"set body.mass to 5\n"
		"say body.mass\n"
		"say self.has_component(\"RigidBody\")\n"
		"say find_entity(\"Crate\") is self\n"
		"say get_entity(my id) is self\n",
		"crate.forge");

	INFO(h.AllErrors());
	CHECK(result.Success);
	CHECK(h.Errors.empty());
	CHECK_EQ(h.Output, std::string(
		"Crate\n"
		"Entity('Crate')\n"
		"(1, 2, 3)\n"
		"[\"Transform\", \"MeshRenderer\"]\n"
		"Builtin/Cube\n"
		"nothing\n"
		"5\n"
		"true\n"
		"true\n"
		"true\n"));

	const TransformComponent& transform = crate.GetComponent<TransformComponent>();
	CHECK_EQ(transform.Translation.x, doctest::Approx(10.0f));
	CHECK_EQ(transform.Translation.y, doctest::Approx(3.0f));
	CHECK_EQ(transform.Scale.z, doctest::Approx(2.0f));
	REQUIRE(crate.HasComponent<RigidBodyComponent>());
	CHECK_EQ(crate.GetComponent<RigidBodyComponent>().Mass, doctest::Approx(5.0f));
}

TEST_CASE("ForgeScript creates entities, uses materials and colors")
{
	Ref<Scene> scene = CreateRef<Scene>();
	ForgeScriptHarness h(*scene);
	h.Machine.Load(
		"set holder to create_entity(\"Holder\")\n"
		"set child to create_entity(\"Child\", holder)\n"
		"say child.parent is holder\n"
		"say holder.children.length\n"
		"say holder.find_child(\"Child\") is child\n"
		"set gold to Material(\"Gold\", [1, 0.8, 0], 1, 0.3)\n"
		"say gold\n"
		"say gold.metallic\n"
		"set gold.roughness to 5\n"
		"say gold.roughness\n"
		"set renderer to child.add_component(\"MeshRenderer\")\n"
		"set renderer.material to gold\n"
		"say renderer.material is gold.path\n"
		"set renderer.color to [0, 0, 1]\n"
		"say renderer.color\n"
		"say get_entities(\"MeshRenderer\").length\n"
		"say is_key_down(\"W\")\n"
		"say is_mouse_down()\n"
		// 'parent' is a keyword, and a value's name too (2.0.2).
		"set named to create_entity(\"Named\", parent: holder)\n"
		"say named.parent is holder\n"
		"function make(h)\n\treturn create_entity(\"Inner\", parent: h)\nend\n"
		"say make(holder).parent is holder\n",
		"scene.forge");

	INFO(h.AllErrors());
	CHECK(h.Errors.empty());
	CHECK_EQ(h.Output, std::string(
		"true\n"
		"1\n"
		"true\n"
		"Material('Gold')\n"
		"1\n"
		"1\n"
		"true\n"
		"[0, 0, 1, 1]\n"
		"1\n"
		"false\n"
		"false\n"
		"true\n"
		"true\n"));
	CHECK(scene->FindEntityByName("Child"));
}

TEST_CASE("ForgeScript reports engine errors clearly and can catch them")
{
	Ref<Scene> scene = CreateRef<Scene>();
	Entity box = scene->CreateEntity("Box");

	ForgeScriptHarness h(*scene);
	h.Machine.SetSharedGlobal("box", Scripting::MakeForgeScriptEntity(h.Machine, Scripting::ScriptEntity(box)));
	h.Machine.Load(
		"try\n\tbox.add_component(\"NotAComponent\")\ncatch p\n\tsay p\nend\n"
		"try\n\tbox.remove_component(\"Transform\")\ncatch p\n\tsay p\nend\n"
		"try\n\tMaterial.load(\"Materials/Missing.bmat\")\ncatch p\n\tsay p\nend\n"
		"try\n\tinstantiate(\"Prefabs/Missing.bprefab\")\ncatch p\n\tsay p\nend\n"
		"try\n\tis_key_down(\"NoSuchKey\")\ncatch p\n\tsay p\nend\n"
		"try\n\tset box.position to \"up\"\ncatch p\n\tsay p\nend\n"
		"try\n\tbox.look_at()\ncatch p\n\tsay p\nend\n"
		"set box.parent to box\n",
		"errors.forge");

	CHECK_EQ(h.Output, std::string(
		"Unknown component 'NotAComponent'. Valid components: Transform, MeshRenderer, MeshInstances, Terrain, VoxelTerrain, Camera, Camera2D, ScreenEffects, SpriteRenderer, SpriteAnimator, TileMap, DirectionalLight, PointLight, SpotLight, AreaLight, GIVolume, ReflectionProbe, SkyLight, RigidBody, BoxCollider, SphereCollider, CapsuleCollider, MeshCollider, Joint, Ragdoll, CharacterController, RigidBody2D, BoxCollider2D, CircleCollider2D, CapsuleCollider2D, Script, AudioSource, Animator, Timeline, NavAgent, NavLink, BoneAttachment, AudioListener, Text, ParticleEmitter, Trail, Beam, Path, PathFollower, PathMesh, PathSpawner, EffectShape, Effect, EffectLayer, Decal, UICanvas, UIRect, UIImage, UILayout, UIScroll, UIButton, UIToggle, UISlider, UIDropdown, UITextInput, UIBinding\n"
		"The Transform component cannot be removed\n"
		"Material 'Materials/Missing.bmat' could not be loaded\n"
		"Prefab 'Prefabs/Missing.bprefab' could not be instantiated\n"
		"Unknown key 'NoSuchKey'\n"
		"'position' needs a vector, but got text.\n"
		"'look_at' needs 1 to 2 values, but was given 0.\n"));
	REQUIRE_EQ(h.Errors.size(), static_cast<size_t>(1));
	CHECK_NE(h.Errors[0].find("Cannot create a cycle in the hierarchy"), std::string::npos);
	CHECK_NE(h.Errors[0].find("errors.forge line 36"), std::string::npos);
}

TEST_CASE("ForgeScript handles to destroyed entities fail safely")
{
	Ref<Scene> scene = CreateRef<Scene>();
	Entity doomed = scene->CreateEntity("Doomed");

	ForgeScriptHarness h(*scene);
	h.Machine.SetSharedGlobal("doomed", Scripting::MakeForgeScriptEntity(h.Machine, Scripting::ScriptEntity(doomed)));
	ForgeScript::Module* module = h.Machine.CreateModule("stale.forge");
	h.Machine.RunInModule(module, "set saved to doomed.transform\nsay doomed.valid\n", "stale.forge");
	scene->DestroyEntity(doomed);
	h.Machine.RunInModule(module,
		"say doomed.valid\n"
		"try\n\tsay doomed.name\ncatch p\n\tsay p\nend\n"
		"try\n\tsay saved.position\ncatch p\n\tsay p\nend\n",
		"stale.forge");

	INFO(h.AllErrors());
	CHECK(h.Errors.empty());
	CHECK_EQ(h.Output, std::string(
		"true\n"
		"false\n"
		"This entity no longer exists (it was destroyed or its scene was unloaded)\n"
		"This entity no longer exists (it was destroyed or its scene was unloaded)\n"));
}

TEST_CASE("ForgeScript engine objects survive garbage collection")
{
	Ref<Scene> scene = CreateRef<Scene>();
	ForgeScript::VMConfig config;
	config.InitialGCThreshold = 1;
	ForgeScriptHarness h(*scene, config);
	h.Machine.Load(
		"set made to []\n"
		"for i from 1 to 20 do\n"
		"\tset e to create_entity(\"Item {i}\")\n"
		"\tset e.position to vector(i, 0, 0)\n"
		"\tadd e to made\n"
		"end\n"
		"say made.length\n"
		"say made.last.position\n"
		"say get_entities().length\n",
		"gc.forge");
	INFO(h.AllErrors());
	CHECK(h.Errors.empty());
	CHECK_EQ(h.Output, std::string("20\n(20, 0, 0)\n20\n"));
}

TEST_CASE("ForgeScript engine phrases call the shared API")
{
	Ref<Scene> scene = CreateRef<Scene>();
	ForgeScriptHarness h(*scene);
	h.Machine.Load(
		"say user folder is user_folder()\n"
		"set folder to user folder\n"
		"say folder.length is above 0\n"
		// A variable named 'user' still works: the phrase needs both words.
		"set user to \"Ron\"\n"
		"say user\n"
		// Nothing has been drawn in this test, so both forms fail the same catchable way.
		"try\n\tsave screenshot to \"shot.png\"\ncatch problem\n\tsay problem\nend\n"
		"try\n\tsave_screenshot(\"shot.png\")\ncatch problem\n\tsay problem\nend\n",
		"phrases.forge");

	INFO(h.AllErrors());
	CHECK(h.Errors.empty());
	const size_t firstError = h.Output.find("true\ntrue\nRon\n");
	CHECK_EQ(firstError, 0u);
	const std::string rest = h.Output.substr(std::string("true\ntrue\nRon\n").size());
	const size_t split = rest.find('\n');
	REQUIRE(split != std::string::npos);
	CHECK_EQ(rest.substr(0, split + 1), rest.substr(split + 1));
}

TEST_CASE("The render scale, sharpness and HDR phrases are their functions, and keep old meanings")
{
	Ref<Scene> scene = CreateRef<Scene>("Display phrases");
	scene->CreateEntity("Door");
	scene->OnRuntimeStart();

	ForgeScriptHarness h(*scene);
	h.Machine.Load(
		"say the render scale is get_render_scale()\n"
		"change the render scale to 0.75\n"
		"say get_render_scale()\n"
		"change the render scale to 0.1\n"
		"say the render scale\n"
		"change the sharpness to 0.5\n"
		"say the sharpness\n"
		"change the sharpness to 3\n"
		"say get_sharpness()\n"
		// No window here, so HDR can't be shown or switched; the phrases say what the functions say.
		"say the screen can show HDR is is_hdr_supported()\n"
		"say HDR is on\n"
		"say turn HDR on\n"
		"say turn HDR off is set_hdr(false)\n"
		"say the HDR peak brightness is get_hdr_peak_brightness()\n"
		"say the HDR UI brightness is get_hdr_ui_brightness()\n"
		"set peak_changed to change the HDR peak brightness to 1500\n"
		"say peak_changed is set_hdr_peak_brightness(1500)\n"
		"set ui_changed to change the HDR UI brightness to 250\n"
		"say ui_changed is set_hdr_ui_brightness(250)\n"
		"try\n\tchange the render scale to \"big\"\ncatch problem\n\tsay problem\nend\n"
		"try\n\tchange the HDR UI brightness to nothing\ncatch problem\n\tsay problem\nend\n"
		"try\n\tchange the sharpness to 1e308 * 10\ncatch problem\n\tsay problem\nend\n"
		"try\n\tset_sharpness(1e308 * 10)\ncatch problem\n\tsay problem\nend\n"
		// 'turn' still turns entities, and 'change' and 'HDR' are still a script's own names.
		"set door to find_entity(\"Door\")\n"
		"say type(turn door to vector(0, 90, 0) over 1 second)\n"
		"function change(x)\n\treturn x + 1\nend\n"
		"say change(4)\n"
		"set HDR to 2\n"
		"say HDR + 1\n"
		"say HDR is 2\n",
		"display_phrases.forge");

	INFO(h.AllErrors());
	CHECK(h.Errors.empty());
	CHECK_EQ(h.Output, std::string("true\n0.75\n0.5\n0.5\n1\n"
		"true\nfalse\nfalse\ntrue\ntrue\ntrue\ntrue\ntrue\n"
		"'change the render scale to' needs a number, like: change the render scale to 0.67. This is text.\n"
		"'change the HDR UI brightness to' needs a number, like: change the HDR UI brightness to 200. This is nothing.\n"
		"Sharpness needs an ordinary number from 0 to 1\nSharpness needs an ordinary number from 0 to 1\n"
		"Tween\n5\n3\ntrue\n"));
	scene->OnRuntimeStop();
}

TEST_CASE("ForgeScript UI phrases show, hide, enable, disable and focus widgets")
{
	Ref<Scene> scene = CreateRef<Scene>("UI phrases");
	Entity menu = scene->CreateEntity("Menu");
	menu.AddComponent<UICanvasComponent>();
	Entity play = scene->CreateEntity("Play");
	scene->SetParent(play, menu);
	play.AddComponent<UIRectComponent>().Focusable = true;
	scene->CreateEntity("Label");
	scene->OnRuntimeStart();

	ForgeScriptHarness h(*scene);
	h.Machine.Load(
		"set menu to find_entity(\"Menu\")\n"
		"set play to find_entity(\"Play\")\n"
		"hide menu\nsay menu.visible\nshow menu\nsay menu.visible\n"
		"disable play\nsay play.interactable\nenable play\nsay play.interactable\n"
		"say focus play\n"
		"disable play\nsay focus play\n"
		// 'show' is also ForgeScript's function for seeing a value; with brackets it still is.
		"show(\"text\")\n"
		"try\n\thide find_entity(\"Label\")\ncatch problem\n\tsay problem\nend\n"
		"try\n\thide 5\ncatch problem\n\tsay problem\nend\n",
		"ui_phrases.forge");

	INFO(h.AllErrors());
	CHECK(h.Errors.empty());
	CHECK_EQ(h.Output, std::string("false\ntrue\nfalse\ntrue\ntrue\nfalse\n\"text\"\n"
		"Entity 'Label' has no UIRect or UICanvas for 'visible'\n'hide' needs a UI entity, like: hide find_entity(\"Pause Menu\"). This is a number.\n"));
	scene->OnRuntimeStop();
}

TEST_CASE("ForgeScript group phrases use Hierarchy groups and keep old meanings")
{
	Ref<Scene> scene = CreateRef<Scene>("Group phrases");
	const UUID docking = scene->CreateGroup("Docking").ID;
	scene->CreateGroup("Cargo");
	Entity bay = scene->CreateEntity("Bay");
	Entity arm = scene->CreateEntity("Arm");
	scene->SetParent(arm, bay);
	scene->CreateEntity("Tug");
	scene->SetEntityGroup(bay, docking);

	ForgeScriptHarness h(*scene);
	h.Machine.Load(
		"set bay to find_entity(\"Bay\")\n"
		"set arm to find_entity(\"Arm\")\n"
		"set tug to find_entity(\"Tug\")\n"
		"for each e in everything in group \"Docking\" do\n\tsay e.name\nend\n"
		"say length(everything under group \"docking\")\n"
		"say group \"Docking\" has arm\n"
		"say group \"Cargo\" has bay\n"
		"put tug in group \"Docking\"\n"
		"say tug.group.name\n"
		"remove tug from group \"Docking\"\n"
		"say tug.group\n"
		"remove tug from group \"Docking\"\n"
		"try\n\tput tug in group \"Dockng\"\ncatch problem\n\tsay problem\nend\n"
		"try\n\tsay everything in group \"Engines\"\ncatch problem\n\tsay problem\nend\n"
		"try\n\tput arm in group \"Cargo\"\ncatch problem\n\tsay problem\nend\n"
		"try\n\tput 5 in group \"Cargo\"\ncatch problem\n\tsay problem\nend\n"
		// The words keep their old meanings: the group(name) function, variables, functions and methods.
		"say group(\"Docking\") is bay.group\n"
		"set group to 4\n"
		"say group + 1\n"
		"function inside()\n\tset group to [7, 8]\n\treturn group[1]\nend\n"
		"say inside()\n"
		"function put(x)\n\treturn x * 2\nend\n"
		"say put(4)\n"
		"set remove to \"r\"\n"
		"say remove\n"
		"set items to [1, 2, 3]\n"
		"items.remove(2)\n"
		"say items\n",
		"group_phrases.forge");

	INFO(h.AllErrors());
	CHECK(h.Errors.empty());
	CHECK_EQ(h.Output, std::string("Bay\n2\ntrue\nfalse\nDocking\nnothing\n"
		"There's no group called 'Dockng'. Did you mean 'Docking'?\n"
		"There's no group called 'Engines'. Make one in the Hierarchy, or with create_group(\"Engines\").\n"
		"'Arm' has a parent, so it is in its top-level ancestor's group; move that one, or unparent it first\n"
		"'put' needs an entity, like: put bay in group \"Docking\". This is a number.\n"
		"true\n5\n7\n8\nr\n[1, 3]\n"));
}

TEST_CASE("ForgeScript particle and decal phrases drive emitters, paint decals and keep old meanings")
{
	// A real image for 'paint', and a wall for the raycast: its face toward the origin points down -X.
	const std::filesystem::path assets = BellowsTests::GetTestOutputDirectory() / "PaintProject";
	std::filesystem::create_directories(assets / "Textures");
	std::filesystem::copy_file(std::filesystem::path(BELLOWS_SOURCE_DIR) / "Projects/FeatureTest/Assets/Textures/TargetMark.png",
		assets / "Textures/Scorch.png", std::filesystem::copy_options::overwrite_existing);
	std::ofstream(assets / "Textures/Notes.txt") << "not an image";
	AssetManager::SetAssetDirectory(assets);

	Ref<Scene> scene = CreateRef<Scene>("Particle phrases");
	Entity fire = scene->CreateEntity("Fire");
	ParticleEmitterComponent& emitter = fire.AddComponent<ParticleEmitterComponent>();
	emitter.PlayOnStart = false;
	emitter.Rate = 0.0f;
	emitter.Burst = 0;
	scene->CreateEntity("Rock");
	Entity wall = scene->CreateEntity("Wall");
	wall.GetTransform().Translation = { 5.5f, 0.0f, 0.0f };
	wall.AddComponent<RigidBodyComponent>().Type = RigidBodyType::Static;
	wall.AddComponent<BoxColliderComponent>().HalfExtents = { 0.5f, 5.0f, 5.0f };
	scene->OnRuntimeStart();

	ForgeScriptHarness h(*scene);
	h.Machine.Load(
		"set fire to find_entity(\"Fire\")\n"
		"say the particles on fire are playing\n"
		"play particles on fire\n"
		"say the particles on fire are playing\n"
		"pause particles on fire\n"
		"say not (the particles on fire are playing)\n"
		"emit 5 particles from fire\n"
		"try\n\tplay particles on find_entity(\"Rock\")\ncatch problem\n\tsay problem\nend\n"
		"try\n\temit 0 particles from fire\ncatch problem\n\tsay problem\nend\n"
		"try\n\temit 2.5 particles from fire\ncatch problem\n\tsay problem\nend\n"
		"try\n\tpause particles on 5\ncatch problem\n\tsay problem\nend\n"
		"try\n\tpause particles on \"Fire\"\ncatch problem\n\tsay problem\nend\n"
		// Decals: on a position, sized, and on a raycast hit, where the mark turns to face the wall.
		"set mark to paint \"Textures/Scorch.png\" at vector(1, 0, 2)\n"
		"say mark.name\nsay mark.position\nsay mark.get_component(\"Decal\").texture\nsay mark.get_component(\"Decal\").size\n"
		"set small to paint \"\" at [0, 0, 0] sized 0.4\n"
		"say small.name\nsay small.get_component(\"Decal\").size\n"
		"say (paint \"\" at vector(0, 0, 0) sized vector(1, 2, 3)).get_component(\"Decal\").size\n"
		"set hit to raycast(vector(0, 0, 0), vector(1, 0, 0), 20)\n"
		"set onwall to paint \"Textures/Scorch.png\" at hit\n"
		"say onwall.position\nsay distance(onwall.up, vector(-1, 0, 0)) < 0.001\n"
		"try\n\tpaint \"Textures/Missing.png\" at vector(0, 0, 0)\ncatch problem\n\tsay problem\nend\n"
		"try\n\tpaint \"Textures/Scorch.png\" at raycast(vector(0, 0, 0), vector(0, 1, 0), 1)\ncatch problem\n\tsay problem\nend\n"
		"try\n\tpaint \"Textures/Notes.txt\" at vector(0, 0, 0)\ncatch problem\n\tsay problem\nend\n"
		"try\n\tpaint \"\" at vector(0, 0, 0) sized 0\ncatch problem\n\tsay problem\nend\n"
		"try\n\tpaint \"\" at vector(0, 0, 0) sized \"big\"\ncatch problem\n\tsay problem\nend\n"
		"try\n\tpaint 3 at vector(0, 0, 0)\ncatch problem\n\tsay problem\nend\n"
		// The words keep their old meanings: a script's own functions, variables and methods.
		"function clear(x)\n\treturn x + 1\nend\n"
		"say clear(1)\n"
		"function emit(n)\n\treturn n * 3\nend\n"
		"say emit(2)\n"
		"set paint to {x: 7}\n"
		"say paint.x\n"
		"set play to 4\nsay play\n"
		"set items to [1, 2]\nitems.clear()\nsay items\n",
		"particle_phrases.forge");

	// 'emit' sends its particles at the emitter's next update; 'clear' removes them at once.
	CHECK_EQ(emitter.RuntimePending, 5u);
	scene->OnUpdateRuntime(1.0f / 60.0f);
	CHECK_EQ(emitter.RuntimeParticles.size(), static_cast<size_t>(5));
	h.Machine.Load("clear particles on find_entity(\"Fire\")\nsay find_entity(\"Fire\").get_component(\"ParticleEmitter\").particle_count\n",
		"particle_phrases_clear.forge");

	INFO(h.AllErrors());
	CHECK(h.Errors.empty());
	CHECK_EQ(h.Output, std::string("false\ntrue\ntrue\n"
		"'play particles on' needs an entity with a ParticleEmitter, and 'Rock' has none.\n"
		"'emit' takes a whole number of particles from 1 to 10000, like: emit 30 particles from sparks. This is 0.\n"
		"'emit' takes a whole number of particles from 1 to 10000, like: emit 30 particles from sparks. This is 2.5.\n"
		"'pause particles on' needs an entity, like: pause particles on campfire. This is a number.\n"
		"'pause particles on' needs an entity, like: pause particles on campfire. This is text.\n"
		"Scorch\n(1, 0, 2)\nTextures/Scorch.png\n(1, 1, 1)\n"
		"Decal\n(0.4, 0.2, 0.4)\n(1, 2, 3)\n"
		"(5, 0, 0)\ntrue\n"
		"'paint' can't find the image 'Textures/Missing.png' in the Assets folder. Check the path, like \"Textures/Scorch.png\".\n"
		"'paint' needs a position or a raycast hit after 'at', like: paint \"Textures/Scorch.png\" at hit. This is nothing (did the raycast miss?).\n"
		"'paint' needs an image (.png, .jpg, .tga or .bmp), and 'Textures/Notes.txt' isn't one.\n"
		"A decal's size is from 0.001 to 1000 meters on each side.\n"
		"'sized' takes a number of meters or a vector, like: paint \"Textures/Footprint.png\" at feet sized 0.4. This is text.\n"
		"'paint' needs an image's asset path in quotes, like: paint \"Textures/Scorch.png\" at hit. This is a number.\n"
		"2\n6\n7\n4\n[]\n0\n"));
	scene->OnRuntimeStop();
	AssetManager::SetAssetDirectory({});
}

TEST_CASE("The Cookbook's ground check finds the floor under a player, and nothing in the air")
{
	// Recipe 2's own code, read from the Cookbook, so the recipe as written is what's tested: it once
	// cast from the player's middle without passing 'self', so the ray hit the player and never the floor.
	std::ifstream file(std::filesystem::path(BELLOWS_SOURCE_DIR) / "docs/ForgeScript/Cookbook.md");
	REQUIRE(file);
	std::stringstream text;
	text << file.rdbuf();
	const std::string cookbook = text.str();
	const size_t recipe = cookbook.find("### 2. Jump only when on the ground");
	REQUIRE(recipe != std::string::npos);
	const size_t start = cookbook.find("```forge\n", recipe);
	REQUIRE(start != std::string::npos);
	const size_t end = cookbook.find("```", start + 9);
	REQUIRE(end != std::string::npos);
	const std::string code = cookbook.substr(start + 9, end - start - 9);

	// A 2-meter-tall player standing on a floor whose top is at 0.
	Ref<Scene> scene = CreateRef<Scene>("Ground check");
	Entity player = scene->CreateEntity("Player");
	player.GetTransform().Translation = { 0.0f, 1.0f, 0.0f };
	player.AddComponent<RigidBodyComponent>().Type = RigidBodyType::Dynamic;
	player.AddComponent<BoxColliderComponent>().HalfExtents = { 0.5f, 1.0f, 0.5f };
	Entity floor = scene->CreateEntity("Floor");
	floor.GetTransform().Translation = { 0.0f, -0.5f, 0.0f };
	floor.AddComponent<RigidBodyComponent>().Type = RigidBodyType::Static;
	floor.AddComponent<BoxColliderComponent>().HalfExtents = { 10.0f, 0.5f, 10.0f };
	scene->OnRuntimeStart();

	ForgeScriptHarness h(*scene);
	ForgeScript::Module* module = h.Machine.CreateModule("Jump.forge");
	h.Machine.SetGlobal(module, "self", Scripting::MakeForgeScriptEntity(h.Machine, Scripting::ScriptEntity(player)));
	h.Machine.RunInModule(module, code +
		"say on_ground()\n"
		"set my position to vector(0, 3, 0)\n"
		"say on_ground()\n"
		"set my position to vector(0, 1.05, 0)\n"
		"say on_ground()\n"
		// The value to pass through has to be an entity, and the message says so with the right article.
		"try\n\tsay raycast(my position, vector(0, -1, 0), 1, 5)\ncatch problem\n\tsay problem\nend\n"
		"try\n\tsay raycast(my position, vector(0, -1, 0), 1, \"Player\")\ncatch problem\n\tsay problem\nend\n"
		// In order, the same call works as before 1.9.0; named, a value skipped in the middle (max_distance)
		// gets its default, 1000, which reaches the floor from 3 meters up.
		"say raycast(my position, vector(0, -1, 0), foot_reach, self) is not nothing\n"
		"set my position to vector(0, 3, 0)\n"
		"say raycast(my position, vector(0, -1, 0), ignore: self).entity.name\n"
		"say raycast(direction: vector(0, -1, 0), origin: my position, max_distance: 1, ignore: self)\n"
		"try\n\tsay raycast(my position, vector(0, -1, 0), ignor: self)\ncatch problem\n\tsay problem\nend\n"
		"try\n\tsay raycast(my position, ignore: self)\ncatch problem\n\tsay problem\nend\n"
		"try\n\tsay raycast(my position, vector(0, -1, 0), 1, self, ignore: self)\ncatch problem\n\tsay problem\nend\n"
		// A constructor and a method take named values too.
		"set shiny to Material(\"Shiny\", roughness: 0.25)\n"
		"print(shiny.name, shiny.metallic, shiny.roughness)\n"
		"self.look_at(vector(0, 3, -5), up: vector(0, 1, 0))\n"
		"say \"looked\"\n", "Jump.forge");

	INFO(h.AllErrors());
	CHECK(h.Errors.empty());
	CHECK_EQ(h.Output, std::string("true\nfalse\ntrue\n"
		"'raycast' value 'ignore' needs an Entity, but got number.\n"
		"'raycast' value 'ignore' needs an Entity, but got text.\n"
		"true\n"
		"Floor\n"
		"nothing\n"
		"'raycast' has no value called 'ignor'. Did you mean 'ignore'?\n"
		"'raycast' needs a value for 'direction'.\n"
		"'raycast' was given 'ignore' twice.\n"
		"Shiny 0 0.25\n"
		"looked\n"));
	scene->OnRuntimeStop();
}

TEST_CASE("The Cookbook's HUD shows the score it's sent")
{
	// Recipe 24's own code, read from the Cookbook. It once set a '_label' of 'when created' only, so
	// show_score read a script variable nothing had set (found by the "set but never used" warning, 2.1.0).
	std::ifstream file(std::filesystem::path(BELLOWS_SOURCE_DIR) / "docs/ForgeScript/Cookbook.md");
	REQUIRE(file);
	std::stringstream text;
	text << file.rdbuf();
	const std::string cookbook = text.str();
	const size_t recipe = cookbook.find("### 24. A HUD that shows the score");
	REQUIRE(recipe != std::string::npos);
	const size_t start = cookbook.find("```forge\n", recipe);
	REQUIRE(start != std::string::npos);
	const size_t end = cookbook.find("```", start + 9);
	REQUIRE(end != std::string::npos);
	const std::string code = cookbook.substr(start + 9, end - start - 9);

	Ref<Scene> scene = CreateRef<Scene>("HUD");
	Entity hud = scene->CreateEntity("HUD");
	Entity label = scene->CreateEntity("Score");
	label.AddComponent<TextComponent>();
	scene->OnRuntimeStart();

	ForgeScriptHarness h(*scene);
	ForgeScript::Module* module = h.Machine.CreateModule("HUD.forge");
	h.Machine.SetGlobal(module, "self", Scripting::MakeForgeScriptEntity(h.Machine, Scripting::ScriptEntity(hud)));
	h.Machine.RunInModule(module, code, "HUD.forge");
	h.Machine.Emit(module, "created");
	CHECK_EQ(label.GetComponent<TextComponent>().Text, std::string("Score: 0"));
	h.Machine.Emit(module, "points scored", { ForgeScript::Value::FromNumber(1250) });
	INFO(h.AllErrors());
	CHECK(h.Errors.empty());
	CHECK_EQ(label.GetComponent<TextComponent>().Text, std::string("Score: 1,250"));
	scene->OnRuntimeStop();
}

TEST_CASE("Engine phrases are listed for tools")
{
	const std::vector<Scripting::ForgeScriptPhraseInfo> phrases = Scripting::GetForgeScriptPhrases();
	std::vector<std::string> patterns;
	for (const Scripting::ForgeScriptPhraseInfo& phrase : phrases)
	{
		patterns.push_back(phrase.Pattern);
		CHECK_FALSE(phrase.Doc.empty());
		CHECK_FALSE(phrase.Returns.empty());
	}
	std::vector<std::string> expected = { "save screenshot", "save screenshot to (path)", "user folder",
		"pause the game", "resume the game", "the game is paused",
		"the render scale", "change the render scale to (scale)", "the sharpness", "change the sharpness to (amount)", "the screen can show HDR", "HDR is on",
		"turn HDR on", "turn HDR off", "the HDR peak brightness", "change the HDR peak brightness to (nits)", "the HDR UI brightness", "change the HDR UI brightness to (nits)",
		"keep (entity) across scenes", "show (widget)", "hide (widget)", "enable (widget)", "disable (widget)", "focus (widget)",
		"tag (entity) as (tag)", "untag (entity) as (tag)", "everything tagged (tag)", "everything in group (name)", "everything under group (name)",
		"group (name) has (entity)", "put (entity) in group (name)", "remove (entity) from group (name)", "the data in (path)", "shake the camera by (strength) over (seconds) seconds", "shake the camera by (strength) over (seconds) second",
		"play animation (clip) on (entity)", "pause animation on (entity)", "resume animation on (entity)", "drop (entity) through platforms", "play particles on (entity)", "pause particles on (entity)", "clear particles on (entity)", "emit (count) particles from (entity)", "the particles on (entity) are playing",
		"paint (image) at (place)", "paint (image) at (place) sized (size)", "walk (entity) to (position)", "halt (entity)", "the path from (start) to (end)", "push (entity) by (impulse)" };
	// Each tween phrase comes with "seconds" and "second", each with and without "with (style)".
	for (const char* start : { "move (entity) to (position)", "move (entity) by (offset)", "turn (entity) to (angles)", "turn (entity) by (angles)",
		"scale (entity) to (size)", "fade (entity) to (opacity)" })
	{
		for (const char* unit : { "seconds", "second" })
		{
			expected.push_back(std::string(start) + " over (seconds) " + unit);
			expected.push_back(std::string(start) + " over (seconds) " + unit + " with (style)");
		}
	}
	CHECK_EQ(patterns, expected);
	for (const Scripting::ForgeScriptPhraseInfo& phrase : phrases)
	{
		if (phrase.Pattern.find(" (entity) ") != std::string::npos && phrase.Pattern.find(" over (seconds) ") != std::string::npos)
		{
			CAPTURE(phrase.Pattern);
			CHECK(phrase.Returns == "Tween");
			CHECK(phrase.YieldsToCalls);
			CHECK(phrase.Doc.find("same as tween") != std::string::npos);
			CHECK((phrase.Doc.find(", style)") != std::string::npos) == (phrase.Pattern.find("with (style)") != std::string::npos));
		}
	}
}

TEST_CASE("Every listed engine phrase is registered: none is refused by the VM")
{
	// The VM refuses some words inside a phrase (for, if, end...). RegisterForgeScriptApi only verifies
	// registration with BW_CORE_VERIFY, so a refused phrase would otherwise just be missing, listed
	// for tools but unusable in scripts.
	ForgeScript::VM machine;
	const size_t before = machine.GetPhraseTable().GetPatterns().size();
	Scripting::RegisterForgeScriptApi(machine);
	const std::vector<ForgeScript::PhrasePattern>& patterns = machine.GetPhraseTable().GetPatterns();
	std::set<std::string> registered;
	for (const ForgeScript::PhrasePattern& pattern : patterns)
		registered.insert(pattern.MangledName());

	const std::vector<Scripting::ForgeScriptPhraseInfo> phrases = Scripting::GetForgeScriptPhrases();
	CHECK(patterns.size() - before == phrases.size());
	for (const Scripting::ForgeScriptPhraseInfo& phrase : phrases)
	{
		CAPTURE(phrase.Pattern);
		ForgeScript::PhrasePattern parsed;
		std::string error;
		REQUIRE(ForgeScript::ParsePhrasePattern(phrase.Pattern, parsed, error));
		CHECK(registered.count(parsed.MangledName()) == 1);
	}
}

TEST_CASE("raycast can pass through the entity that casts it, so a player finds the floor under itself")
{
	// Cookbook recipe 2 (Ron, Nov 29): a ray from the player's middle starts inside its own collider, which
	// it hits at distance 0, so "am I on the ground?" never saw the floor.
	Ref<Scene> scene = CreateRef<Scene>("Ground check");
	Entity floor = scene->CreateEntity("Floor");
	floor.AddComponent<RigidBodyComponent>().Type = RigidBodyType::Static;
	floor.AddComponent<BoxColliderComponent>().HalfExtents = { 10.0f, 0.5f, 10.0f };
	floor.GetTransform().Translation = { 0.0f, -0.5f, 0.0f };
	Entity player = scene->CreateEntity("Player");
	player.GetTransform().Translation = { 0.0f, 1.0f, 0.0f };
	player.AddComponent<RigidBodyComponent>().Type = RigidBodyType::Dynamic;
	player.AddComponent<BoxColliderComponent>().HalfExtents = { 0.5f, 1.0f, 0.5f };
	scene->OnRuntimeStart();

	ForgeScriptHarness h(*scene);
	ForgeScript::Module* module = h.Machine.CreateModule("player.forge");
	h.Machine.SetGlobal(module, "self", Scripting::MakeForgeScriptEntity(h.Machine, Scripting::ScriptEntity(player)));
	const ForgeScript::LoadResult result = h.Machine.RunInModule(module,
		"say raycast(my position, vector(0, -1, 0), 1.1).entity.name\n"
		"set hit to raycast(my position, vector(0, -1, 0), 1.1, self)\n"
		"say hit.entity.name\n"
		"say round(hit.distance, 2)\n"
		"say raycast(my position, vector(0, -1, 0), 0.5, self)\n"
		"say raycast(my position, vector(0, -1, 0), 1.1, nothing).entity.name\n", "player.forge");
	INFO(h.AllErrors());
	REQUIRE(result.Success);
	CHECK_EQ(h.Output, "Player\nFloor\n1\nnothing\nPlayer\n");
	scene->OnRuntimeStop();
}

TEST_CASE("Script positions are shown as each language counts them")
{
	using namespace Scripting;
	REQUIRE_EQ(GetScriptPositionBase(), 0);
	CHECK_EQ(ShowPosition(0), std::string("0"));
	CHECK_EQ(ShowPosition(-1), std::string("-1"));
	CHECK_EQ(ShowPositions(3), std::string("0 to 2"));
	CHECK_EQ(FillFirstPosition("from {first}; {none} for none, {first} again", 0), std::string("from 0; -1 for none, 0 again"));
	CHECK_EQ(FillFirstPosition("from {first}; {none} for none, {first} again", 1), std::string("from 1; 0 for none, 1 again"));
	{
		ScopedScriptPositionBase forge(1);
		CHECK_EQ(ShowPosition(0), std::string("1"));
		CHECK_EQ(ShowPosition(-1), std::string("0"));
		// A mistaken number below none shows as the script wrote it.
		CHECK_EQ(ShowPosition(-5), std::string("-5"));
		CHECK_EQ(ShowPositions(3), std::string("1 to 3"));
	}
	CHECK_EQ(GetScriptPositionBase(), 0);

	CHECK_EQ(PositionToNumber(2, 0), 2.0);
	CHECK_EQ(PositionToNumber(-1, 0), -1.0);
	CHECK_EQ(PositionToNumber(2, 1), 3.0);
	CHECK_EQ(PositionToNumber(-1, 1), 0.0);
	CHECK_EQ(NumberToPosition(3.0, 1), 2.0);
	CHECK_EQ(NumberToPosition(0.0, 1), -1.0);
	CHECK_EQ(NumberToPosition(-1.0, 1), -1.0);
	CHECK_EQ(NumberToPosition(-7.0, 1), -7.0);
	CHECK_EQ(NumberToPosition(0.0, 0), 0.0);
	CHECK_EQ(NumberToPosition(-1.0, 0), -1.0);
}

TEST_CASE("ForgeScript counts the engine's numbered things from 1; the engine keeps them from 0")
{
	Ref<Scene> scene = CreateRef<Scene>();
	Entity track = scene->CreateEntity("Track");
	PathComponent& path = track.AddComponent<PathComponent>();
	path.Points = { PathPoint { { 0.0f, 0.0f, 0.0f } }, PathPoint { { 10.0f, 0.0f, 0.0f } } };
	Entity map = scene->CreateEntity("Map");
	TileMapComponent& tiles = map.AddComponent<TileMapComponent>();
	Entity menu = scene->CreateEntity("Menu");
	UIDropdownComponent& dropdown = menu.AddComponent<UIDropdownComponent>();
	dropdown.Options = { "Low", "Medium", "High" };

	ForgeScriptHarness h(*scene);
	h.Machine.SetSharedGlobal("track", Scripting::MakeForgeScriptEntity(h.Machine, Scripting::ScriptEntity(track)));
	h.Machine.SetSharedGlobal("map", Scripting::MakeForgeScriptEntity(h.Machine, Scripting::ScriptEntity(map)));
	h.Machine.SetSharedGlobal("menu", Scripting::MakeForgeScriptEntity(h.Machine, Scripting::ScriptEntity(menu)));
	h.Machine.Load(
		"set route to track.get_component(\"Path\")\n"
		"say route.point(2).x\n"
		"say route.add_point(vector(20, 0, 0))\n"
		"say route.add_point(vector(5, 0, 0), 2)\n"
		"say route.add_point(vector(30, 0, 0), 0)\n"
		"try\n\troute.point(0)\ncatch p\n\tsay p\nend\n"
		"set cells to map.get_component(\"TileMap\")\n"
		"cells.set_cell(0, 0, 1)\n"
		"cells.set_cell(1, 0, 3)\n"
		"cells.set_cell(2, 0, 3)\n"
		"cells.set_cell(2, 0, 0)\n"
		"cells.set_cell(3, 0, 3)\n"
		"cells.set_cell(3, 0, -1)\n"
		"say cells.get_cell(1, 0)\n"
		"say cells.get_cell(5, 5)\n"
		"try\n\tcells.set_cell(0, 0, -2)\ncatch p\n\tsay p\nend\n"
		"set drop to menu.get_component(\"UIDropdown\")\n"
		"say drop.selected\n"
		"set drop.selected to 3\n"
		"say menu.value\n"
		"set menu.value to 2\n"
		"try\n\tset drop.selected to 4\ncatch p\n\tsay p\nend\n",
		"positions.forge");

	CHECK_MESSAGE(h.Errors.empty(), h.AllErrors());
	CHECK_EQ(h.Output, std::string(
		"10\n"
		"3\n"
		"2\n"
		"5\n"
		"A Path's point number must be from 1 to 5, not 0\n"
		"3\n"
		"0\n"
		"A tile is a number from 1 to " + std::to_string(TileSet::MaxTiles) + ", or 0 for none, not -2\n"
		"1\n"
		"3\n"
		"A dropdown with 3 options takes an option number from 1 to 3 (or 0 for none), not 4\n"));
	// The engine's own data still counts from 0, and none is -1.
	REQUIRE_EQ(path.Points.size(), static_cast<size_t>(5));
	CHECK_EQ(path.Points[1].Position.x, doctest::Approx(5.0f));
	CHECK_EQ(path.Points[4].Position.x, doctest::Approx(30.0f));
	CHECK_EQ(tiles.Cells.Get({ 0, 0 }), 0);
	CHECK_EQ(tiles.Cells.Get({ 1, 0 }), 2);
	CHECK_EQ(tiles.Cells.Get({ 2, 0 }), -1);
	CHECK_EQ(tiles.Cells.Get({ 3, 0 }), -1);
	CHECK_EQ(dropdown.Selected, 1);
}

TEST_CASE("A blend that doesn't exist names what it was for")
{
	// MageCap Forge's error cards match these words.
	Ref<Scene> scene = CreateRef<Scene>("Blends");
	Entity effects = scene->CreateEntity("Effects");
	effects.AddComponent<ParticleEmitterComponent>();
	effects.AddComponent<TrailComponent>();
	effects.AddComponent<BeamComponent>();
	effects.AddComponent<EffectShapeComponent>();

	ForgeScriptHarness h(*scene);
	const ForgeScript::LoadResult result = h.Machine.Load(
		"set e to find_entity(\"Effects\")\n"
		"for each name in [\"ParticleEmitter\", \"Trail\", \"Beam\", \"EffectShape\"]\n"
		"\ttry\n\t\tset e.get_component(name).blend to \"glow\"\n\tcatch problem\n\t\tsay problem\n\tend\n"
		"end\n", "blends.forge");
	INFO(h.AllErrors());
	REQUIRE(result.Success);
	CHECK_EQ(h.Output,
		"Unknown particle blend 'glow'. Blends: additive, alpha\n"
		"Unknown trail blend 'glow'. Blends: additive, alpha\n"
		"Unknown beam blend 'glow'. Blends: additive, alpha\n"
		"Unknown effect shape blend 'glow'. Blends: additive, alpha\n");
}

TEST_CASE("The animation phrases drive a 2D sprite's SpriteAnimator, and 'drop ... through platforms' starts a drop-through")
{
	// Hero.bspriteframes: Idle and Run, 4 frames each at 10 fps, looping.
	const std::filesystem::path previousAssets = AssetManager::GetAssetDirectory();
	const std::filesystem::path assets = BellowsTests::GetTestOutputDirectory() / "SpritePhrases" / "Assets";
	std::filesystem::remove_all(assets);
	REQUIRE(FileSystem::CreateDirectories(assets));
	AssetManager::SetAssetDirectory(assets);
	Ref<SpriteFrames> frames = CreateRef<SpriteFrames>();
	for (const char* name : { "Idle", "Run" })
	{
		SpriteClip clip;
		clip.Name = name;
		clip.Texture = "Hero.png";
		clip.Grid.CellSize = { 16, 16 };
		clip.Fps = 10.0f;
		clip.Loop = true;
		for (int cell = 0; cell < 4; cell++)
			clip.Frames.push_back({ "", cell, 1.0f });
		REQUIRE(frames->AddClip(clip));
	}
	REQUIRE(AssetManager::SaveSpriteFrames(frames, "Hero.bspriteframes"));

	// Hero: a sprite with a SpriteAnimator and a 2D body. Knight: an Animator (with no model) and a
	// SpriteAnimator: the phrases keep using its Animator, so they report the Animator's problem. Rock: neither.
	Ref<Scene> scene = CreateRef<Scene>("Sprite phrases");
	Entity hero = scene->CreateEntity("Hero");
	hero.AddComponent<SpriteRendererComponent>();
	hero.AddComponent<SpriteAnimatorComponent>().FramesPath = "Hero.bspriteframes";
	hero.AddComponent<RigidBody2DComponent>().Type = RigidBodyType::Dynamic;
	hero.AddComponent<BoxCollider2DComponent>();
	Entity knight = scene->CreateEntity("Knight");
	knight.AddComponent<AnimatorComponent>();
	knight.AddComponent<SpriteRendererComponent>();
	knight.AddComponent<SpriteAnimatorComponent>().FramesPath = "Hero.bspriteframes";
	scene->CreateEntity("Rock");
	scene->OnRuntimeStart();

	ForgeScriptHarness h(*scene);
	h.Machine.Load(
		"set hero to find_entity(\"Hero\")\n"
		"set sprite to hero.get_component(\"SpriteAnimator\")\n"
		"play animation \"Run\" on hero\n"
		"print(sprite.clip, sprite.playing)\n"
		"pause animation on hero\n"
		"say sprite.playing\n"
		"resume animation on hero\n"
		"say sprite.playing\n"
		"try\n\tplay animation \"Fly\" on hero\ncatch problem\n\tsay problem\nend\n"
		"try\n\tplay animation \"Run\" on find_entity(\"Knight\")\ncatch problem\n\tsay problem\nend\n"
		"try\n\tpause animation on find_entity(\"Rock\")\ncatch problem\n\tsay problem\nend\n"
		"set body to hero.get_component(\"RigidBody2D\")\n"
		"say body.dropping_through\n"
		"drop hero through platforms\n"
		"say body.dropping_through\n"
		"body.drop_through(0)\n"
		"say body.dropping_through\n"
		"try\n\tdrop find_entity(\"Rock\") through platforms\ncatch problem\n\tsay problem\nend\n"
		"try\n\tdrop 5 through platforms\ncatch problem\n\tsay problem\nend\n",
		"Sprites.forge");
	scene->OnRuntimeStop();
	AssetManager::SetAssetDirectory(previousAssets);

	INFO(h.AllErrors());
	CHECK(h.Errors.empty());
	CHECK_EQ(h.Output, std::string(
		"Run true\n"
		"false\n"
		"true\n"
		"'Hero' has no sprite animation 'Fly'; it has: Idle, Run\n"
		"'Knight' has an Animator, but no MeshRenderer with a skinned model\n"
		"'pause animation' needs an entity with an Animator or a SpriteAnimator, and 'Rock' has none.\n"
		"false\n"
		"true\n"
		"false\n"
		"'drop through platforms' needs an entity with a RigidBody2D, and 'Rock' has none.\n"
		"'drop through platforms' needs an entity, like: drop hero through platforms. This is a number.\n"));
}

TEST_CASE("A SpriteAnimator's events() gives frames from 1 in ForgeScript and from 0 to the engine and Python")
{
	// ForgeScript 2.0.0 missed events() when the engine's numbered things moved to 1 (Ron, Dec 28: fixed in 2.0.1).
	const std::filesystem::path previousAssets = AssetManager::GetAssetDirectory();
	const std::filesystem::path assets = BellowsTests::GetTestOutputDirectory() / "SpriteEventFrames" / "Assets";
	std::filesystem::remove_all(assets);
	REQUIRE(FileSystem::CreateDirectories(assets));
	AssetManager::SetAssetDirectory(assets);
	Ref<SpriteFrames> frames = CreateRef<SpriteFrames>();
	SpriteClip walk;
	walk.Name = "Walk";
	walk.Texture = "Hero.png";
	walk.Grid.CellSize = { 16, 16 };
	walk.Fps = 10.0f;
	for (int cell = 0; cell < 4; cell++)
		walk.Frames.push_back({ "", cell, 1.0f });
	walk.Frames[0].Event = "step";
	walk.Frames[2].Event = "land";
	REQUIRE(frames->AddClip(walk));
	REQUIRE(AssetManager::SaveSpriteFrames(frames, "Hero.bspriteframes"));

	Ref<Scene> scene = CreateRef<Scene>("Sprite event frames");
	Entity hero = scene->CreateEntity("Hero");
	hero.AddComponent<SpriteRendererComponent>();
	hero.AddComponent<SpriteAnimatorComponent>().FramesPath = "Hero.bspriteframes";

	// Python's binder counts from 0, as the engine does.
	{
		const Scripting::ScriptValue events = Scripting::Detail::SpriteAnimatorEvents(Scripting::SpriteAnimatorRef { Scripting::ScriptEntity(hero) }, "Walk");
		const Scripting::ScriptValueList* list = std::get_if<Scripting::ScriptValueList>(&events.Data);
		REQUIRE(list);
		REQUIRE_EQ(list->size(), static_cast<size_t>(2));
		const Scripting::ScriptValueList* first = std::get_if<Scripting::ScriptValueList>(&(*list)[0].Data);
		const Scripting::ScriptValueList* second = std::get_if<Scripting::ScriptValueList>(&(*list)[1].Data);
		REQUIRE(first);
		REQUIRE(second);
		CHECK_EQ(std::get<double>((*first)[0].Data), 0.0);
		CHECK_EQ(std::get<std::string>((*first)[1].Data), std::string("step"));
		CHECK_EQ(std::get<double>((*second)[0].Data), 2.0);
		CHECK_EQ(std::get<std::string>((*second)[1].Data), std::string("land"));
	}

	ForgeScriptHarness h(*scene);
	h.Machine.SetSharedGlobal("hero", Scripting::MakeForgeScriptEntity(h.Machine, Scripting::ScriptEntity(hero)));
	h.Machine.Load(
		"set sprite to hero.get_component(\"SpriteAnimator\")\n"
		"for each pair in sprite.events(\"Walk\") do\n"
		"\tprint(pair[2], pair[1])\n"
		"end\n",
		"SpriteEvents.forge");
	AssetManager::SetAssetDirectory(previousAssets);

	INFO(h.AllErrors());
	CHECK(h.Errors.empty());
	CHECK_EQ(h.Output, std::string("step 1\nland 3\n"));
}

// MageCap Forge's Chisel reads hover help from ScriptingAPI.md's tables (the Contracts' "ScriptingAPI.md
// function tables" row; MFC gave the rule in seq 3517, from Forge's bellows.js). It reads a row only with
// exactly two cells, no '|' inside them, and the first cell starting with a backtick span; each span in it
// that starts with a call is one entry. After a dot it shows only the entries under the heading "Entity".
TEST_CASE("ScriptingAPI.md's Function and Member tables keep the row form MageCap Forge reads")
{
	std::ifstream file(std::filesystem::path(BELLOWS_SOURCE_DIR) / "docs/ScriptingAPI.md");
	REQUIRE(file);

	// Forge's own patterns, from bellows.js at Forge 2.75.0.
	const std::regex row(R"(^\|\s*(`[^|]+`(?:[^|]*))\|\s*([^|]+?)\s*\|\s*$)");
	const std::regex span("`([^`]*)`");
	const std::regex call(R"(^(?:[A-Za-z_]\w*\.)?([A-Za-z_]\w*)\s*\()");
	const std::regex callAnywhere(R"([A-Za-z_]\w*\s*\()");

	std::string heading;
	bool inTable = false, entityTable = false, inCode = false;
	int tables = 0, rows = 0, entries = 0, entityEntries = 0;
	std::string line;
	int lineNumber = 0;
	while (std::getline(file, line))
	{
		lineNumber++;
		if (!line.empty() && line.back() == '\r')
			line.pop_back();
		// A heading is "## " to "#### " outside code blocks, where a "#" line is a comment.
		if (line.rfind("```", 0) == 0)
			inCode = !inCode;
		if (inCode)
			continue;
		const size_t hashes = line.find_first_not_of('#');
		if (hashes >= 2 && hashes <= 4 && hashes != std::string::npos && line[hashes] == ' ')
		{
			heading = line.substr(hashes);
			std::erase(heading, '`');
			heading.erase(0, heading.find_first_not_of(' '));
			inTable = false;
			continue;
		}
		if (line == "| Function | Description |" || line == "| Member | Description |")
		{
			inTable = true;
			entityTable = heading == "Entity" && line == "| Member | Description |";
			tables++;
			continue;
		}
		if (!inTable)
			continue;
		if (line.rfind("|", 0) != 0)
		{
			inTable = false;
			continue;
		}
		if (line.rfind("|---", 0) == 0)
			continue;

		INFO("docs/ScriptingAPI.md line " << lineNumber << ": " << line);
		rows++;
		// Two cells and no '|' inside them: an escaped \| breaks Forge's reading too.
		CHECK(std::count(line.begin(), line.end(), '|') == 3);
		const std::string firstCell = line.substr(1, line.find('|', 1) - 1);
		if (!std::regex_search(firstCell, callAnywhere))
			continue;
		// A row that names a call is one Forge reads: its first cell starts with a backtick span, and each
		// span that starts with a call is an entry.
		std::smatch match;
		REQUIRE(std::regex_match(line, match, row));
		const std::string cell = match[1].str();
		int rowEntries = 0;
		for (auto it = std::sregex_iterator(cell.begin(), cell.end(), span); it != std::sregex_iterator(); ++it)
		{
			std::smatch name;
			const std::string text = (*it)[1].str();
			if (std::regex_search(text, name, call))
				rowEntries++;
		}
		CHECK(rowEntries > 0);
		entries += rowEntries;
		if (entityTable)
			entityEntries += rowEntries;
	}
	CHECK(tables > 0);
	CHECK(rows > 0);
	CHECK(entries > 0);
	// The Entity methods stay under a heading that reads "Entity", which Forge shows after a dot.
	CHECK(entityEntries > 0);
	MESSAGE(tables << " tables, " << rows << " rows, " << entries << " entries (" << entityEntries << " Entity)");
}

// Forge 2.76.0 also reads the engine phrases from ScriptingAPI.md (MFC, seq 3532): a table headed exactly
// "| Phrase | Same as |", its rows indented or not, each with two cells and a first cell that is one
// backtick span starting with a word, with its holes in brackets ("pause animation on (entity)").
TEST_CASE("ScriptingAPI.md's engine phrase table keeps the row form MageCap Forge reads")
{
	std::ifstream file(std::filesystem::path(BELLOWS_SOURCE_DIR) / "docs/ScriptingAPI.md");
	REQUIRE(file);

	const std::regex phrase(R"(^`[A-Za-z][^`]*`$)");
	auto trim = [](std::string text)
	{
		text.erase(0, text.find_first_not_of(" \t"));
		text.erase(text.find_last_not_of(" \t") + 1);
		return text;
	};

	bool inTable = false;
	int tables = 0, rows = 0;
	std::string line;
	int lineNumber = 0;
	while (std::getline(file, line))
	{
		lineNumber++;
		if (!line.empty() && line.back() == '\r')
			line.pop_back();
		const std::string text = trim(line);
		if (text == "| Phrase | Same as |")
		{
			inTable = true;
			tables++;
			continue;
		}
		if (!inTable)
			continue;
		if (text.rfind("|", 0) != 0)
		{
			inTable = false;
			continue;
		}
		if (text.rfind("|---", 0) == 0)
			continue;

		INFO("docs/ScriptingAPI.md line " << lineNumber << ": " << line);
		rows++;
		REQUIRE(std::count(text.begin(), text.end(), '|') == 3);
		const size_t middle = text.find('|', 1);
		CHECK(std::regex_match(trim(text.substr(1, middle - 1)), phrase));
		CHECK_FALSE(trim(text.substr(middle + 1, text.size() - middle - 2)).empty());
	}
	CHECK(tables == 1);
	CHECK(rows > 0);
	MESSAGE(rows << " engine phrases");
}
