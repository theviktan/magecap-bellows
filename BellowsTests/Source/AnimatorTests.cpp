#include <doctest/doctest.h>

#include "TestUtilities.h"

#include "Bellows/Animation/AnimationPlayer.h"
#include "Bellows/Asset/MeshImporter.h"
#include "Bellows/Core/FileSystem.h"
#include "Bellows/Renderer/Mesh.h"
#include "Bellows/Scene/AnimatorSystem.h"
#include "Bellows/Scene/Components.h"
#include "Bellows/Scene/Entity.h"
#include "Bellows/Scene/Scene.h"
#include "Bellows/Scene/SceneSerializer.h"
#include "Bellows/Scripting/ScriptApiDefinition.h"

#include <glm/gtc/quaternion.hpp>

#include <cmath>
#include <filesystem>
#include <limits>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using namespace Bellows;

namespace {

	// The column of Tools/GenerateTestModels.py: "Bend" (2 s) turns Top about Z to 90 degrees at 1 s and
	// back; "Wave" (1 s) turns Base about Y; "Walk" (1 s) moves Base 2 m along +Z as it turns a quarter turn.
	Ref<Mesh> LoadColumn()
	{
		Ref<Mesh> mesh = MeshImporter::ImportGLTF(BellowsTests::GetSourceDirectory() / "BellowsTests" / "Data" / "SkinnedColumn.glb");
		REQUIRE(mesh);
		REQUIRE(mesh->GetSkin());
		return mesh;
	}

	// Where the column's top (0, 2, 0) is drawn for these skin matrices; Top moves it alone.
	glm::vec3 TopOfColumn(const std::vector<glm::mat4>& skin)
	{
		REQUIRE(skin.size() == 2);
		return glm::vec3(skin[1] * glm::vec4(0.0f, 2.0f, 0.0f, 1.0f));
	}

	// How far Bend has turned the top, in degrees, from where it is drawn.
	float BendDegrees(const std::vector<glm::mat4>& skin)
	{
		const glm::vec3 top = TopOfColumn(skin) - glm::vec3(0.0f, 1.0f, 0.0f);
		return glm::degrees(std::atan2(-top.x, top.y));
	}

	// An entity with the column and an Animator, as the scene would load them (no renderer needed).
	Entity MakeAnimated(Scene& scene, const Ref<Mesh>& mesh)
	{
		Entity entity = scene.CreateEntity("Column");
		MeshRendererComponent& meshRenderer = entity.AddComponent<MeshRendererComponent>();
		meshRenderer.MeshPath = "Models/SkinnedColumn.glb";
		meshRenderer.LoadedMeshPath = meshRenderer.MeshPath;
		meshRenderer.RuntimeMesh = mesh;
		AnimatorComponent& animator = entity.AddComponent<AnimatorComponent>();
		animator.Clip = "Bend";
		return entity;
	}

}

TEST_CASE("An AnimationPlayer plays, loops, stops and fades between clips")
{
	const Ref<Mesh> mesh = LoadColumn();
	const MeshSkin& skin = *mesh->GetSkin();
	const Ref<AnimationClip> bend = skin.FindClip("Bend");
	const Ref<AnimationClip> wave = skin.FindClip("Wave");
	std::vector<glm::mat4> matrices;
	AnimationPlayer player;

	SUBCASE("Without a clip it gives no pose")
	{
		CHECK_FALSE(player.ComputeSkinMatrices(*skin.Rig, matrices));
		CHECK_FALSE(player.IsPlaying());
		CHECK_FALSE(player.Update(1.0f, 1.0f, true));
	}

	SUBCASE("A clip plays at its speed and loops")
	{
		player.Play(bend);
		CHECK(player.IsPlaying());
		CHECK_FALSE(player.Update(0.5f, 2.0f, true));
		CHECK(player.GetTime() == doctest::Approx(1.0f));
		REQUIRE(player.ComputeSkinMatrices(*skin.Rig, matrices));
		CHECK(BendDegrees(matrices) == doctest::Approx(90.0f).epsilon(0.001));
		player.Update(1.5f, 1.0f, true);
		CHECK(player.GetTime() == doctest::Approx(0.5f));
		CHECK(player.IsPlaying());
	}

	SUBCASE("A clip that doesn't loop finishes once, at its end, and holds the pose")
	{
		player.Play(wave);
		CHECK_FALSE(player.Update(0.6f, 1.0f, false));
		CHECK(player.Update(0.6f, 1.0f, false));
		CHECK(player.GetTime() == doctest::Approx(1.0f));
		CHECK_FALSE(player.IsPlaying());
		CHECK_FALSE(player.Update(0.6f, 1.0f, false));
		CHECK(player.ComputeSkinMatrices(*skin.Rig, matrices));
		// Played again, it starts over.
		player.Play(wave);
		CHECK(player.IsPlaying());
		CHECK(player.GetTime() == doctest::Approx(0.0f));
	}

	SUBCASE("A negative speed plays backward from the end")
	{
		player.Play(bend, 0.0f, -1.0f);
		CHECK(player.GetTime() == doctest::Approx(2.0f));
		player.Update(0.5f, -1.0f, false);
		CHECK(player.GetTime() == doctest::Approx(1.5f));
		CHECK(player.Update(2.0f, -1.0f, false));
		CHECK(player.GetTime() == doctest::Approx(0.0f));
		player.Play(bend, 0.0f, -1.0f);
		player.Update(2.5f, -1.0f, true);
		CHECK(player.GetTime() == doctest::Approx(1.5f));
	}

	SUBCASE("Playing the clip that's playing changes nothing")
	{
		player.Play(bend);
		player.Update(0.7f, 1.0f, true);
		player.Play(bend, 0.3f);
		CHECK(player.GetTime() == doctest::Approx(0.7f));
		CHECK_FALSE(player.IsFading());
	}

	SUBCASE("A new clip fades in from the pose on screen")
	{
		player.Play(bend);
		player.Update(1.0f, 1.0f, true);	// Bent 90 degrees
		player.Play(wave, 0.5f);
		CHECK(player.IsFading());
		CHECK(player.GetClip() == wave);
		REQUIRE(player.ComputeSkinMatrices(*skin.Rig, matrices));
		CHECK(BendDegrees(matrices) == doctest::Approx(90.0f).epsilon(0.001));
		// Halfway, the old clip has kept moving (Bend at 1.25 s) while the new one starts (Wave at
		// 0.25 s), and the pose is half of each.
		player.Update(0.25f, 1.0f, true);
		REQUIRE(player.ComputeSkinMatrices(*skin.Rig, matrices));
		std::vector<JointPose> from = skin.Rig->GetRestPose();
		std::vector<JointPose> to = skin.Rig->GetRestPose();
		bend->Sample(1.25f, from);
		wave->Sample(0.25f, to);
		for (size_t joint = 0; joint < to.size(); joint++)
			to[joint] = JointPose::Blend(from[joint], to[joint], 0.5f);
		std::vector<glm::mat4> model;
		std::vector<glm::mat4> expected;
		skin.Rig->ComputeModelMatrices(to, model);
		skin.Rig->ComputeSkinMatrices(model, expected);
		CHECK(glm::length(TopOfColumn(matrices) - TopOfColumn(expected)) < 1e-4f);
		player.Update(0.25f, 1.0f, true);
		CHECK_FALSE(player.IsFading());
		REQUIRE(player.ComputeSkinMatrices(*skin.Rig, matrices));
		CHECK(BendDegrees(matrices) == doctest::Approx(0.0f).scale(1.0f));
	}

	SUBCASE("The first clip fades in from the rest pose")
	{
		player.Play(bend);
		player.Update(1.0f, 1.0f, true);
		player.Reset();
		CHECK_FALSE(player.GetClip());
		player.Play(bend, 1.0f);
		player.Update(0.5f, 1.0f, true);	// Bend at 0.5 s is 45 degrees, half faded in from straight
		REQUIRE(player.ComputeSkinMatrices(*skin.Rig, matrices));
		CHECK(BendDegrees(matrices) == doctest::Approx(22.5f).epsilon(0.01));
	}

	SUBCASE("Paused, stopped and odd numbers")
	{
		player.Play(bend);
		player.Pause();
		CHECK_FALSE(player.IsPlaying());
		player.Update(1.0f, 1.0f, true);
		CHECK(player.GetTime() == doctest::Approx(0.0f));
		player.Resume();
		player.Update(0.5f, 1.0f, true);
		CHECK(player.GetTime() == doctest::Approx(0.5f));
		player.Stop();
		player.Update(0.5f, 1.0f, true);
		CHECK(player.GetTime() == doctest::Approx(0.5f));

		const float nan = std::numeric_limits<float>::quiet_NaN();
		player.Play(wave, nan, nan);
		player.Update(nan, nan, true);
		player.Update(0.25f, 1e9f, true);	// The speed is held to 10: 2.5 s, wrapped to 0.5 s
		CHECK(player.GetTime() == doctest::Approx(0.5f));
		player.SetTime(nan);
		CHECK(player.GetTime() == doctest::Approx(0.0f));
		player.SetTime(7.0f);
		CHECK(player.GetTime() == doctest::Approx(1.0f));
		REQUIRE(player.ComputeSkinMatrices(*skin.Rig, matrices));
		for (const glm::mat4& matrix : matrices)
		{
			for (int column = 0; column < 4; column++)
				CHECK(glm::all(glm::equal(matrix[column], matrix[column])));
		}
	}
}

