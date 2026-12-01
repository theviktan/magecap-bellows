#include <doctest/doctest.h>

#include "SpriteFramesEditing.h"
#include "TestUtilities.h"

#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Core/FileSystem.h"
#include "Bellows/Scene/Components.h"
#include "Bellows/Scene/Entity.h"
#include "Bellows/Scene/Scene.h"
#include "Bellows/Scene/SceneSerializer.h"
#include "Bellows/Scene/SheetGrid.h"
#include "Bellows/Scene/SpriteFrames.h"
#include "Bellows/Scene/SpriteSystem.h"
#include "Bellows/Scripting/ScriptApi.h"
#include "Bellows/Scripting/ScriptApiDefinition.h"

#include <cmath>
#include <filesystem>
#include <string>
#include <vector>

using namespace Bellows;

namespace {

	constexpr float c_Frame = 1.0f / 60.0f;

	// A clip of 'count' sheet cells, 'fps' a second.
	SpriteClip MakeClip(const char* name, int count, float fps, bool loop)
	{
		SpriteClip clip;
		clip.Name = name;
		clip.Texture = "Hero.png";
		clip.Grid.CellSize = { 16, 16 };
		clip.Fps = fps;
		clip.Loop = loop;
		for (int cell = 0; cell < count; cell++)
			clip.Frames.push_back({ "", cell, 1.0f });
		return clip;
	}

	// A project folder with Hero.bspriteframes (Idle: 4 frames at 10 fps, looping; Attack: 3 frames at
	// 10 fps, once), a playing scene with a Hero that animates, and every 'animation finished' sent.
	struct AnimatedWorld
	{
		std::filesystem::path PreviousAssets = AssetManager::GetAssetDirectory();
		Ref<Scene> World = CreateRef<Scene>("Sprites");
		Ref<SpriteFrames> Frames = CreateRef<SpriteFrames>();
		Entity Hero;
		std::vector<std::string> Finished;
		Scripting::ScriptEventListenerID Listener = 0;

		explicit AnimatedWorld(const char* name)
		{
			const std::filesystem::path assets = BellowsTests::GetTestOutputDirectory() / name / "Assets";
			std::filesystem::remove_all(assets);
			REQUIRE(FileSystem::CreateDirectories(assets));
			AssetManager::SetAssetDirectory(assets);
			REQUIRE(Frames->AddClip(MakeClip("Idle", 4, 10.0f, true)));
			REQUIRE(Frames->AddClip(MakeClip("Attack", 3, 10.0f, false)));
			REQUIRE(AssetManager::SaveSpriteFrames(Frames, "Hero.bspriteframes"));

			Hero = World->CreateEntity("Hero");
			Hero.AddComponent<SpriteRendererComponent>();
			Hero.AddComponent<SpriteAnimatorComponent>().FramesPath = "Hero.bspriteframes";
			Listener = Scripting::AddScriptEventListener([this](const std::string& event, const Scripting::ScriptValueList& values, const Scripting::ScriptEventDelivery&)
			{
				if (event == "animation finished" && std::get<Scripting::ScriptEntity>(values[0].Data).ID == Hero.GetUUID())
					Finished.push_back(std::get<std::string>(values[1].Data));
			});
		}

		~AnimatedWorld()
		{
			Scripting::RemoveScriptEventListener(Listener);
			World->OnRuntimeStop();
			AssetManager::SetAssetDirectory(PreviousAssets);
		}

		SpriteAnimatorComponent& Animator() { return Hero.GetComponent<SpriteAnimatorComponent>(); }

		void Run(float seconds)
		{
			for (float time = 0.0f; time < seconds - 1e-4f; time += c_Frame)
				World->OnUpdateRuntime(c_Frame);
		}
	};

}

