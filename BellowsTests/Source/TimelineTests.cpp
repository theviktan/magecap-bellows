#include <doctest/doctest.h>

#include "TestUtilities.h"

#include "Bellows/Animation/Timeline.h"
#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Asset/MeshImporter.h"
#include "Bellows/Core/FileSystem.h"
#include "Bellows/Scene/Components.h"
#include "Bellows/Scene/Entity.h"
#include "Bellows/Scene/Scene.h"
#include "Bellows/Scene/SceneSerializer.h"
#include "Bellows/Scene/TimelineSystem.h"
#include "Bellows/Scripting/ScriptApi.h"

#include <filesystem>
#include <string>
#include <utility>
#include <vector>

using namespace Bellows;

namespace {

	constexpr float c_Frame = 1.0f / 60.0f;

	TimelineTrack PropertyTrack(const char* target, const char* property, std::vector<TimelineKey> keys)
	{
		TimelineTrack track;
		track.Target = target;
		track.Property = property;
		track.Keys = std::move(keys);
		return track;
	}

	TimelineTrack EventTrack(std::vector<std::pair<float, const char*>> events)
	{
		TimelineTrack track;
		track.Type = TimelineTrackType::Event;
		for (const auto& [time, name] : events)
		{
			TimelineKey key;
			key.Time = time;
			key.Text = name;
			track.Keys.push_back(key);
		}
		return track;
	}

	TimelineKey Key(float time, glm::vec4 value, const char* ease = "")
	{
		TimelineKey key;
		key.Time = time;
		key.Value = value;
		key.Ease = ease;
		return key;
	}

	// A project folder holding Show.btimeline, a playing scene with a Stage that plays it (and a Door
	// under it, and a Panel under that), and every event the timeline sends, as (event, timeline).
	struct Show
	{
		std::filesystem::path PreviousAssets = AssetManager::GetAssetDirectory();
		Ref<Scene> World = CreateRef<Scene>("Show");
		Ref<Timeline> Asset = CreateRef<Timeline>();
		Entity Stage, Door, Panel;
		std::vector<std::pair<std::string, std::string>> Heard;
		Scripting::ScriptEventListenerID Listener = 0;

		explicit Show(const char* name)
		{
			const std::filesystem::path assets = BellowsTests::GetTestOutputDirectory() / name / "Assets";
			std::filesystem::remove_all(assets);
			REQUIRE(FileSystem::CreateDirectories(assets));
			AssetManager::SetAssetDirectory(assets);
			Stage = World->CreateEntity("Stage");
			Door = World->CreateEntity("Door");
			World->SetParent(Door, Stage);
			Panel = World->CreateEntity("Panel");
			World->SetParent(Panel, Door);
			Listener = Scripting::AddScriptEventListener([this](const std::string& event, const Scripting::ScriptValueList& values, const Scripting::ScriptEventDelivery&)
			{
				if (values.size() == 2 && std::holds_alternative<Scripting::ScriptEntity>(values[0].Data)
					&& std::get<Scripting::ScriptEntity>(values[0].Data).ID == Stage.GetUUID())
					Heard.emplace_back(event, std::get<std::string>(values[1].Data));
			});
		}

		~Show()
		{
			Scripting::RemoveScriptEventListener(Listener);
			World->OnRuntimeStop();
			AssetManager::SetAssetDirectory(PreviousAssets);
		}

		TimelineComponent& Player() { return Stage.GetComponent<TimelineComponent>(); }

		// Saves the timeline and starts the game with the Stage playing it.
		void Start(bool playOnStart = true)
		{
			REQUIRE(AssetManager::SaveTimeline(Asset, "Show.btimeline"));
			TimelineComponent& player = Stage.AddComponent<TimelineComponent>();
			player.TimelinePath = "Show.btimeline";
			player.PlayOnStart = playOnStart;
			World->OnRuntimeStart();
		}