TEST_CASE("An Animator plays its clip in game time while the game runs")
{
	const Ref<Mesh> mesh = LoadColumn();
	Scene scene("Animated");
	Entity column = MakeAnimated(scene, mesh);
	AnimatorComponent& edited = column.GetComponent<AnimatorComponent>();

	// Not running: the rest pose.
	scene.OnUpdateEditor(Timestep(0.5f));
	CHECK(edited.RuntimeSkinMatrices.empty());

	scene.OnRuntimeStart();
	AnimatorComponent& animator = column.GetComponent<AnimatorComponent>();
	CHECK(animator.RuntimePlayer.IsPlaying());
	CHECK(animator.RuntimePlayer.GetClip() == mesh->GetSkin()->FindClip("Bend"));
	CHECK(BendDegrees(animator.RuntimeSkinMatrices) == doctest::Approx(0.0f).scale(1.0f));

	scene.OnUpdateRuntime(Timestep(0.5f));
	CHECK(BendDegrees(animator.RuntimeSkinMatrices) == doctest::Approx(45.0f).epsilon(0.001));

	// The game's pause holds it.
	scene.SetGamePaused(true);
	scene.OnUpdateRuntime(Timestep(0.5f));
	CHECK(animator.RuntimePlayer.GetTime() == doctest::Approx(0.5f));
	scene.SetGamePaused(false);

	SUBCASE("Speed and Loop apply as it plays")
	{
		animator.Speed = 2.0f;
		animator.Loop = false;
		scene.OnUpdateRuntime(Timestep(1.0f));
		CHECK(animator.RuntimePlayer.GetTime() == doctest::Approx(2.0f));
		CHECK_FALSE(animator.RuntimePlayer.IsPlaying());
	}

	SUBCASE("A new mesh starts its clip again; a static one has no pose")
	{
		MeshRendererComponent& meshRenderer = column.GetComponent<MeshRendererComponent>();
		meshRenderer.RuntimeMesh = LoadColumn();
		scene.OnUpdateRuntime(Timestep(0.25f));
		CHECK(animator.RuntimePlayer.GetTime() == doctest::Approx(0.25f));
		meshRenderer.RuntimeMesh = CreateRef<Mesh>("Plain", std::vector<Vertex>(3), std::vector<uint32_t> { 0, 1, 2 },
			std::vector<Submesh> {}, std::vector<Ref<Material>> {});
		scene.OnUpdateRuntime(Timestep(0.25f));
		CHECK(animator.RuntimeSkinMatrices.empty());
		CHECK_FALSE(animator.RuntimePlayer.GetClip());
	}
	scene.OnRuntimeStop();
}

TEST_CASE("An Animator's start: Play On Start, the first clip, an unknown clip")
{
	const Ref<Mesh> mesh = LoadColumn();
	Scene scene("Animated");
	Entity column = MakeAnimated(scene, mesh);
	AnimatorComponent& animator = column.GetComponent<AnimatorComponent>();

	SUBCASE("No clip named: the mesh's first")
	{
		animator.Clip.clear();
		scene.OnRuntimeStart();
		CHECK(animator.RuntimePlayer.GetClip() == mesh->GetSkin()->Clips.front());
	}
	SUBCASE("Play On Start off: the rest pose until a script plays something")
	{
		animator.PlayOnStart = false;
		scene.OnRuntimeStart();
		CHECK_FALSE(animator.RuntimePlayer.GetClip());
		CHECK(animator.RuntimeSkinMatrices.empty());
	}
	SUBCASE("A clip the mesh doesn't have: the rest pose")
	{
		animator.Clip = "Dance";
		scene.OnRuntimeStart();
		CHECK_FALSE(animator.RuntimePlayer.GetClip());
		CHECK(animator.RuntimeSkinMatrices.empty());
	}
	scene.OnRuntimeStop();
}

TEST_CASE("The editor's preview plays an Animator without the game, and stops cleanly")
{
	const Ref<Mesh> mesh = LoadColumn();
	const Ref<Scene> edited = CreateRef<Scene>("Animated");
	Scene& scene = *edited;
	Entity column = MakeAnimated(scene, mesh);
	AnimatorComponent& animator = column.GetComponent<AnimatorComponent>();
	animator.PlayOnStart = false;	// The preview plays the clip anyway

	animator.RuntimePreview = true;
	scene.OnUpdateEditor(Timestep(0.5f));
	CHECK(BendDegrees(animator.RuntimeSkinMatrices) == doctest::Approx(45.0f).epsilon(0.001));

	// Choosing another clip switches the preview to it.
	animator.Clip = "Wave";
	scene.OnUpdateEditor(Timestep(0.25f));
	CHECK(animator.RuntimePlayer.GetClip() == mesh->GetSkin()->FindClip("Wave"));
	CHECK(animator.RuntimePlayer.GetTime() == doctest::Approx(0.25f));

	// Scrubbing: paused, the time is wherever it's set.
	animator.RuntimePlayer.Pause();
	animator.RuntimePlayer.SetTime(0.75f);
	scene.OnUpdateEditor(Timestep(0.5f));
	CHECK(animator.RuntimePlayer.GetTime() == doctest::Approx(0.75f));

	// Play copies the scene: the copy starts from the Animator's own settings, not the preview.
	const Ref<Scene> playing = Scene::Copy(edited);
	REQUIRE(playing);
	playing->OnRuntimeStart();
	Entity copy = playing->TryGetEntityByUUID(column.GetUUID());
	REQUIRE(copy);
	const AnimatorComponent& copied = copy.GetComponent<AnimatorComponent>();
	CHECK_FALSE(copied.RuntimePreview);
	CHECK_FALSE(copied.RuntimePlayer.GetClip());	// Play On Start is off
	playing->OnRuntimeStop();

	animator.RuntimePreview = false;
	scene.OnUpdateEditor(Timestep(0.1f));
	CHECK(animator.RuntimeSkinMatrices.empty());
	CHECK_FALSE(animator.RuntimePlayer.GetClip());
}

TEST_CASE("An Animator is saved with the scene and copied with its entity")
{
	Scene scene("Saved");
	Entity entity = scene.CreateEntity("Hero");
	AnimatorComponent& animator = entity.AddComponent<AnimatorComponent>();
	animator.Clip = "Run";
	animator.PlayOnStart = false;
	animator.Loop = false;
	animator.Speed = -1.5f;

	const Json json = SceneSerializer::SerializeToJson(scene);
	Scene loaded("Loaded");
	REQUIRE(SceneSerializer::DeserializeFromJson(loaded, json));
	Entity hero = loaded.FindEntityByName("Hero");
	REQUIRE(hero);
	REQUIRE(hero.HasComponent<AnimatorComponent>());
	const AnimatorComponent& read = hero.GetComponent<AnimatorComponent>();
	CHECK(read.Clip == "Run");
	CHECK_FALSE(read.PlayOnStart);
	CHECK_FALSE(read.Loop);
	CHECK(read.Speed == doctest::Approx(-1.5f));

	// An older file without the component's newer values keeps the defaults.
	Json old = json;
	for (Json& entityJson : old["Entities"])
	{
		if (entityJson.contains("Animator"))
			entityJson["Animator"] = Json::object({ { "Clip", "Idle" } });
	}
	Scene older("Older");
	REQUIRE(SceneSerializer::DeserializeFromJson(older, old));
	Entity olderHero = older.FindEntityByName("Hero");
	REQUIRE(olderHero);
	const AnimatorComponent& defaults = olderHero.GetComponent<AnimatorComponent>();
	CHECK(defaults.Clip == "Idle");
	CHECK(defaults.PlayOnStart);
	CHECK(defaults.Loop);
	CHECK(defaults.Speed == doctest::Approx(1.0f));

	// A speed past the limits (an edited file, say) is held to them on load.
	Json fast = json;
	for (Json& entityJson : fast["Entities"])
	{
		if (entityJson.contains("Animator"))
			entityJson["Animator"]["Speed"] = 50.0;
	}
	Scene faster("Faster");
	REQUIRE(SceneSerializer::DeserializeFromJson(faster, fast));
	CHECK(faster.FindEntityByName("Hero").GetComponent<AnimatorComponent>().Speed == doctest::Approx(AnimationPlayer::MaxSpeed));
	fast["Entities"][0]["Animator"]["Speed"] = -50.0;
	Scene backward("Backward");
	REQUIRE(SceneSerializer::DeserializeFromJson(backward, fast));
	CHECK(backward.FindEntityByName("Hero").GetComponent<AnimatorComponent>().Speed == doctest::Approx(-AnimationPlayer::MaxSpeed));

	Entity duplicate = scene.DuplicateEntity(entity);
	REQUIRE(duplicate.HasComponent<AnimatorComponent>());
	CHECK(duplicate.GetComponent<AnimatorComponent>().Clip == "Run");
}

TEST_CASE("A script asking about bones before an Animator's first update doesn't stop Play On Start")
{
	const Ref<Mesh> mesh = LoadColumn();
	Scene scene("Animated");
	scene.OnRuntimeStart();
	// Added during play: the scene hasn't updated it yet.
	Entity column = MakeAnimated(scene, mesh);
	const Scripting::AnimatorRef animator { Scripting::ScriptEntity(column) };
	CHECK(Scripting::Detail::BonePosition(animator, "Top") == glm::vec3(0.0f, 1.0f, 0.0f));
	scene.OnUpdateRuntime(Timestep(0.5f));
	const AnimatorComponent& component = column.GetComponent<AnimatorComponent>();
	CHECK(component.RuntimePlayer.IsPlaying());
	CHECK(component.RuntimePlayer.GetClip() == mesh->GetSkin()->FindClip("Bend"));
	CHECK(BendDegrees(component.RuntimeSkinMatrices) == doctest::Approx(45.0f).epsilon(0.001));
	scene.OnRuntimeStop();
}