TEST_CASE("A sheet grid numbers its cells past the margin and spacing, and refuses ones it doesn't have")
{
	SheetGrid grid;
	grid.CellSize = { 16, 8 };
	grid.Margin = { 2, 1 };
	grid.Spacing = { 1, 2 };
	// Columns: 2 + 16 + 1 + 16 + 1 + 16 + 2 = 54 pixels hold 3; rows: 1 + 8 + 2 + 8 + 1 = 20 hold 2.
	CHECK(grid.GetGrid({ 54, 20 }) == glm::ivec2(3, 2));
	CHECK(grid.GetCellCount({ 54, 20 }, 100) == 6);
	CHECK(grid.GetCellCount({ 54, 20 }, 4) == 4);
	CHECK(grid.GetCellRect(4, { 54, 20 }, 100) == glm::ivec4(19, 11, 16, 8));
	CHECK_FALSE(grid.GetCellRect(6, { 54, 20 }, 100));
	CHECK_FALSE(grid.GetCellRect(-1, { 54, 20 }, 100));
	CHECK(grid.GetCellCount({ 10, 10 }, 100) == 0);

	SheetGrid wild;
	wild.CellSize = { 0, -5 };
	wild.Margin = { -1, 99999 };
	CHECK(wild.Clamped().CellSize == glm::ivec2(1));
	CHECK(wild.Clamped().Margin == glm::ivec2(0, SheetGrid::MaxGap));
}

TEST_CASE("Sprite frames: clips have unique names, values are held to their ranges, and every change counts")
{
	SpriteFrames frames;
	const uint64_t start = frames.GetVersion();
	CHECK(frames.AddClip(MakeClip("Run", 6, 12.0f, true)));
	CHECK(frames.GetVersion() != start);
	CHECK_FALSE(frames.AddClip(MakeClip("Run", 2, 12.0f, true)));	// Taken
	CHECK_FALSE(frames.AddClip(MakeClip("", 2, 12.0f, true)));
	CHECK(frames.MakeUniqueName("Run") == "Run 2");
	CHECK(frames.MakeUniqueName("Jump") == "Jump");

	SpriteClip wild = MakeClip("Jump", 2, 1e9f, false);
	wild.Frames[0].Duration = -3.0f;
	wild.Frames[1].Duration = NAN;
	wild.Frames[1].Cell = -7;
	REQUIRE(frames.AddClip(wild));
	const SpriteClip& jump = frames.GetClips()[1];
	CHECK(jump.Fps == SpriteClip::MaxFps);
	CHECK(jump.Frames[0].Duration == SpriteFrame::MinDuration);
	CHECK(jump.Frames[1].Duration == 1.0f);
	CHECK(jump.Frames[1].Cell == 0);

	// Renaming to another clip's name is refused; a change that changes nothing keeps the version.
	SpriteClip renamed = frames.GetClips()[1];
	renamed.Name = "Run";
	CHECK_FALSE(frames.SetClip(1, renamed));
	const uint64_t before = frames.GetVersion();
	CHECK(frames.SetClip(1, frames.GetClips()[1]));
	CHECK(frames.GetVersion() == before);

	frames.MoveClip(1, 0);
	CHECK(frames.GetClips()[0].Name == "Jump");
	CHECK(frames.FindClip("Run") == 1);
	frames.RemoveClip(0);
	CHECK(frames.FindClip("Jump") == -1);
	CHECK(frames.GetClips().size() == 1);
}