		void Run(float seconds)
		{
			for (float time = 0.0f; time < seconds - 1e-4f; time += c_Frame)
				World->OnUpdateRuntime(c_Frame);
		}

		size_t Count(const char* event) const
		{
			size_t count = 0;
			for (const auto& [name, timeline] : Heard)
				count += name == event ? 1 : 0;
			return count;
		}
	};

}

TEST_CASE("A timeline keeps its keys in order and in range, and its text tidy")
{
	Timeline timeline;
	timeline.SetLength(4.0f);
	TimelineTrack track = PropertyTrack(" /Door//Panel/ ", " position ", { Key(3.0f, { 1, 0, 0, 0 }), Key(9.0f, { 2, 0, 0, 0 }, " In Out "), Key(-2.0f, { 0, 0, 0, 0 }, "wobble") });
	REQUIRE(timeline.AddTrack(track));
	const TimelineTrack& kept = timeline.GetTracks()[0];
	CHECK(kept.Target == "Door/Panel");
	CHECK(kept.Property == "position");
	REQUIRE(kept.Keys.size() == 3);
	// Before the start, and past the end, are held to them; the keys go in time order.
	CHECK(kept.Keys[0].Time == 0.0f);
	CHECK(kept.Keys[1].Time == 3.0f);
	CHECK(kept.Keys[2].Time == 4.0f);
	// Ease names are spelled as ForgeScript's; one it doesn't know moves straight.
	CHECK(kept.Keys[0].Ease.empty());
	CHECK(kept.Keys[2].Ease == "in out");

	// Shortening keeps every key, at the new end.
	timeline.SetLength(2.0f);
	CHECK(timeline.GetTracks()[0].Keys.size() == 3);
	CHECK(timeline.GetTracks()[0].Keys[1].Time == 2.0f);
	CHECK(timeline.GetLength() == 2.0f);
	timeline.SetLength(-5.0f);
	CHECK(timeline.GetLength() == Timeline::MinLength);

	// Event and clip keys keep their text and fade, and drop what only property keys have.
	TimelineTrack clips;
	clips.Type = TimelineTrackType::Clip;
	clips.Property = "position";
	TimelineKey clip = Key(0.0f, { 5, 5, 5, 5 }, "hold");
	clip.Text = "  Walk ";
	clip.Fade = 99.0f;
	clips.Keys = { clip };
	REQUIRE(timeline.AddTrack(clips));
	const TimelineTrack& keptClips = timeline.GetTracks()[1];
	CHECK(keptClips.Property.empty());
	CHECK(keptClips.Keys[0].Text == "Walk");
	CHECK(keptClips.Keys[0].Fade == 10.0f);
	CHECK(keptClips.Keys[0].Value == glm::vec4(0.0f));
	CHECK(keptClips.Keys[0].Ease.empty());
}

TEST_CASE("A property track moves between its keys: straight, eased or held")
{
	const TimelineTrack track = PropertyTrack("", "position", { Key(1.0f, { 0, 10, 0, 0 }), Key(3.0f, { 4, 10, 0, 0 }, "in"), Key(5.0f, { 8, 0, 0, 0 }, "hold"), Key(6.0f, { 0, 0, 0, 0 }) });
	CHECK(Timeline::Sample(track, 0.0f) == glm::vec4(0, 10, 0, 0));
	CHECK(Timeline::Sample(track, 1.0f) == glm::vec4(0, 10, 0, 0));
	CHECK(Timeline::Sample(track, 2.0f).x == doctest::Approx(2.0f));
	// "in" (cubic) leaves its key slowly: an eighth of the way at half the time.
	CHECK(Timeline::Sample(track, 4.0f).x == doctest::Approx(4.0f + 4.0f * 0.125f));
	CHECK(Timeline::Sample(track, 4.0f).y == doctest::Approx(10.0f - 10.0f * 0.125f));
	// "hold" keeps its value right up to the next key.
	CHECK(Timeline::Sample(track, 5.99f) == glm::vec4(8, 0, 0, 0));
	CHECK(Timeline::Sample(track, 6.0f) == glm::vec4(0, 0, 0, 0));
	CHECK(Timeline::Sample(track, 60.0f) == glm::vec4(0, 0, 0, 0));
	// Angles move as numbers, so two turns are two turns.
	const TimelineTrack spin = PropertyTrack("", "rotation", { Key(0.0f, { 0, 0, 0, 0 }), Key(2.0f, { 0, 720, 0, 0 }) });
	CHECK(Timeline::Sample(spin, 0.5f).y == doctest::Approx(180.0f));

	std::vector<size_t> passed;
	Timeline::KeysPassed(track, 1.0f, 5.0f, false, passed);
	CHECK(passed == std::vector<size_t> { 1, 2 });
	passed.clear();
	Timeline::KeysPassed(track, 1.0f, 5.0f, true, passed);
	CHECK(passed == std::vector<size_t> { 0, 1, 2 });
}