TEST_CASE("A clip's events are kept tidy, and an AnimationPlayer reports each one it plays past: forward, backward and round a loop")
{
	const Ref<Mesh> mesh = LoadColumn();
	// Its own copy of Bend (2 s), so the shared mesh's clip keeps no events.
	const Ref<AnimationClip> bend = CreateRef<AnimationClip>(*mesh->GetSkin()->FindClip("Bend"));
	bend->SetEvents({ { 1.5f, "late" }, { 0.0f, "begin" }, { 0.5f, "  step  " }, { 9.0f, "end" }, { 1.0f, "   " },
		{ std::numeric_limits<float>::quiet_NaN(), "odd" }, { 1.0f, std::string(100, 'n') } });
	const std::vector<AnimationEvent>& events = bend->GetEvents();
	REQUIRE(events.size() == 6);	// The empty name is dropped
	CHECK(events[0] == AnimationEvent { 0.0f, "begin" });
	CHECK(events[1] == AnimationEvent { 0.0f, "odd" });		// No usable time: the start
	CHECK(events[2] == AnimationEvent { 0.5f, "step" });
	CHECK(events[3].Name.size() == AnimationEvent::MaxNameLength);
	CHECK(events[4] == AnimationEvent { 1.5f, "late" });
	CHECK(events[5] == AnimationEvent { 2.0f, "end" });		// Held to the clip's end
	bend->SetEvents({ { 0.0f, "begin" }, { 0.5f, "step" }, { 1.5f, "late" }, { 2.0f, "end" } });

	std::vector<const AnimationEvent*> heard;
	const auto names = [&]()
	{
		std::vector<std::string> list;
		for (const AnimationEvent* event : heard)
			list.push_back(event->Name);
		heard.clear();
		return list;
	};
	using Names = std::vector<std::string>;

	AnimationPlayer player;
	player.Play(bend, 0.0f, 1.0f);
	player.Update(0.25f, 1.0f, true, &heard);
	CHECK(names() == Names { "begin" });		// An event at the very start is heard as the clip starts
	player.Update(0.25f, 1.0f, true, &heard);
	CHECK(names() == Names { "step" });			// Reached exactly
	player.Update(0.5f, 1.0f, true, &heard);
	CHECK(names().empty());						// Not heard twice
	player.Update(1.25f, 1.0f, true, &heard);	// 1.0 to 2.25: past the end, round to 0.25
	CHECK(names() == Names { "late", "end", "begin" });
	CHECK(player.GetTime() == doctest::Approx(0.25f));
	player.Update(5.0f, 1.0f, true, &heard);	// Round more than once: each once, in the order met
	CHECK(names() == Names { "step", "late", "end", "begin" });

	SUBCASE("Backward, in the other order")
	{
		AnimationPlayer back;
		back.Play(bend, 0.0f, -1.0f);			// Starts at the end
		back.Update(0.25f, -1.0f, true, &heard);
		CHECK(names() == Names { "end" });
		back.Update(1.5f, -1.0f, true, &heard);	// 1.75 to 0.25
		CHECK(names() == Names { "late", "step" });
		back.Update(0.5f, -1.0f, true, &heard);	// Round: 0.25 to 0, then from the end to 1.75
		CHECK(names() == Names { "begin", "end" });
	}

	SUBCASE("A clip that doesn't loop hears its last event and stops; a paused or still one hears nothing")
	{
		AnimationPlayer once;
		once.Play(bend, 0.0f, 1.0f);
		once.Update(0.1f, 1.0f, false, &heard);
		names();
		CHECK(once.Update(5.0f, 1.0f, false, &heard));
		CHECK(names() == Names { "step", "late", "end" });
		CHECK_FALSE(once.Update(1.0f, 1.0f, false, &heard));
		CHECK(names().empty());

		player.Pause();
		player.Update(1.0f, 1.0f, true, &heard);
		CHECK(names().empty());
		player.Resume();
		player.Update(1.0f, 0.0f, true, &heard);
		CHECK(names().empty());
	}

	SUBCASE("Put at a time, an event right there is heard next, even after a still update; a whole circle from there hears it once")
	{
		player.SetTime(1.5f);
		player.Update(0.0f, 1.0f, true, &heard);
		player.Update(1.0f, 0.0f, true, &heard);
		CHECK(names().empty());
		player.Update(0.1f, 1.0f, true, &heard);
		CHECK(names() == Names { "late" });

		player.SetTime(0.0f);
		player.Update(2.0f, 1.0f, true, &heard);
		CHECK(names() == Names { "begin", "step", "late", "end" });
		AnimationPlayer back;
		back.Play(bend, 0.0f, -1.0f);
		back.Update(2.0f, -1.0f, true, &heard);
		CHECK(names() == Names { "end", "late", "step", "begin" });
	}
}

TEST_CASE("An Animator sends its clip's events to scripts while the game runs, before 'animation finished', and not in the editor's preview")
{
	const Ref<Mesh> mesh = LoadColumn();
	const Ref<AnimationClip> bend = mesh->GetSkin()->FindClip("Bend");
	bend->SetEvents({ { 0.5f, "footstep" }, { 2.0f, "landed" } });
	Scene scene("Animated");
	Entity column = MakeAnimated(scene, mesh);

	std::vector<std::pair<std::string, std::string>> heard;
	const Scripting::ScriptEventListenerID listener = Scripting::AddScriptEventListener(
		[&](const std::string& event, const Scripting::ScriptValueList& values, const Scripting::ScriptEventDelivery&)
		{
			if (values.size() == 2 && std::holds_alternative<Scripting::ScriptEntity>(values[0].Data)
				&& std::get<Scripting::ScriptEntity>(values[0].Data).ID == column.GetUUID())
				heard.emplace_back(event, std::get<std::string>(values[1].Data));
		});
	using Heard = std::vector<std::pair<std::string, std::string>>;

	column.GetComponent<AnimatorComponent>().RuntimePreview = true;
	scene.OnUpdateEditor(Timestep(1.0f));
	scene.OnUpdateEditor(Timestep(1.0f));
	CHECK(heard.empty());
	column.GetComponent<AnimatorComponent>().RuntimePreview = false;

	scene.OnRuntimeStart();
	column.GetComponent<AnimatorComponent>().Loop = false;
	scene.OnUpdateRuntime(Timestep(0.4f));
	CHECK(heard.empty());
	scene.OnUpdateRuntime(Timestep(0.2f));
	CHECK(heard == Heard { { "footstep", "Bend" } });
	scene.OnUpdateRuntime(Timestep(2.0f));
	CHECK(heard == Heard { { "footstep", "Bend" }, { "landed", "Bend" }, { "animation finished", "Bend" } });

	// Listed for scripts as [time, name] pairs: the clip playing, or one by name.
	const Scripting::AnimatorRef animator { Scripting::ScriptEntity(column) };
	const Scripting::ScriptValueList pairs = std::get<Scripting::ScriptValueList>(Scripting::Detail::AnimatorEvents(animator, "").Data);
	REQUIRE(pairs.size() == 2);
	const Scripting::ScriptValueList& first = std::get<Scripting::ScriptValueList>(pairs[0].Data);
	CHECK(std::get<double>(first[0].Data) == doctest::Approx(0.5));
	CHECK(std::get<std::string>(first[1].Data) == "footstep");
	CHECK(std::get<Scripting::ScriptValueList>(Scripting::Detail::AnimatorEvents(animator, "Wave").Data).empty());
	CHECK_THROWS_AS(Scripting::Detail::AnimatorEvents(animator, "Nope"), Scripting::ScriptValueError);

	Scripting::RemoveScriptEventListener(listener);
	scene.OnRuntimeStop();
	bend->SetEvents({});
}

TEST_CASE("A model's clip events are saved in its import settings and given to its clips when it's imported")
{
	const std::filesystem::path folder = BellowsTests::GetTestOutputDirectory() / "ClipEvents";
	std::filesystem::remove_all(folder);
	std::filesystem::create_directories(folder);
	const std::filesystem::path model = folder / "Column.glb";
	std::filesystem::copy_file(BellowsTests::GetSourceDirectory() / "BellowsTests" / "Data" / "SkinnedColumn.glb", model);

	MeshImportSettings settings;
	settings.Clips["Bend"].Events = { { 0.5f, "footstep" }, { 1.0f, "turn" } };
	settings.Clips["Gone"].Events = { { 0.1f, "kept" } };	// A clip the model doesn't have is kept, unused
	settings.Clips["Bend"].Events.push_back({ 1.2474227f, "scrubbed" });
	settings.Clips["Wave"];									// One with none writes nothing
	REQUIRE(settings.Save(model));
	// Times are written as the digits a float holds, not the long tail of the double it widens to.
	const std::string text = FileSystem::ReadTextFile(MeshImportSettings::GetFilePath(model)).value_or("");
	CHECK(text.find("1.247423") != std::string::npos);
	CHECK(text.find("0.1,") != std::string::npos);
	CHECK(text.find("0.100000") == std::string::npos);
	std::optional<MeshImportSettings> read = MeshImportSettings::Load(model);
	REQUIRE(read);
	REQUIRE(read->Clips.at("Bend").Events.size() == 3);
	CHECK(read->Clips.at("Bend").Events[2].Time == doctest::Approx(1.2474227f).epsilon(1e-6));
	settings.Clips["Bend"].Events.pop_back();
	read->Clips.at("Bend").Events.pop_back();
	CHECK(read->Clips.at("Bend") == settings.Clips.at("Bend"));
	CHECK(read->Clips.at("Gone") == settings.Clips.at("Gone"));
	CHECK_FALSE(read->Clips.contains("Wave"));

	const Ref<Mesh> mesh = MeshImporter::ImportGLTF(model, *read);
	REQUIRE(mesh);
	REQUIRE(mesh->GetSkin());
	CHECK(mesh->GetSkin()->FindClip("Bend")->GetEvents() == settings.Clips.at("Bend").Events);
	CHECK(mesh->GetSkin()->FindClip("Wave")->GetEvents().empty());

	// Damaged entries are skipped, and the rest read.
	REQUIRE(FileSystem::WriteTextFile(MeshImportSettings::GetFilePath(model), R"({ "FrontFaces": "-Z", "Clips": { "Bend": { "Events": [
		{ "Time": 0.25, "Name": "ok" }, { "Time": "soon", "Name": "bad time" }, { "Name": "" }, 7, { "Time": 1 } ] }, "Wave": 3, "": {} } })"));
	const std::optional<MeshImportSettings> damaged = MeshImportSettings::Load(model);
	REQUIRE(damaged);
	CHECK(damaged->Front == ModelFront::NegativeZ);
	REQUIRE(damaged->Clips.contains("Bend"));
	const std::vector<AnimationEvent>& kept = damaged->Clips.at("Bend").Events;
	REQUIRE(kept.size() == 2);
	CHECK(kept[0] == AnimationEvent { 0.25f, "ok" });
	CHECK(kept[1].Name == "bad time");	// A time that isn't a number keeps the start
	CHECK(kept[1].Time == 0.0f);
	CHECK(damaged->Clips.size() == 1);
}