TEST_CASE("Sprite frames are saved and read, and damaged clips or frames are left out and reported")
{
	SpriteFrames frames;
	SpriteClip run = MakeClip("Run", 3, 12.0f, true);
	run.Grid.Margin = { 1, 2 };
	run.Grid.Spacing = { 3, 4 };
	run.Frames[1].Duration = 2.0f;
	REQUIRE(frames.AddClip(run));
	SpriteClip loose;
	loose.Name = "Loose";
	loose.Loop = false;
	loose.Frames.push_back({ "Sprites/Pose 1.png", 0, 1.0f });
	loose.Frames.push_back({ "Sprites/Pose 2.png", 0, 0.5f });
	REQUIRE(frames.AddClip(loose));

	const Json json = frames.ToJson();
	CHECK(json["Clips"][1]["Frames"][0]["Texture"] == "Sprites/Pose 1.png");
	CHECK(json["Clips"][0]["Frames"][2]["Cell"] == 2);
	{
		JsonReadIssues issues;
		const Ref<SpriteFrames> read = SpriteFrames::FromJson(json);
		REQUIRE(read);
		CHECK(issues.IsEmpty());
		CHECK(read->GetClips() == frames.GetClips());
	}

	Json damaged = json;
	damaged["Clips"][0]["Frames"][1]["Cell"] = -2;			// Dropped
	damaged["Clips"][0]["Frames"][2]["Cell"] = 1.5;			// Dropped
	damaged["Clips"][0]["Fps"] = "fast";					// Keeps 10
	damaged["Clips"][1]["Name"] = "Run";					// The clip is dropped
	damaged["Clips"].push_back(42);							// Dropped
	JsonReadIssues issues;
	const Ref<SpriteFrames> read = SpriteFrames::FromJson(damaged);
	REQUIRE(read);
	CHECK_FALSE(issues.IsEmpty());
	REQUIRE(read->GetClips().size() == 1);
	CHECK(read->GetClips()[0].Frames.size() == 1);
	CHECK(read->GetClips()[0].Fps == 10.0f);

	CHECK_FALSE(SpriteFrames::FromJson(Json::array()));
	CHECK(SpriteFrames::FromJson(Json::object())->GetClips().empty());
}

TEST_CASE("Sprite clips play frame by frame at their rate, holding longer frames, and loop or end")
{
	SpriteClip clip = MakeClip("Walk", 4, 10.0f, true);
	clip.Frames[2].Duration = 2.0f;		// 0.2 seconds
	CHECK(clip.GetSeconds() == doctest::Approx(0.5));

	SpriteAnimation::PlayState state;
	SpriteAnimation::Start(clip, state, 0, 1.0f);
	CHECK(state.Playing);
	CHECK_FALSE(SpriteAnimation::Advance(clip, state, 0.05f, 1.0f));
	CHECK(state.Frame == 0);
	SpriteAnimation::Advance(clip, state, 0.06f, 1.0f);
	CHECK(state.Frame == 1);
	SpriteAnimation::Advance(clip, state, 0.15f, 1.0f);	// 0.26: into the long frame
	CHECK(state.Frame == 2);
	SpriteAnimation::Advance(clip, state, 0.1f, 1.0f);		// 0.36: still there (it runs to 0.4)
	CHECK(state.Frame == 2);
	SpriteAnimation::Advance(clip, state, 0.1f, 1.0f);		// 0.46: the last frame
	CHECK(state.Frame == 3);
	SpriteAnimation::Advance(clip, state, 0.05f, 1.0f);	// 0.51: round to the start
	CHECK(state.Frame == 0);
	CHECK(state.Playing);

	// A huge step goes round whole times without looping that often, and lands where it should.
	SpriteAnimation::Start(clip, state, 0, 1.0f);
	SpriteAnimation::Advance(clip, state, 1000.0f + 0.12f, 1.0f);
	CHECK(state.Frame == 1);

	// Twice as fast, and backward: from the end of the last frame.
	SpriteAnimation::Start(clip, state, 0, 2.0f);
	SpriteAnimation::Advance(clip, state, 0.06f, 2.0f);
	CHECK(state.Frame == 1);
	SpriteAnimation::Start(clip, state, -1, -1.0f);
	CHECK(state.Frame == 3);
	SpriteAnimation::Advance(clip, state, 0.11f, -1.0f);
	CHECK(state.Frame == 2);

	// Once: it holds the last frame and says so once.
	SpriteClip once = MakeClip("Hit", 3, 10.0f, false);
	SpriteAnimation::Start(once, state, 0, 1.0f);
	CHECK_FALSE(SpriteAnimation::Advance(once, state, 0.25f, 1.0f));
	CHECK(SpriteAnimation::Advance(once, state, 0.1f, 1.0f));
	CHECK(state.Frame == 2);
	CHECK(state.Ended);
	CHECK_FALSE(state.Playing);
	CHECK_FALSE(SpriteAnimation::Advance(once, state, 1.0f, 1.0f));
	// Backward, once: it ends on the first frame.
	SpriteAnimation::Start(once, state, -1, -1.0f);
	CHECK(SpriteAnimation::Advance(once, state, 0.31f, -1.0f));
	CHECK(state.Frame == 0);

	// Nothing moves at speed 0, for bad numbers, or for an empty clip.
	SpriteAnimation::Start(clip, state, 1, 1.0f);
	SpriteAnimation::Advance(clip, state, 1.0f, 0.0f);
	SpriteAnimation::Advance(clip, state, NAN, 1.0f);
	SpriteAnimation::Advance(clip, state, INFINITY, 1.0f);
	CHECK(state.Frame == 1);
	SpriteClip empty = MakeClip("None", 0, 10.0f, true);
	SpriteAnimation::Start(empty, state, 0, 1.0f);
	CHECK_FALSE(state.Playing);
	CHECK_FALSE(SpriteAnimation::Advance(empty, state, 1.0f, 1.0f));

	// A clip that lost frames since its frame was chosen keeps the frame inside it.
	SpriteAnimation::Start(clip, state, 3, 1.0f);
	clip.Frames.resize(2);
	SpriteAnimation::Advance(clip, state, 0.01f, 1.0f);
	CHECK(state.Frame == 1);
}