TEST_CASE("A timeline saves and loads every track, and a damaged file keeps what it can")
{
	Timeline timeline;
	timeline.SetLength(3.5f);
	timeline.SetLooping(true);
	TimelineTrack door = PropertyTrack("Door", "PointLight.intensity", { Key(0.5f, { 2, 0, 0, 0 }, "back out") });
	door.Muted = true;
	REQUIRE(timeline.AddTrack(door));
	REQUIRE(timeline.AddTrack(EventTrack({ { 1.0f, "open" } })));
	TimelineTrack clips;
	clips.Type = TimelineTrackType::Clip;
	clips.Target = "Guard";
	TimelineKey walk;
	walk.Time = 2.0f;
	walk.Text = "Walk";
	walk.Fade = 0.4f;
	clips.Keys = { walk };
	REQUIRE(timeline.AddTrack(clips));

	const Ref<Timeline> copy = Timeline::FromJson(timeline.ToJson());
	CHECK(copy->GetLength() == 3.5f);
	CHECK(copy->IsLooping());
	REQUIRE(copy->GetTracks().size() == 3);
	CHECK(copy->GetTracks() == timeline.GetTracks());

	// A plain number is a number property's value; a track of an unknown type, and bad keys, are left out.
	Json json = timeline.ToJson();
	json["Tracks"][0]["Keys"][0]["Value"] = 7.5;
	json["Tracks"].push_back({ { "Type", "Sound" } });
	json["Tracks"][1]["Keys"].push_back("not a key");
	JsonReadIssues issues;
	const Ref<Timeline> damaged = Timeline::FromJson(json);
	CHECK(damaged->GetTracks().size() == 3);
	CHECK(damaged->GetTracks()[0].Keys[0].Value == glm::vec4(7.5f, 0.0f, 0.0f, 0.0f));
	CHECK(damaged->GetTracks()[1].Keys.size() == 1);
	CHECK(issues.GetIssues().size() == 2);
}