namespace {

	// The angle of a rotation about one axis, in degrees.
	float TurnDegrees(const glm::quat& rotation, const glm::vec3& axis)
	{
		const glm::quat q = glm::normalize(rotation);
		return glm::degrees(2.0f * std::atan2(glm::dot(glm::vec3(q.x, q.y, q.z), axis), q.w));
	}

}

TEST_CASE("Animation layers: a mask picks bones with everything under them, and layers blend over the pose under them")
{
	const Ref<Mesh> mesh = LoadColumn();
	const Skeleton& rig = *mesh->GetSkin()->Rig;
	const int32_t base = rig.FindJoint("Base"), top = rig.FindJoint("Top");
	REQUIRE(base >= 0);
	REQUIRE(top >= 0);

	std::vector<float> mask;
	AnimationLayers::BuildMask(rig, {}, mask);
	CHECK(mask == std::vector<float> { 1.0f, 1.0f });
	AnimationLayers::BuildMask(rig, { "Top" }, mask);
	CHECK(mask[static_cast<size_t>(base)] == 0.0f);
	CHECK(mask[static_cast<size_t>(top)] == 1.0f);
	AnimationLayers::BuildMask(rig, { "Base" }, mask);
	CHECK(mask == std::vector<float> { 1.0f, 1.0f });		// Top is under Base
	AnimationLayers::BuildMask(rig, { "Nope" }, mask);
	CHECK(mask == std::vector<float> { 0.0f, 0.0f });

	const Ref<AnimationClip> bend = mesh->GetSkin()->FindClip("Bend");
	const Ref<AnimationClip> wave = mesh->GetSkin()->FindClip("Wave");
	AnimationPlayer player;
	player.Play(wave, 0.0f, 1.0f);
	player.SetTime(0.25f);
	std::vector<AnimationLayer> layers(1);
	AnimationLayer& upper = layers[0];
	upper.Name = "Top only";
	upper.Mask = { "Top" };
	upper.Play(bend, 0.0f);
	upper.RuntimePlayer.SetTime(0.5f);		// Bend is 45 degrees about Z at 0.5 s

	// The base joint keeps Wave's pose; the top joint takes Bend's.
	std::vector<JointPose> waveOnly = rig.GetRestPose();
	wave->Sample(0.25f, waveOnly);
	std::vector<JointPose> pose;
	REQUIRE(AnimationLayers::ComposePose(rig, player, layers, pose));
	CHECK(glm::all(glm::epsilonEqual(glm::vec4(pose[static_cast<size_t>(base)].Rotation.x, pose[static_cast<size_t>(base)].Rotation.y,
		pose[static_cast<size_t>(base)].Rotation.z, pose[static_cast<size_t>(base)].Rotation.w), glm::vec4(waveOnly[static_cast<size_t>(base)].Rotation.x,
		waveOnly[static_cast<size_t>(base)].Rotation.y, waveOnly[static_cast<size_t>(base)].Rotation.z, waveOnly[static_cast<size_t>(base)].Rotation.w), 1e-5f)));
	CHECK(TurnDegrees(pose[static_cast<size_t>(top)].Rotation, glm::vec3(0.0f, 0.0f, 1.0f)) == doctest::Approx(45.0f).epsilon(0.001));

	SUBCASE("A skeleton made where a freed one was gets a mask of its own")
	{
		// The same storage for both, so the second skeleton has the first one's address for certain.
		std::optional<Skeleton> storage;
		storage.emplace(rig.GetJoints());
		std::vector<JointPose> restPose = storage->GetRestPose();
		AnimationLayers::Apply(*storage, upper, restPose);
		CHECK(upper.RuntimeMask[static_cast<size_t>(base)] == 0.0f);
		CHECK(upper.RuntimeMask[static_cast<size_t>(top)] == 1.0f);

		// Its root is named Top now: the mask "Top" takes both joints.
		std::vector<Joint> renamed = rig.GetJoints();
		std::swap(renamed[static_cast<size_t>(base)].Name, renamed[static_cast<size_t>(top)].Name);
		const Skeleton* before = &*storage;
		storage.emplace(std::move(renamed));
		REQUIRE(&*storage == before);
		restPose = storage->GetRestPose();
		AnimationLayers::Apply(*storage, upper, restPose);
		CHECK(upper.RuntimeMask == std::vector<float> { 1.0f, 1.0f });
	}

	SUBCASE("Weight blends between the pose under the layer and its clip")
	{
		upper.Weight = 0.5f;
		AnimationLayers::ComposePose(rig, player, layers, pose);
		CHECK(TurnDegrees(pose[static_cast<size_t>(top)].Rotation, glm::vec3(0.0f, 0.0f, 1.0f)) == doctest::Approx(22.5f).epsilon(0.001));
		upper.Weight = 0.0f;
		AnimationLayers::ComposePose(rig, player, layers, pose);
		CHECK(TurnDegrees(pose[static_cast<size_t>(top)].Rotation, glm::vec3(0.0f, 0.0f, 1.0f)) == doctest::Approx(0.0f).scale(1.0f));
	}

	SUBCASE("An additive layer adds its clip's movement from its first frame")
	{
		AnimationPlayer bending;
		bending.Play(bend, 0.0f, 1.0f);
		bending.SetTime(0.5f);		// 45 degrees
		upper.Blend = AnimationLayerBlend::Additive;
		upper.Mask.clear();
		AnimationLayers::ComposePose(rig, bending, layers, pose);
		CHECK(TurnDegrees(pose[static_cast<size_t>(top)].Rotation, glm::vec3(0.0f, 0.0f, 1.0f)) == doctest::Approx(90.0f).epsilon(0.001));
		upper.Weight = 0.5f;
		AnimationLayers::ComposePose(rig, bending, layers, pose);
		CHECK(TurnDegrees(pose[static_cast<size_t>(top)].Rotation, glm::vec3(0.0f, 0.0f, 1.0f)) == doctest::Approx(67.5f).epsilon(0.001));
	}

	SUBCASE("A layer fades in when played and out when stopped, then lets its clip go")
	{
		AnimationLayer fading;
		fading.Play(bend, 1.0f);
		CHECK(fading.GetShownWeight() == 0.0f);
		fading.UpdateFade(0.5f);
		CHECK(fading.GetShownWeight() == doctest::Approx(0.5f));
		fading.UpdateFade(1.0f);
		CHECK(fading.GetShownWeight() == 1.0f);
		fading.Weight = 0.8f;
		CHECK(fading.GetShownWeight() == doctest::Approx(0.8f));

		fading.Play(bend, 1.0f);			// The same clip, playing: nothing changes
		CHECK(fading.GetShownWeight() == doctest::Approx(0.8f));
		fading.Stop(0.5f);
		CHECK_FALSE(fading.UpdateFade(0.25f));
		CHECK(fading.GetShownWeight() == doctest::Approx(0.4f));
		CHECK(fading.UpdateFade(0.5f));
		CHECK_FALSE(fading.RuntimePlayer.GetClip());
		CHECK(fading.GetShownWeight() == 0.0f);

		fading.Play(wave, 0.0f);			// No fade: there at once
		CHECK(fading.GetShownWeight() == doctest::Approx(0.8f));
		fading.Stop(0.0f);
		CHECK_FALSE(fading.RuntimePlayer.GetClip());
	}

	SUBCASE("Nothing moves the skeleton without a clip anywhere")
	{
		AnimationPlayer idle;
		std::vector<AnimationLayer> none(1);
		CHECK_FALSE(AnimationLayers::ComposePose(rig, idle, none, pose));
		CHECK(pose.size() == rig.GetJointCount());
		CHECK(AnimationLayers::ComposePose(rig, idle, layers, pose));		// A layer alone moves it
	}
}