TEST_CASE("A SpriteAnimator shows its frame instead of the sprite's image, from a sheet cell or an image of its own")
{
	Ref<SpriteFrames> frames = CreateRef<SpriteFrames>();
	SpriteClip sheet = MakeClip("Sheet", 2, 10.0f, true);
	sheet.Grid.Margin = { 1, 1 };
	REQUIRE(frames->AddClip(sheet));
	SpriteClip loose;
	loose.Name = "Loose";
	loose.Frames.push_back({ "Pose.png", 0, 1.0f });
	REQUIRE(frames->AddClip(loose));

	SpriteAnimatorComponent animator;
	CHECK_FALSE(SpriteSystem::GetAnimatorFrame(animator));		// No set
	animator.RuntimeFrames = frames;
	animator.RuntimeClip = 0;
	animator.RuntimeState.Frame = 1;
	std::optional<SpriteSystem::AnimatorFrame> shown = SpriteSystem::GetAnimatorFrame(animator);
	REQUIRE(shown);
	CHECK(shown->Texture == "Hero.png");
	REQUIRE(shown->Grid);
	CHECK(shown->Cell == 1);
	CHECK(shown->Grid->GetCellRect(1, { 34, 18 }, 100) == glm::ivec4(17, 1, 16, 16));

	animator.RuntimeClip = 1;
	animator.RuntimeState.Frame = 0;
	shown = SpriteSystem::GetAnimatorFrame(animator);
	REQUIRE(shown);
	CHECK(shown->Texture == "Pose.png");
	CHECK_FALSE(shown->Grid);

	animator.RuntimeState.Frame = 5;
	CHECK_FALSE(SpriteSystem::GetAnimatorFrame(animator));
	animator.RuntimeClip = 7;
	CHECK_FALSE(SpriteSystem::GetAnimatorFrame(animator));
}

TEST_CASE("A SpriteAnimator plays its start clip in play, sends 'animation finished' for a clip that ends, and holds its start frame in the editor")
{
	AnimatedWorld world("SpriteAnimatorPlay");
	world.Animator().StartFrame = 2;

	// In the editor it shows the start clip's start frame, still.
	world.World->OnUpdateEditor(Timestep(1.0f));
	CHECK(world.Animator().RuntimeClip == 0);
	CHECK(world.Animator().RuntimeState.Frame == 2);
	CHECK_FALSE(world.Animator().RuntimeState.Playing);

	// Preview plays it in the editor, and sends nothing.
	world.Animator().Clip = "Attack";
	world.Animator().RuntimePreview = true;
	for (int frame = 0; frame < 60; frame++)
		world.World->OnUpdateEditor(Timestep(c_Frame));
	CHECK(world.Animator().RuntimeClip == 1);
	CHECK(world.Animator().RuntimeState.Playing);		// The preview of a clip that ends goes round
	CHECK(world.Finished.empty());

	world.Animator().Clip.clear();
	world.World->OnRuntimeStart();
	CHECK_FALSE(world.Animator().RuntimePreview);
	CHECK(world.Animator().RuntimeClip == 0);			// An empty start clip is the first
	CHECK(world.Animator().RuntimeState.Frame == 2);
	world.Run(0.15f);	// 0.1 s a frame: from frame 2 to 3
	CHECK(world.Animator().RuntimeState.Frame == 3);
	world.Run(0.1f);	// And round
	CHECK(world.Animator().RuntimeState.Frame == 0);

	// A clip that doesn't loop ends once, on its last frame.
	world.Animator().Clip = "Attack";
	world.Animator().StartFrame = 0;
	world.Animator().RuntimeStarted = false;
	world.Run(0.25f);
	CHECK(world.Finished.empty());
	world.Run(0.2f);
	REQUIRE(world.Finished.size() == 1);
	CHECK(world.Finished[0] == "Attack");
	CHECK(world.Animator().RuntimeState.Frame == 2);
	world.Run(1.0f);
	CHECK(world.Finished.size() == 1);
}