TEST_CASE("A Timeline component moves its entities' properties and sends its events, once, then 'timeline finished'")
{
	Show show("TimelinePlays");
	show.Asset->SetLength(2.0f);
	REQUIRE(show.Asset->AddTrack(PropertyTrack("Door", "position", { Key(0.0f, { 0, 0, 0, 0 }), Key(2.0f, { 4, 0, 0, 0 }) })));
	REQUIRE(show.Asset->AddTrack(PropertyTrack("Door/Panel", "scale", { Key(0.0f, { 1, 1, 1, 0 }, "hold"), Key(1.0f, { 3, 3, 3, 0 }) })));
	REQUIRE(show.Asset->AddTrack(EventTrack({ { 0.0f, "curtain" }, { 1.5f, "bang" }, { 2.0f, "bow" } })));
	show.Start();

	// A held key keeps its value until the next.
	show.Run(0.5f);
	CHECK(show.Panel.GetTransform().Scale == glm::vec3(1.0f));
	show.Run(0.5f);
	CHECK(show.Player().RuntimePlaying);
	CHECK(show.Door.GetTransform().Translation.x == doctest::Approx(2.0f).epsilon(0.02));
	CHECK(show.Heard == std::vector<std::pair<std::string, std::string>> { { "curtain", "Show.btimeline" } });

	show.Run(1.5f);
	CHECK_FALSE(show.Player().RuntimePlaying);
	CHECK(show.Player().RuntimeTime == 2.0f);
	CHECK(show.Door.GetTransform().Translation.x == doctest::Approx(4.0f));
	CHECK(show.Panel.GetTransform().Scale == glm::vec3(3.0f));
	CHECK(show.Heard == std::vector<std::pair<std::string, std::string>> {
		{ "curtain", "Show.btimeline" }, { "bang", "Show.btimeline" }, { "bow", "Show.btimeline" }, { "timeline finished", "Show.btimeline" } });

	// Ended, it stays put: a script can move the door now.
	show.Door.GetTransform().Translation.x = 10.0f;
	show.Run(0.5f);
	CHECK(show.Door.GetTransform().Translation.x == 10.0f);
	CHECK(show.Count("bow") == 1);

	// Played again, it starts over, and its first key's event goes out again.
	TimelineSystem::Play(show.Player());
	show.Run(c_Frame);
	CHECK(show.Count("curtain") == 2);
	CHECK(show.Door.GetTransform().Translation.x < 0.1f);
}

TEST_CASE("A looping timeline passes each key once a lap, and pause, seek, speed and stop do what they say")
{
	Show show("TimelineLoops");
	show.Asset->SetLength(1.0f);
	show.Asset->SetLooping(true);
	REQUIRE(show.Asset->AddTrack(EventTrack({ { 0.0f, "tick" }, { 0.5f, "tock" } })));
	REQUIRE(show.Asset->AddTrack(PropertyTrack("", "position", { Key(0.0f, { 0, 0, 0, 0 }), Key(1.0f, { 0, 1, 0, 0 }) })));
	show.Start(false);

	// Not played on start: nothing moves until it's played.
	show.Run(0.5f);
	CHECK(show.Heard.empty());
	CHECK_FALSE(show.Player().RuntimePlaying);

	TimelineSystem::Play(show.Player());
	show.Run(2.6f);
	// Laps at 0, 1 and 2 s; halfway at 0.5, 1.5 and 2.5 s.
	CHECK(show.Count("tick") == 3);
	CHECK(show.Count("tock") == 3);
	CHECK(show.Count("timeline finished") == 0);

	TimelineSystem::Pause(show.Player());
	const float held = show.Player().RuntimeTime;
	show.Run(0.5f);
	CHECK(show.Player().RuntimeTime == held);
	CHECK(show.Count("tock") == 3);

	// A jump shows its values at once, even paused, and passes a key at that very time when it plays on.
	TimelineSystem::Seek(show.Player(), 0.5f);
	show.Run(c_Frame);
	CHECK(show.Stage.GetTransform().Translation.y == doctest::Approx(0.5f));
	CHECK(show.Count("tock") == 3);
	show.Player().Speed = 2.0f;
	TimelineSystem::Play(show.Player());
	show.Run(c_Frame);
	CHECK(show.Count("tock") == 4);
	CHECK(show.Player().RuntimeTime == doctest::Approx(0.5f + 2.0f * c_Frame));

	// A step longer than many laps passes the keys a few times, not without end.
	show.Heard.clear();
	show.World->OnUpdateRuntime(Timestep(50.0f));
	CHECK(show.Count("tick") <= 3);
	CHECK(show.Count("tock") <= 3);

	TimelineSystem::Stop(show.Player());
	CHECK_FALSE(show.Player().RuntimePlaying);
	CHECK(show.Player().RuntimeTime == 0.0f);
}