TEST_CASE("An Animator's layers play in the game and the preview, take scripts' clips, send their events, and are saved")
{
	const Ref<Mesh> mesh = LoadColumn();
	const Ref<AnimationClip> bend = mesh->GetSkin()->FindClip("Bend");
	Scene scene("Layered");
	Entity column = MakeAnimated(scene, mesh);
	AnimatorComponent& edited = column.GetComponent<AnimatorComponent>();
	edited.Clip = "Wave";
	AnimationLayer layer;
	layer.Name = "Upper Body";
	layer.Clip = "Bend";
	layer.Mask = { "Top" };
	layer.Loop = false;
	edited.Layers.push_back(layer);

	SUBCASE("Saved with the scene, and damaged layers are left out")
	{
		edited.Layers[0].Blend = AnimationLayerBlend::Additive;
		edited.Layers[0].Weight = 0.75f;
		edited.Layers[0].Speed = -2.0f;
		Json json = SceneSerializer::SerializeToJson(scene);
		Scene loaded("Loaded");
		REQUIRE(SceneSerializer::DeserializeFromJson(loaded, json));
		Entity copy = loaded.FindEntityByName("Column");
		REQUIRE(copy);
		const AnimatorComponent& read = copy.GetComponent<AnimatorComponent>();
		REQUIRE(read.Layers.size() == 1);
		CHECK(read.Layers[0] == edited.Layers[0]);

		for (Json& entity : json["Entities"])
		{
			if (!entity.contains("Animator"))
				continue;
			Json& layers = entity["Animator"]["Layers"];
			layers.push_back({ { "Name", "Upper Body" } });		// Another layer's name
			layers.push_back({ { "Name", "" } });				// No name
			layers.push_back(7);
			layers.push_back({ { "Name", "Wild" }, { "Weight", 9.0 }, { "Speed", -99.0 }, { "Blend", "Sideways" }, { "Mask", Json::array({ "Top", 3, "" }) } });
		}
		Scene damaged("Damaged");
		REQUIRE(SceneSerializer::DeserializeFromJson(damaged, json));
		Entity damagedColumn = damaged.FindEntityByName("Column");
		REQUIRE(damagedColumn);
		const AnimatorComponent& kept = damagedColumn.GetComponent<AnimatorComponent>();
		REQUIRE(kept.Layers.size() == 2);
		CHECK(kept.Layers[1].Name == "Wild");
		CHECK(kept.Layers[1].Weight == 1.0f);
		CHECK(kept.Layers[1].Speed == -AnimationPlayer::MaxSpeed);
		CHECK(kept.Layers[1].Blend == AnimationLayerBlend::Override);
		CHECK(kept.Layers[1].Mask == std::vector<std::string> { "Top" });
	}

	SUBCASE("In the game: the start clip plays on the layer, its events are sent, and scripts drive it")
	{
		bend->SetEvents({ { 1.0f, "halfway" } });
		std::vector<std::pair<std::string, std::string>> heard;
		const Scripting::ScriptEventListenerID listener = Scripting::AddScriptEventListener(
			[&](const std::string& event, const Scripting::ScriptValueList& values, const Scripting::ScriptEventDelivery&)
			{
				if (values.size() == 2 && std::holds_alternative<Scripting::ScriptEntity>(values[0].Data)
					&& std::get<Scripting::ScriptEntity>(values[0].Data).ID == column.GetUUID())
					heard.emplace_back(event, std::get<std::string>(values[1].Data));
			});

		scene.OnRuntimeStart();
		AnimatorComponent& animator = column.GetComponent<AnimatorComponent>();
		CHECK(animator.RuntimePlayer.GetClip() == mesh->GetSkin()->FindClip("Wave"));
		CHECK(animator.Layers[0].RuntimePlayer.GetClip() == bend);
		scene.OnUpdateRuntime(Timestep(0.5f));
		// The top is bent 45 degrees by the layer, while Wave turns the base.
		std::vector<JointPose> pose;
		AnimationLayers::ComposePose(*mesh->GetSkin()->Rig, animator.RuntimePlayer, animator.Layers, pose);
		CHECK(TurnDegrees(pose[static_cast<size_t>(mesh->GetSkin()->Rig->FindJoint("Top"))].Rotation, glm::vec3(0.0f, 0.0f, 1.0f))
			== doctest::Approx(45.0f).epsilon(0.001));
		scene.OnUpdateRuntime(Timestep(0.6f));
		CHECK(heard == std::vector<std::pair<std::string, std::string>> { { "halfway", "Bend" } });
		scene.OnUpdateRuntime(Timestep(1.0f));		// Bend (2 s, not looping on the layer) ends
		REQUIRE(heard.size() == 2);
		CHECK(heard[1] == std::make_pair(std::string("animation finished"), std::string("Bend")));

		Scripting::SetContextScene(&scene);
		const Scripting::AnimatorRef ref { Scripting::ScriptEntity(column) };
		CHECK(Scripting::Detail::AnimatorLayerNames(ref) == std::vector<std::string> { "Upper Body" });
		Scripting::Detail::AnimatorStopLayer(ref, "Upper Body", 0.5);
		scene.OnUpdateRuntime(Timestep(0.25f));
		CHECK(animator.Layers[0].GetShownWeight() == doctest::Approx(0.5f));
		scene.OnUpdateRuntime(Timestep(0.5f));
		CHECK_FALSE(animator.Layers[0].RuntimePlayer.GetClip());
		Scripting::Detail::AnimatorPlay(ref, "Wave", 0.0, "Upper Body");
		CHECK(animator.Layers[0].RuntimePlayer.GetClip() == mesh->GetSkin()->FindClip("Wave"));
		Scripting::Detail::AnimatorSetLayerWeight(ref, "Upper Body", 0.25);
		CHECK(animator.Layers[0].Weight == 0.25f);
		CHECK_THROWS_AS(Scripting::Detail::AnimatorPlay(ref, "Wave", 0.0, "Legs"), Scripting::ScriptValueError);
		CHECK_THROWS_AS(Scripting::Detail::AnimatorSetLayerWeight(ref, "Upper Body", 1.5), Scripting::ScriptValueError);
		CHECK_THROWS_AS(Scripting::Detail::AnimatorStopLayer(ref, "Upper Body", -1.0), Scripting::ScriptValueError);
		// A bone's place follows the layers too.
		const glm::vec3 tip = Scripting::Detail::BonePosition(ref, "Top");
		CHECK(std::isfinite(tip.x));
		Scripting::SetContextScene(nullptr);

		Scripting::RemoveScriptEventListener(listener);
		scene.OnRuntimeStop();
		bend->SetEvents({});
	}

	SUBCASE("The editor's preview plays layers' start clips and follows a change of one")
	{
		edited.RuntimePreview = true;
		scene.OnUpdateEditor(Timestep(0.25f));
		CHECK(edited.Layers[0].RuntimePlayer.GetClip() == bend);
		edited.Layers[0].Clip = "Wave";
		scene.OnUpdateEditor(Timestep(0.25f));
		CHECK(edited.Layers[0].RuntimePlayer.GetClip() == mesh->GetSkin()->FindClip("Wave"));
		CHECK_FALSE(edited.RuntimeSkinMatrices.empty());
	}
}

TEST_CASE("Blend spaces: weights along one parameter or two, clips kept in step, events from the clip that shows most")
{
	const Ref<Mesh> mesh = LoadColumn();
	const MeshSkin& skin = *mesh->GetSkin();
	BlendSpace line;
	line.Name = "Line";
	line.Points = { { "Wave", { 0.0f, 0.0f } }, { "Bend", { 1.0f, 0.0f } }, { "Missing", { 2.0f, 0.0f } } };
	const Ref<BlendSpaceMotion> motion = BlendSpaceMotion::Create(line, skin.Clips);
	REQUIRE(motion);
	CHECK(motion->GetCount() == 2);		// The point whose clip the model doesn't have is left out

	std::vector<float> weights;
	motion->ComputeWeights({ 0.25f, 0.0f }, weights);
	CHECK(weights[0] == doctest::Approx(0.75f));
	CHECK(weights[1] == doctest::Approx(0.25f));
	CHECK(motion->GetDuration(weights) == doctest::Approx(0.75f * 1.0f + 0.25f * 2.0f));
	motion->ComputeWeights({ -5.0f, 0.0f }, weights);
	CHECK(weights == std::vector<float> { 1.0f, 0.0f });	// Held to the ends
	motion->ComputeWeights({ 9.0f, 0.0f }, weights);
	CHECK(weights == std::vector<float> { 0.0f, 1.0f });
	motion->ComputeWeights({ std::numeric_limits<float>::quiet_NaN(), 0.0f }, weights);
	CHECK(weights == std::vector<float> { 1.0f, 0.0f });

	BlendSpace nothing;
	nothing.Points = { { "Missing", { 0.0f, 0.0f } } };
	CHECK_FALSE(BlendSpaceMotion::Create(nothing, skin.Clips));

	SUBCASE("2D: each point alone at its own place, and a blend that adds up to 1 between them")
	{
		BlendSpace plane;
		plane.TwoD = true;
		plane.Points = { { "Wave", { 0.0f, 0.0f } }, { "Bend", { 1.0f, 0.0f } }, { "Wave", { 0.0f, 1.0f } } };
		const Ref<BlendSpaceMotion> grid = BlendSpaceMotion::Create(plane, skin.Clips);
		REQUIRE(grid);
		grid->ComputeWeights({ 1.0f, 0.0f }, weights);
		CHECK(weights[1] == doctest::Approx(1.0f));
		CHECK(weights[0] == doctest::Approx(0.0f));
		grid->ComputeWeights({ 0.0f, 1.0f }, weights);
		CHECK(weights[2] == doctest::Approx(1.0f));
		grid->ComputeWeights({ 0.3f, 0.3f }, weights);
		CHECK(weights[0] + weights[1] + weights[2] == doctest::Approx(1.0f));
		CHECK(weights[1] == doctest::Approx(weights[2]));	// The same distance from both
		CHECK(weights[0] > weights[1]);
	}

	SUBCASE("A player keeps the clips in step: halfway through the round, each is halfway through itself")
	{
		AnimationPlayer player;
		player.SetBlendInput({ 0.5f, 0.0f });		// Half Wave (1 s), half Bend (2 s): a 1.5 s round
		player.Play(motion, 0.0f, 1.0f);
		CHECK(player.GetMotionName() == "Line");
		CHECK_FALSE(player.GetClip());
		CHECK(player.GetDuration() == doctest::Approx(1.5f));
		player.Update(0.75f, 1.0f, true);
		CHECK(player.GetTime() == doctest::Approx(0.75f));
		// The top joint: Bend at 1 s turns it 90 degrees about z; Wave leaves it; half of each is 45.
		const size_t top = static_cast<size_t>(skin.Rig->FindJoint("Top"));
		player.ComputePose(*skin.Rig);
		CHECK(TurnDegrees(player.GetPose()[top].Rotation, glm::vec3(0.0f, 0.0f, 1.0f)) == doctest::Approx(45.0f).epsilon(0.001));

		player.SetBlendInput({ 1.0f, 0.0f });		// All Bend: the same share of the round is Bend at 1 s
		std::vector<glm::mat4> matrices;
		REQUIRE(player.ComputeSkinMatrices(*skin.Rig, matrices));
		CHECK(BendDegrees(matrices) == doctest::Approx(90.0f).epsilon(0.001));

		// Bend's events are sent while it shows most, under its own name.
		const Ref<AnimationClip> bend = skin.FindClip("Bend");
		bend->SetEvents({ { 1.5f, "late" } });
		std::vector<const AnimationEvent*> heard;
		player.Update(0.6f, 1.0f, true, &heard);	// The round is 2 s now: from 1 s of Bend to 1.6 s
		REQUIRE(heard.size() == 1);
		CHECK(heard[0]->Name == "late");
		CHECK(player.GetEventClip() == bend);
		bend->SetEvents({});

		// A crossfade from the space to a clip, and back.
		player.Play(skin.FindClip("Wave"), 0.5f, 1.0f);
		player.Update(0.25f, 1.0f, true);
		CHECK(player.ComputeSkinMatrices(*skin.Rig, matrices));
		player.Play(motion, 0.5f, 1.0f);
		player.Update(0.25f, 1.0f, true);
		CHECK(player.ComputeSkinMatrices(*skin.Rig, matrices));
		CHECK(player.GetMotionName() == "Line");
	}

	SUBCASE("A blend space that doesn't loop ends once, at the end of its round")
	{
		AnimationPlayer player;
		player.SetBlendInput({ 0.0f, 0.0f });		// All Wave: a 1 s round
		player.Play(motion, 0.0f, 1.0f);
		CHECK_FALSE(player.Update(0.5f, 1.0f, false));
		CHECK(player.Update(0.6f, 1.0f, false));
		CHECK_FALSE(player.IsPlaying());
	}
}