TEST_CASE("A SpriteAnimator that doesn't play on start shows its start frame, and follows an edit of its set by the clip's name")
{
	AnimatedWorld world("SpriteAnimatorEdits");
	world.Animator().Clip = "Attack";
	world.Animator().PlayOnStart = false;
	world.World->OnRuntimeStart();
	world.Run(1.0f);
	CHECK(world.Animator().RuntimeClip == 1);
	CHECK(world.Animator().RuntimeState.Frame == 0);
	CHECK_FALSE(world.Animator().RuntimeState.Playing);

	// The set is edited and saved while it plays: a clip goes in front of Attack, which is found again.
	world.Animator().RuntimeState.Playing = true;
	REQUIRE(world.Frames->AddClip(MakeClip("Jump", 2, 10.0f, true)));
	world.Frames->MoveClip(2, 0);
	world.Run(c_Frame);
	CHECK(world.Animator().RuntimeClip == 2);
	CHECK(world.Animator().RuntimeClipName == "Attack");

	// Attack is removed: it shows nothing (the sprite's own image) until another clip plays.
	world.Frames->RemoveClip(2);
	world.Run(c_Frame);
	CHECK(world.Animator().RuntimeClip == -1);
	CHECK_FALSE(SpriteSystem::GetAnimatorFrame(world.Animator()));
}

TEST_CASE("An inactive SpriteAnimator doesn't move, and a paused game holds it")
{
	AnimatedWorld world("SpriteAnimatorHeld");
	world.World->OnRuntimeStart();
	world.Run(0.15f);
	CHECK(world.Animator().RuntimeState.Frame == 1);
	world.World->SetActive(world.Hero, false);
	world.Run(1.0f);
	CHECK(world.Animator().RuntimeState.Frame == 1);
	world.World->SetActive(world.Hero, true);
	world.World->SetGamePaused(true);
	world.Run(1.0f);
	CHECK(world.Animator().RuntimeState.Frame == 1);
	world.World->SetGamePaused(false);
	world.Run(0.1f);
	CHECK(world.Animator().RuntimeState.Frame == 2);
}

TEST_CASE("A SpriteAnimator is saved and loaded, with unusable values held")
{
	Ref<Scene> scene = CreateRef<Scene>("Saved");
	Entity hero = scene->CreateEntity("Hero");
	SpriteAnimatorComponent& animator = hero.AddComponent<SpriteAnimatorComponent>();
	animator.FramesPath = "Sprites/Hero.bspriteframes";
	animator.Clip = "Run";
	animator.StartFrame = 3;
	animator.PlayOnStart = false;
	animator.Speed = -2.5f;

	Json json = SceneSerializer::SerializeToJson(*scene);
	Scene loaded("Loaded");
	REQUIRE(SceneSerializer::DeserializeFromJson(loaded, json));
	Entity copy = loaded.FindEntityByName("Hero");
	REQUIRE(copy);
	const SpriteAnimatorComponent& read = copy.GetComponent<SpriteAnimatorComponent>();
	CHECK(read.FramesPath == animator.FramesPath);
	CHECK(read.Clip == "Run");
	CHECK(read.StartFrame == 3);
	CHECK_FALSE(read.PlayOnStart);
	CHECK(read.Speed == -2.5f);

	for (Json& entity : json["Entities"])
	{
		if (entity.contains("SpriteAnimator"))
		{
			entity["SpriteAnimator"]["Speed"] = 500.0;
			entity["SpriteAnimator"]["StartFrame"] = -4;
		}
	}
	Scene wild("Wild");
	REQUIRE(SceneSerializer::DeserializeFromJson(wild, json));
	Entity wildHero = wild.FindEntityByName("Hero");
	REQUIRE(wildHero);
	const SpriteAnimatorComponent& held = wildHero.GetComponent<SpriteAnimatorComponent>();
	CHECK(held.Speed == SpriteAnimatorComponent::MaxSpeed);
	CHECK(held.StartFrame == 0);
}