TEST_CASE("A timeline's clip keys play on Animators, and a missing entity, property or clip is passed over")
{
	Show show("TimelineClips");
	show.Asset->SetLength(2.0f);
	TimelineTrack clips;
	clips.Type = TimelineTrackType::Clip;
	clips.Target = "Door";
	TimelineKey bend;
	bend.Time = 0.5f;
	bend.Text = "Bend";
	bend.Fade = 0.0f;
	TimelineKey dance = bend;
	dance.Time = 1.0f;
	dance.Text = "Dance";
	clips.Keys = { bend, dance };
	REQUIRE(show.Asset->AddTrack(clips));
	REQUIRE(show.Asset->AddTrack(PropertyTrack("Nobody", "position", { Key(0.0f, { 1, 1, 1, 0 }) })));
	REQUIRE(show.Asset->AddTrack(PropertyTrack("Door", "not_a_property", { Key(0.0f, { 1, 1, 1, 0 }) })));
	REQUIRE(show.Asset->AddTrack(PropertyTrack("Door/Panel", "position", { Key(0.0f, { 0, 5, 0, 0 }) })));

	const Ref<Mesh> column = MeshImporter::ImportGLTF(BellowsTests::GetSourceDirectory() / "BellowsTests" / "Data" / "SkinnedColumn.glb");
	REQUIRE(column);
	MeshRendererComponent& renderer = show.Door.AddComponent<MeshRendererComponent>();
	renderer.MeshPath = "Column.glb";
	renderer.LoadedMeshPath = renderer.MeshPath;
	renderer.RuntimeMesh = column;
	AnimatorComponent& animator = show.Door.AddComponent<AnimatorComponent>();
	animator.Clip = "Wave";
	show.Start();

	show.Run(0.4f);
	CHECK(animator.RuntimePlayer.GetMotionName() == "Wave");
	show.Run(0.2f);
	CHECK(animator.RuntimePlayer.GetMotionName() == "Bend");
	// "Dance" isn't one of the column's clips: Bend plays on, and the game goes on.
	show.Run(0.6f);
	CHECK(animator.RuntimePlayer.GetMotionName() == "Bend");
	// The tracks that can play still do.
	CHECK(show.Panel.GetTransform().Translation.y == 5.0f);
	CHECK(show.Player().RuntimeWarned == std::vector<uint8_t> { 1, 1, 1, 0 });
}

TEST_CASE("A Timeline component saves, and a timeline edited in the editor plays its edit")
{
	Show show("TimelineSaves");
	REQUIRE(show.Asset->AddTrack(PropertyTrack("Door", "position", { Key(0.0f, { 1, 0, 0, 0 }) })));
	show.Start(false);
	TimelineComponent& player = show.Player();
	player.Speed = 1.5f;

	const Json json = SceneSerializer::SerializeToJson(*show.World);
	Scene loaded("Loaded");
	REQUIRE(SceneSerializer::DeserializeFromJson(loaded, json));
	Entity stage = loaded.FindEntityByName("Stage");
	REQUIRE(stage);
	const TimelineComponent& read = stage.GetComponent<TimelineComponent>();
	CHECK(read.TimelinePath == "Show.btimeline");
	CHECK_FALSE(read.PlayOnStart);
	CHECK(read.Speed == 1.5f);

	// The editor saves the same timeline it edits; the player sees the change next frame.
	show.Run(c_Frame);
	REQUIRE(player.RuntimeTimeline == show.Asset);
	TimelineTrack moved = show.Asset->GetTracks()[0];
	moved.Keys[0].Value.x = 9.0f;
	REQUIRE(show.Asset->SetTrack(0, moved));
	TimelineSystem::Seek(player, 0.0f);
	show.Run(c_Frame);
	CHECK(show.Door.GetTransform().Translation.x == 9.0f);
}