TEST_CASE("An Animator plays blend spaces by name, by its parameters, and saves both")
{
	const Ref<Mesh> mesh = LoadColumn();
	Scene scene("Blended");
	Entity column = MakeAnimated(scene, mesh);
	AnimatorComponent& edited = column.GetComponent<AnimatorComponent>();
	edited.Parameters = { { "speed", 1.0f } };
	BlendSpace space;
	space.Name = "Locomotion";
	space.ParameterX = "speed";
	space.Points = { { "Wave", { 0.0f, 0.0f } }, { "Bend", { 1.0f, 0.0f } } };
	edited.BlendSpaces = { space };
	edited.Clip = "Locomotion";

	SUBCASE("Saved with the scene, and damaged entries are left out")
	{
		Json json = SceneSerializer::SerializeToJson(scene);
		Scene loaded("Loaded");
		REQUIRE(SceneSerializer::DeserializeFromJson(loaded, json));
		Entity copy = loaded.FindEntityByName("Column");
		REQUIRE(copy);
		const AnimatorComponent& read = copy.GetComponent<AnimatorComponent>();
		CHECK(read.Parameters == edited.Parameters);
		CHECK(read.BlendSpaces == edited.BlendSpaces);

		for (Json& entity : json["Entities"])
		{
			if (!entity.contains("Animator"))
				continue;
			Json& animator = entity["Animator"];
			animator["Parameters"].push_back({ { "Name", "speed" } });		// Another's name
			animator["Parameters"].push_back({ { "Value", 3.0 } });			// No name
			animator["Parameters"].push_back({ { "Name", "direction" }, { "Value", "left" } });
			animator["BlendSpaces"].push_back({ { "Name", "Locomotion" } });
			animator["BlendSpaces"].push_back({ { "Name", "Strafe" }, { "TwoD", true },
				{ "Points", Json::array({ { { "Clip", "Wave" }, { "X", 1.0 }, { "Y", "up" } }, { { "Clip", "" } }, 4, { { "Clip", "Bend" }, { "X", -1.0 }, { "Y", 1.0 } } }) } });
		}
		Scene damaged("Damaged");
		REQUIRE(SceneSerializer::DeserializeFromJson(damaged, json));
		Entity damagedColumn = damaged.FindEntityByName("Column");
		REQUIRE(damagedColumn);
		const AnimatorComponent& kept = damagedColumn.GetComponent<AnimatorComponent>();
		REQUIRE(kept.Parameters.size() == 2);
		CHECK(kept.Parameters[1].Name == "direction");
		CHECK(kept.Parameters[1].Value == 0.0f);
		REQUIRE(kept.BlendSpaces.size() == 2);
		CHECK(kept.BlendSpaces[1].TwoD);
		REQUIRE(kept.BlendSpaces[1].Points.size() == 2);	// "up" isn't a number, so that point keeps y 0
		CHECK(kept.BlendSpaces[1].Points[0].Position == glm::vec2(1.0f, 0.0f));
		CHECK(kept.BlendSpaces[1].Points[1].Clip == "Bend");
	}

	SUBCASE("In the game: the start blend space plays by its parameter, which scripts set")
	{
		scene.OnRuntimeStart();
		AnimatorComponent& animator = column.GetComponent<AnimatorComponent>();
		CHECK(animator.RuntimePlayer.GetMotionName() == "Locomotion");
		scene.OnUpdateRuntime(Timestep(1.0f));		// speed 1: all Bend, 1 s in
		CHECK(BendDegrees(animator.RuntimeSkinMatrices) == doctest::Approx(90.0f).epsilon(0.001));

		Scripting::SetContextScene(&scene);
		const Scripting::AnimatorRef ref { Scripting::ScriptEntity(column) };
		CHECK(Scripting::Detail::AnimatorGetParameter(ref, "speed") == 1.0f);
		Scripting::Detail::AnimatorSetParameter(ref, "speed", 0.0);
		scene.OnUpdateRuntime(Timestep(0.0f));
		CHECK(BendDegrees(animator.RuntimeSkinMatrices) == doctest::Approx(0.0f).scale(1.0f));	// All Wave: the top doesn't bend
		CHECK_THROWS_AS(Scripting::Detail::AnimatorSetParameter(ref, "sped", 1.0), Scripting::ScriptValueError);
		CHECK_THROWS_AS(Scripting::Detail::AnimatorSetParameter(ref, "speed", std::numeric_limits<double>::infinity()), Scripting::ScriptValueError);
		CHECK(Scripting::Detail::AnimatorBlendSpaceNames(ref) == std::vector<std::string> { "Locomotion" });

		// Playing it by name again changes nothing; a clip by name crossfades to the clip.
		Scripting::Detail::AnimatorPlay(ref, "Locomotion", 0.2);
		CHECK(animator.RuntimePlayer.GetTime() > 0.0f);
		Scripting::Detail::AnimatorPlay(ref, "Bend", 0.2);
		CHECK(animator.RuntimePlayer.GetMotionName() == "Bend");
		CHECK_THROWS_AS(Scripting::Detail::AnimatorPlay(ref, "Strafe", 0.2), Scripting::ScriptValueError);
		Scripting::SetContextScene(nullptr);
		scene.OnRuntimeStop();
	}

	SUBCASE("The editor's preview uses the parameters' Inspector values, and follows an edit of the space")
	{
		edited.RuntimePreview = true;
		edited.Parameters[0].Value = 1.0f;
		scene.OnUpdateEditor(Timestep(1.0f));
		CHECK(BendDegrees(edited.RuntimeSkinMatrices) == doctest::Approx(90.0f).epsilon(0.001));
		edited.Parameters[0].Value = 0.0f;
		scene.OnUpdateEditor(Timestep(0.0f));
		CHECK(BendDegrees(edited.RuntimeSkinMatrices) == doctest::Approx(0.0f).scale(1.0f));
		edited.BlendSpaces[0].Points[0].Clip = "Bend";		// Both points Bend now: the preview starts the edited space
		scene.OnUpdateEditor(Timestep(0.5f));
		REQUIRE(edited.RuntimePlayer.GetBlendSpace());
		CHECK(edited.RuntimePlayer.GetBlendSpace()->GetClip(0)->GetName() == "Bend");
		CHECK(BendDegrees(edited.RuntimeSkinMatrices) == doctest::Approx(45.0f).epsilon(0.001));	// 0.5 s of Bend
	}
}