TEST_CASE("Sprite frames editing: a sheet's likely grid, a clip of all its cells, ranges of cells and moved frames")
{
	using namespace SpriteFramesEditing;
	CHECK(GuessGrid({ 96, 16 }).CellSize == glm::ivec2(16));		// A row of six
	CHECK(GuessGrid({ 32, 128 }).CellSize == glm::ivec2(32));		// A column of four
	CHECK(GuessGrid({ 40, 30 }).CellSize == glm::ivec2(40, 30));	// One picture
	CHECK(GuessGrid({ 16, 16 }).CellSize == glm::ivec2(16));
	CHECK(GuessGrid({ 0, 0 }).CellSize == glm::ivec2(1));

	const SpriteClip run = ClipFromSheet("Run", "Run.png", GuessGrid({ 96, 16 }), { 96, 16 });
	CHECK(run.Name == "Run");
	CHECK(run.Texture == "Run.png");
	REQUIRE(run.Frames.size() == 6);
	CHECK(run.Frames[5].Cell == 5);

	SpriteClip clip;
	AddCells(clip, 2, 4);
	AddCells(clip, 1, 0);		// Backward
	AddCells(clip, -3, -1);		// Nothing
	AddCells(clip, -2, 1);		// From 0
	std::vector<int> cells;
	for (const SpriteFrame& frame : clip.Frames)
		cells.push_back(frame.Cell);
	CHECK(cells == std::vector<int> { 2, 3, 4, 1, 0, 0, 1 });

	MoveFrame(clip, 0, 6);
	CHECK(clip.Frames[6].Cell == 2);
	CHECK(clip.Frames[0].Cell == 3);
	MoveFrame(clip, 99, 0);		// Held inside: the last moves to the front
	CHECK(clip.Frames[0].Cell == 2);

	SpriteClip full;
	AddCells(full, 0, 100000);
	CHECK(full.Frames.size() == SpriteClip::MaxFrames);
}

TEST_CASE("Sprite frame events are saved, sent as their frames start to show (the first frame too), and listed for scripts")
{
	AnimatedWorld world("SpriteFrameEvents");
	SpriteClip idle = world.Frames->GetClips()[0];
	idle.Frames[0].Event = "  start  ";	// Trimmed
	idle.Frames[2].Event = "step";
	idle.Frames[3].Event = std::string(100, 'x');	// Cut to the longest name
	REQUIRE(world.Frames->SetClip(0, idle));
	CHECK(world.Frames->GetClips()[0].Frames[0].Event == "start");
	CHECK(world.Frames->GetClips()[0].Frames[3].Event.size() == SpriteFrame::MaxEventLength);
	SpriteClip attack = world.Frames->GetClips()[1];
	attack.Frames[1].Event = "hit";
	REQUIRE(world.Frames->SetClip(1, attack));

	// Saved and read back with the set; frames without one write nothing.
	const Json json = world.Frames->ToJson();
	CHECK_FALSE(json["Clips"][0]["Frames"][1].contains("Event"));
	const Ref<SpriteFrames> read = SpriteFrames::FromJson(json);
	REQUIRE(read);
	CHECK(read->GetClips() == world.Frames->GetClips());
	REQUIRE(AssetManager::SaveSpriteFrames(world.Frames, "Hero.bspriteframes"));

	// Every event for the Hero, in the order sent: the event's name and its clip.
	std::vector<std::pair<std::string, std::string>> heard;
	const Scripting::ScriptEventListenerID listener = Scripting::AddScriptEventListener(
		[&](const std::string& event, const Scripting::ScriptValueList& values, const Scripting::ScriptEventDelivery&)
		{
			if (values.size() == 2 && std::holds_alternative<Scripting::ScriptEntity>(values[0].Data)
				&& std::get<Scripting::ScriptEntity>(values[0].Data).ID == world.Hero.GetUUID())
				heard.emplace_back(event, std::get<std::string>(values[1].Data));
		});

	// The editor's preview sends nothing.
	world.Animator().RuntimePreview = true;
	world.World->OnUpdateEditor(Timestep(0.5f));
	CHECK(heard.empty());
	world.Animator().RuntimePreview = false;

	world.World->OnRuntimeStart();
	world.Run(c_Frame);
	using Heard = std::vector<std::pair<std::string, std::string>>;
	CHECK(heard == Heard { { "start", "Idle" } });		// The first frame, as play begins
	world.Run(0.15f);	// To frame 1 (no event)
	CHECK(heard.size() == 1);
	world.Run(0.1f);	// Frame 2
	CHECK(heard == Heard { { "start", "Idle" }, { "step", "Idle" } });
	world.Run(0.2f);	// Frame 3, then round to 0
	REQUIRE(heard.size() == 4);
	CHECK(heard[2].first == std::string(SpriteFrame::MaxEventLength, 'x'));
	CHECK(heard[3] == std::make_pair(std::string("start"), std::string("Idle")));

	SUBCASE("A long step sends every frame passed, in order, once each")
	{
		heard.clear();
		world.World->OnUpdateRuntime(Timestep(0.3f));	// From early in frame 0 to 3, through 1 and 2
		REQUIRE(heard.size() == 2);
		CHECK(heard[0].first == "step");
		CHECK(heard[1].first == std::string(SpriteFrame::MaxEventLength, 'x'));
	}

	SUBCASE("Backward, a frame's event is sent as it starts to show going that way")
	{
		heard.clear();
		world.Animator().Speed = -1.0f;
		world.Run(0.1f);	// From frame 0 back round to 3
		REQUIRE(heard.size() == 1);
		CHECK(heard[0].first == std::string(SpriteFrame::MaxEventLength, 'x'));
		world.Run(0.1f);
		REQUIRE(heard.size() == 2);
		CHECK(heard[1].first == "step");
	}

	SUBCASE("A clip that ends sends its events before 'animation finished'")
	{
		heard.clear();
		Scripting::SetContextScene(world.World.get());
		const Scripting::SpriteAnimatorRef hero { Scripting::ScriptEntity(world.Hero) };
		Scripting::Detail::SpriteAnimatorPlay(hero, "Attack");
		world.Run(0.35f);
		CHECK(heard == Heard { { "hit", "Attack" }, { "animation finished", "Attack" } });

		// Listed for scripts: [frame, name] pairs of the clip on show, or of a clip by name.
		const Scripting::ScriptValue listed = Scripting::Detail::SpriteAnimatorEvents(hero, "");
		const Scripting::ScriptValueList& pairs = std::get<Scripting::ScriptValueList>(listed.Data);
		REQUIRE(pairs.size() == 1);
		const Scripting::ScriptValueList& pair = std::get<Scripting::ScriptValueList>(pairs[0].Data);
		CHECK(std::get<double>(pair[0].Data) == 1.0);
		CHECK(std::get<std::string>(pair[1].Data) == "hit");
		CHECK(std::get<Scripting::ScriptValueList>(Scripting::Detail::SpriteAnimatorEvents(hero, "Idle").Data).size() == 3);
		CHECK_THROWS_AS(Scripting::Detail::SpriteAnimatorEvents(hero, "Nope"), Scripting::ScriptValueError);
		Scripting::SetContextScene(nullptr);
	}
	Scripting::RemoveScriptEventListener(listener);
}