TEST_CASE("An Animator's state machine starts in its start state, moves on transitions' conditions and exit times, and uses up triggers")
{
	const Ref<Mesh> mesh = LoadColumn();
	Scene scene("States");
	Entity column = MakeAnimated(scene, mesh);
	AnimatorComponent& edited = column.GetComponent<AnimatorComponent>();
	edited.Parameters = { { "speed", 0.0f, AnimatorParameterType::Number }, { "grounded", 1.0f, AnimatorParameterType::Flag },
		{ "jump", 0.0f, AnimatorParameterType::Trigger } };
	AnimationState idle;
	idle.Name = "Idle";
	idle.Motion = "Wave";
	AnimationState walk;
	walk.Name = "Walk";
	walk.Motion = "Bend";
	AnimationState jump;
	jump.Name = "Jump";
	jump.Motion = "Bend";
	jump.Loop = false;
	edited.States = { idle, walk, jump };
	edited.StartState = "Idle";
	AnimationTransition toWalk;
	toWalk.From = "Idle";
	toWalk.To = "Walk";
	toWalk.Fade = 0.0f;
	toWalk.Conditions = { { "speed", TransitionTest::Greater, 0.5f } };
	AnimationTransition toIdle;
	toIdle.From = "Walk";
	toIdle.To = "Idle";
	toIdle.Fade = 0.0f;
	toIdle.Conditions = { { "speed", TransitionTest::Less, 0.5f } };
	AnimationTransition anyJump;		// From any state
	anyJump.To = "Jump";
	anyJump.Fade = 0.0f;
	anyJump.Conditions = { { "jump", TransitionTest::Triggered, 0.0f }, { "grounded", TransitionTest::IsTrue, 0.0f } };
	AnimationTransition landed;			// Once the jump's clip has played through
	landed.From = "Jump";
	landed.To = "Idle";
	landed.Fade = 0.0f;
	landed.HasExitTime = true;
	landed.ExitTime = 1.0f;
	edited.Transitions = { toWalk, toIdle, anyJump, landed };

	SUBCASE("Saved with the scene, damaged entries left out")
	{
		Json json = SceneSerializer::SerializeToJson(scene);
		Scene loaded("Loaded");
		REQUIRE(SceneSerializer::DeserializeFromJson(loaded, json));
		Entity copy = loaded.FindEntityByName("Column");
		REQUIRE(copy);
		const AnimatorComponent& read = copy.GetComponent<AnimatorComponent>();
		CHECK(read.States == edited.States);
		CHECK(read.Transitions == edited.Transitions);
		CHECK(read.StartState == "Idle");
		CHECK(read.Parameters == edited.Parameters);

		for (Json& entity : json["Entities"])
		{
			if (!entity.contains("Animator"))
				continue;
			Json& animator = entity["Animator"];
			animator["States"].push_back({ { "Name", "Idle" } });			// Another's name
			animator["States"].push_back({ { "Name", "Run" }, { "Speed", 99.0 }, { "Position", { "a", 2 } } });
			animator["Transitions"].push_back({ { "From", "Idle" } });		// Going nowhere
			animator["Transitions"].push_back({ { "To", "Run" }, { "Fade", -3.0 },
				{ "Conditions", Json::array({ { { "Parameter", "speed" }, { "Test", "Sideways" } }, { { "Parameter", "speed" }, { "Test", "Less" }, { "Value", 2.0 } } }) } });
			animator["Parameters"].push_back({ { "Name", "kind" }, { "Type", "Colour" }, { "Value", 3.0 } });
		}
		Scene damaged("Damaged");
		REQUIRE(SceneSerializer::DeserializeFromJson(damaged, json));
		Entity damagedColumn = damaged.FindEntityByName("Column");
		REQUIRE(damagedColumn);
		const AnimatorComponent& kept = damagedColumn.GetComponent<AnimatorComponent>();
		REQUIRE(kept.States.size() == 4);
		CHECK(kept.States[3].Name == "Run");
		CHECK(kept.States[3].Speed == AnimationPlayer::MaxSpeed);
		REQUIRE(kept.Transitions.size() == 5);
		CHECK(kept.Transitions[4].Fade == 0.0f);
		REQUIRE(kept.Transitions[4].Conditions.size() == 1);
		CHECK(kept.Transitions[4].Conditions[0].Test == TransitionTest::Less);
		REQUIRE(kept.Parameters.size() == 4);
		CHECK(kept.Parameters[3].Type == AnimatorParameterType::Number);	// An unknown type keeps the default
	}

	SUBCASE("In the game")
	{
		std::vector<std::pair<std::string, std::string>> changes;
		const Scripting::ScriptEventListenerID listener = Scripting::AddScriptEventListener(
			[&](const std::string& event, const Scripting::ScriptValueList& values, const Scripting::ScriptEventDelivery&)
			{
				if (event == "animation state changed" && values.size() == 3)
					changes.emplace_back(std::get<std::string>(values[1].Data), std::get<std::string>(values[2].Data));
			});
		scene.OnRuntimeStart();
		AnimatorComponent& animator = column.GetComponent<AnimatorComponent>();
		Scripting::SetContextScene(&scene);
		const Scripting::AnimatorRef ref { Scripting::ScriptEntity(column) };
		CHECK(Scripting::Detail::AnimatorState(ref) == "Idle");
		CHECK(animator.RuntimePlayer.GetMotionName() == "Wave");

		scene.OnUpdateRuntime(Timestep(0.1f));
		CHECK(Scripting::Detail::AnimatorState(ref) == "Idle");
		Scripting::Detail::AnimatorSetParameter(ref, "speed", 2.0);
		scene.OnUpdateRuntime(Timestep(0.1f));
		CHECK(Scripting::Detail::AnimatorState(ref) == "Walk");
		CHECK(animator.RuntimePlayer.GetMotionName() == "Bend");
		REQUIRE(changes.size() == 1);
		CHECK(changes[0] == std::make_pair(std::string("Walk"), std::string("Idle")));

		// A trigger, from any state; it's used up, so the jump happens once.
		Scripting::Detail::AnimatorSetTrigger(ref, "jump", true);
		scene.OnUpdateRuntime(Timestep(0.1f));
		CHECK(Scripting::Detail::AnimatorState(ref) == "Jump");
		CHECK(Scripting::Detail::AnimatorGetParameter(ref, "jump") == 0.0f);
		// The exit time: Bend (2 s) plays through before the jump lands.
		scene.OnUpdateRuntime(Timestep(1.0f));
		CHECK(Scripting::Detail::AnimatorState(ref) == "Jump");
		scene.OnUpdateRuntime(Timestep(1.1f));
		scene.OnUpdateRuntime(Timestep(0.0f));
		CHECK(Scripting::Detail::AnimatorState(ref) == "Idle");
		// speed is still 2: on to Walk the next frame.
		scene.OnUpdateRuntime(Timestep(0.1f));
		CHECK(Scripting::Detail::AnimatorState(ref) == "Walk");

		// A trigger that a flag blocks waits, set, until it can be used.
		Scripting::Detail::AnimatorSetFlag(ref, "grounded", false);
		Scripting::Detail::AnimatorSetTrigger(ref, "jump", true);
		scene.OnUpdateRuntime(Timestep(0.1f));
		CHECK(Scripting::Detail::AnimatorState(ref) == "Walk");
		CHECK(Scripting::Detail::AnimatorGetParameter(ref, "jump") == 1.0f);
		Scripting::Detail::AnimatorSetTrigger(ref, "jump", false);		// reset_trigger
		Scripting::Detail::AnimatorSetFlag(ref, "grounded", true);
		scene.OnUpdateRuntime(Timestep(0.1f));
		CHECK(Scripting::Detail::AnimatorState(ref) == "Walk");

		// Scripts: a state by name goes there; a clip by name leaves the machine.
		Scripting::Detail::AnimatorPlay(ref, "Idle", 0.0);
		CHECK(Scripting::Detail::AnimatorState(ref) == "Idle");
		Scripting::Detail::AnimatorPlay(ref, "Wave", 0.0);
		CHECK(Scripting::Detail::AnimatorState(ref).empty());
		scene.OnUpdateRuntime(Timestep(0.1f));
		CHECK(Scripting::Detail::AnimatorState(ref).empty());		// No transitions without a state
		CHECK(Scripting::Detail::AnimatorStateNames(ref) == std::vector<std::string> { "Idle", "Walk", "Jump" });

		// Each parameter is set the way its type is.
		CHECK_THROWS_AS(Scripting::Detail::AnimatorSetParameter(ref, "jump", 1.0), Scripting::ScriptValueError);
		CHECK_THROWS_AS(Scripting::Detail::AnimatorSetFlag(ref, "speed", true), Scripting::ScriptValueError);
		CHECK_THROWS_AS(Scripting::Detail::AnimatorSetTrigger(ref, "grounded", true), Scripting::ScriptValueError);
		Scripting::Detail::AnimatorSetParameter(ref, "grounded", 5.0);
		CHECK(Scripting::Detail::AnimatorGetParameter(ref, "grounded") == 1.0f);
		Scripting::SetContextScene(nullptr);
		Scripting::RemoveScriptEventListener(listener);
		scene.OnRuntimeStop();
	}

	SUBCASE("The editor's preview runs the machine on the Inspector's values, and follows an edit of its state")
	{
		edited.RuntimePreview = true;
		scene.OnUpdateEditor(Timestep(0.1f));
		CHECK(edited.RuntimeState == 0);
		edited.Parameters[0].Value = 1.0f;
		scene.OnUpdateEditor(Timestep(0.1f));
		CHECK(edited.RuntimeState == 1);
		edited.States[1].Motion = "Wave";
		scene.OnUpdateEditor(Timestep(0.1f));
		CHECK(edited.RuntimePlayer.GetMotionName() == "Wave");
		// A trigger set by hand in the Preview is used by its transition, not cleared by the frame.
		edited.RuntimeParameters[2] = 1.0f;
		scene.OnUpdateEditor(Timestep(0.1f));
		CHECK(edited.RuntimeState == 2);
	}
}

TEST_CASE("The engine's own event names can't name animation events")
{
	CHECK(Scripting::IsEngineEventName("animation finished"));
	CHECK(Scripting::IsEngineEventName("Collided"));
	CHECK(Scripting::IsEngineEventName("UPDATE"));
	CHECK_FALSE(Scripting::IsEngineEventName("footstep"));
	CHECK_FALSE(Scripting::IsEngineEventName("collided twice"));
}

namespace {

	// Degrees the entity is turned about up, from where its +Z points.
	float YawDegrees(Scene& scene, Entity entity)
	{
		const glm::vec3 forward = glm::vec3(scene.GetWorldTransform(entity) * glm::vec4(0.0f, 0.0f, 1.0f, 0.0f));
		return glm::degrees(std::atan2(forward.x, forward.z));
	}

}

TEST_CASE("Root motion takes the root bone's movement out of the clip and gives it to the entity")
{
	const Ref<Mesh> mesh = LoadColumn();
	const MeshSkin& skin = *mesh->GetSkin();
	const Ref<AnimationClip> walk = skin.FindClip("Walk");
	REQUIRE(walk);

	SUBCASE("A twist is the part of a turn about one axis")
	{
		const glm::vec3 up(0.0f, 1.0f, 0.0f);
		CHECK(glm::degrees(TwistAngle(glm::angleAxis(glm::radians(60.0f), up), up)) == doctest::Approx(60.0f));
		CHECK(glm::degrees(TwistAngle(glm::angleAxis(glm::radians(-150.0f), up), up)) == doctest::Approx(-150.0f));
		// -q is the same turn as q.
		CHECK(glm::degrees(TwistAngle(-glm::angleAxis(glm::radians(60.0f), up), up)) == doctest::Approx(60.0f));
		// A lean about X has no twist about up; a lean on top of a turn keeps the turn.
		CHECK(TwistAngle(glm::angleAxis(glm::radians(30.0f), glm::vec3(1.0f, 0.0f, 0.0f)), up) == doctest::Approx(0.0f).scale(1.0f));
		const glm::quat leaned = glm::angleAxis(glm::radians(20.0f), glm::vec3(1.0f, 0.0f, 0.0f)) * glm::angleAxis(glm::radians(45.0f), up);
		CHECK(glm::degrees(TwistAngle(leaned, up)) == doctest::Approx(45.0f).epsilon(0.05));
	}

	SUBCASE("The player measures each step in the root's facing where the step began, round the clip's end as it loops")
	{
		AnimatorComponent animator;
		animator.RootMotion = true;
		const RootMotionJoint root = AnimatorSystem::FindRootMotionJoint(animator, *skin.Rig);
		REQUIRE(root.Joint == 0);					// "Base", the first root bone
		AnimationPlayer player;
		player.SetRootMotionJoint(root);
		player.Play(walk);

		player.Update(0.5f, 1.0f, true);
		CHECK(player.GetRootMotion().Translation.z == doctest::Approx(1.0f));
		CHECK(player.GetRootMotion().Translation.x == doctest::Approx(0.0f).scale(1.0f));
		CHECK(glm::degrees(player.GetRootMotion().Yaw) == doctest::Approx(45.0f));
		// Facing 45 degrees, the root's step along +Z is ahead and to the left of where it faces.
		player.Update(0.5f, 1.0f, true);
		CHECK(player.GetRootMotion().Translation.x == doctest::Approx(-std::sqrt(0.5f)));
		CHECK(player.GetRootMotion().Translation.z == doctest::Approx(std::sqrt(0.5f)));
		CHECK(glm::degrees(player.GetRootMotion().Yaw) == doctest::Approx(45.0f));

		// One long step goes round the end: half a clip, then a whole one.
		player.Play(walk);
		player.SetTime(0.0f);
		player.Update(1.5f, 1.0f, true);
		CHECK(player.GetTime() == doctest::Approx(0.5f));
		CHECK(player.GetRootMotion().Translation.z == doctest::Approx(3.0f));
		CHECK(glm::degrees(player.GetRootMotion().Yaw) == doctest::Approx(135.0f));

		// Backward walks back; a frame that doesn't play (paused, or no root) moves nothing.
		player.Update(0.25f, -1.0f, true);
		CHECK(player.GetRootMotion().Translation.z < 0.0f);
		player.Pause();
		player.Update(0.25f, 1.0f, true);
		CHECK(player.GetRootMotion().Translation == glm::vec3(0.0f));
		CHECK(player.GetRootMotion().Yaw == 0.0f);
		player.Resume();
		player.SetRootMotionJoint(RootMotionJoint());
		player.Update(0.25f, 1.0f, true);
		CHECK(player.GetRootMotion().Translation == glm::vec3(0.0f));

		// Without RootMotion, or a bone the skeleton doesn't have, there's no root.
		animator.RootBone = "Tail";
		CHECK(AnimatorSystem::FindRootMotionJoint(animator, *skin.Rig).Joint == -1);
		animator.RootBone = "Top";
		CHECK(AnimatorSystem::FindRootMotionJoint(animator, *skin.Rig).Joint == 1);
		animator.RootMotion = false;
		CHECK(AnimatorSystem::FindRootMotionJoint(animator, *skin.Rig).Joint == -1);
	}

	Scene scene;
	Entity column = MakeAnimated(scene, mesh);
	column.GetTransform().Translation = glm::vec3(1.0f, 0.0f, 0.0f);
	AnimatorComponent& animator = column.GetComponent<AnimatorComponent>();
	animator.Clip = "Walk";
	animator.Loop = false;
	animator.RootMotion = true;

	SUBCASE("In the game the entity walks and turns, and the model plays in place")
	{
		scene.OnRuntimeStart();
		for (int frame = 0; frame < 70; frame++)
			scene.OnUpdateRuntime(Timestep(1.0f / 60.0f));
		const glm::vec3 position = scene.GetWorldPosition(column);
		CHECK(position.x == doctest::Approx(1.0f));
		CHECK(position.y == doctest::Approx(0.0f).scale(1.0f));
		CHECK(position.z == doctest::Approx(2.0f).epsilon(0.001));
		CHECK(YawDegrees(scene, column) == doctest::Approx(90.0f).epsilon(0.001));
		// The column stands straight up from the entity: Base's move and turn came off the pose.
		const AnimatorComponent& running = column.GetComponent<AnimatorComponent>();
		CHECK(TopOfColumn(running.RuntimeSkinMatrices).x == doctest::Approx(0.0f).scale(1.0f));
		CHECK(TopOfColumn(running.RuntimeSkinMatrices).z == doctest::Approx(0.0f).scale(1.0f));
		// Base is back at its rest pose, to rounding (an optimized build fuses the arithmetic differently).
		for (int c = 0; c < 4; c++)
		{
			for (int r = 0; r < 4; r++)
				CHECK(running.RuntimeSkinMatrices[0][c][r] == doctest::Approx(c == r ? 1.0f : 0.0f).scale(1.0f));
		}
		scene.OnRuntimeStop();
	}

	SUBCASE("Off, the model walks away from the entity; up and down follows RootMotionY")
	{
		animator.RootMotion = false;
		scene.OnRuntimeStart();
		scene.OnUpdateRuntime(Timestep(1.0f));
		CHECK(scene.GetWorldPosition(column) == glm::vec3(1.0f, 0.0f, 0.0f));
		CHECK(TopOfColumn(column.GetComponent<AnimatorComponent>().RuntimeSkinMatrices).z == doctest::Approx(2.0f));
		scene.OnRuntimeStop();

		// "Wave" lifts Base 0.5 m at 0.5 s: along the ground only, the model's Base rises; with RootMotionY, the entity does.
		animator.RootMotion = true;
		animator.Clip = "Wave";
		scene.OnRuntimeStart();
		scene.OnUpdateRuntime(Timestep(0.6f));
		CHECK(scene.GetWorldPosition(column).y == doctest::Approx(0.0f).scale(1.0f));
		CHECK(column.GetComponent<AnimatorComponent>().RuntimeSkinMatrices[0][3].y == doctest::Approx(0.5f));
		scene.OnRuntimeStop();
		column.GetComponent<AnimatorComponent>().RootMotionY = true;
		scene.OnRuntimeStart();
		scene.OnUpdateRuntime(Timestep(0.6f));
		CHECK(scene.GetWorldPosition(column).y == doctest::Approx(0.5f));
		CHECK(column.GetComponent<AnimatorComponent>().RuntimeSkinMatrices[0][3].y == doctest::Approx(0.0f).scale(1.0f));
		scene.OnRuntimeStop();
	}

	SUBCASE("The editor's preview plays in place without moving the entity")
	{
		animator.RuntimePreview = true;
		scene.OnUpdateEditor(Timestep(0.5f));
		scene.OnUpdateEditor(Timestep(0.5f));
		CHECK(scene.GetWorldPosition(column) == glm::vec3(1.0f, 0.0f, 0.0f));
		CHECK(TopOfColumn(animator.RuntimeSkinMatrices).z == doctest::Approx(0.0f).scale(1.0f));
		CHECK(animator.RuntimePlayer.GetTime() > 0.0f);
	}

	SUBCASE("A dynamic body is moved by its velocity")
	{
		column.AddComponent<RigidBodyComponent>().GravityScale = 0.0f;
		column.AddComponent<BoxColliderComponent>().HalfExtents = glm::vec3(0.25f, 1.0f, 0.25f);
		animator.Clip = "Walk";
		animator.Loop = true;
		scene.OnRuntimeStart();
		const float timestep = scene.GetSettings().FixedTimestep;
		for (int frame = 0; frame < 6; frame++)
			scene.OnUpdateRuntime(Timestep(timestep));
		const glm::vec3 velocity = scene.GetPhysicsWorld()->GetLinearVelocity(column);
		CHECK(glm::length(glm::vec2(velocity.x, velocity.z)) == doctest::Approx(2.0f).epsilon(0.05));
		CHECK(scene.GetWorldPosition(column).z > 0.1f);
		CHECK(YawDegrees(scene, column) > 5.0f);
		// A clip that stops stops the body.
		column.GetComponent<AnimatorComponent>().RuntimePlayer.Pause();
		scene.OnUpdateRuntime(Timestep(timestep));
		const glm::vec3 stopped = scene.GetPhysicsWorld()->GetLinearVelocity(column);
		CHECK(glm::length(glm::vec2(stopped.x, stopped.z)) == doctest::Approx(0.0f).scale(1.0f));
		scene.OnRuntimeStop();
	}

	SUBCASE("A character controller walks by it, so a wall still stops it")
	{
		CharacterControllerComponent& controller = column.AddComponent<CharacterControllerComponent>();
		controller.GravityScale = 0.0f;
		// A wall across the column's way, its face at z = 0.8.
		Entity wall = scene.CreateEntity("Wall");
		wall.GetTransform().Translation = { 1.0f, 1.0f, 1.0f };
		wall.AddComponent<RigidBodyComponent>().Type = RigidBodyType::Static;
		wall.AddComponent<BoxColliderComponent>().HalfExtents = glm::vec3(5.0f, 5.0f, 0.2f);
		animator.Clip = "Walk";
		animator.Loop = true;
		scene.OnRuntimeStart();
		const float timestep = scene.GetSettings().FixedTimestep;
		for (int frame = 0; frame < 6; frame++)
			scene.OnUpdateRuntime(Timestep(timestep));
		const CharacterControllerComponent& walking = column.GetComponent<CharacterControllerComponent>();
		CHECK(glm::length(glm::vec2(walking.RuntimeVelocity.x, walking.RuntimeVelocity.z)) == doctest::Approx(2.0f).epsilon(0.05));
		CHECK(scene.GetWorldPosition(column).z > 0.1f);
		CHECK(YawDegrees(scene, column) > 5.0f);
		for (int frame = 0; frame < 60; frame++)
			scene.OnUpdateRuntime(Timestep(timestep));
		// The clip walks on, but the column's side (0.3 m out) stays at the wall.
		CHECK(scene.GetWorldPosition(column).z < 0.51f);
		CHECK(scene.GetWorldPosition(column).z > 0.45f);
		scene.OnRuntimeStop();
	}

	SUBCASE("It saves, and a damaged file keeps the defaults")
	{
		animator.RootBone = "Base";
		animator.RootMotionY = true;
		const Json json = SceneSerializer::SerializeToJson(scene);
		Scene loaded("Loaded");
		REQUIRE(SceneSerializer::DeserializeFromJson(loaded, json));
		Entity readColumn = loaded.FindEntityByName("Column");
		REQUIRE(readColumn);
		const AnimatorComponent& read = readColumn.GetComponent<AnimatorComponent>();
		CHECK(read.RootMotion);
		CHECK(read.RootBone == "Base");
		CHECK(read.RootMotionY);

		Json damaged = json;
		for (Json& entityJson : damaged["Entities"])
		{
			if (entityJson.contains("Animator"))
			{
				entityJson["Animator"]["RootMotion"] = "yes";
				entityJson["Animator"]["RootBone"] = 7;
			}
		}
		Scene broken("Broken");
		REQUIRE(SceneSerializer::DeserializeFromJson(broken, damaged));
		Entity brokenColumn = broken.FindEntityByName("Column");
		REQUIRE(brokenColumn);
		const AnimatorComponent& kept = brokenColumn.GetComponent<AnimatorComponent>();
		CHECK_FALSE(kept.RootMotion);
		CHECK(kept.RootBone.empty());
		CHECK(kept.RootMotionY);
	}
}
