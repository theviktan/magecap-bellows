#include <doctest/doctest.h>

#include "TestUtilities.h"

#include "Bellows/Animation/Timeline.h"
#include "Bellows/Asset/MeshImporter.h"
#include "Bellows/Core/FileSystem.h"
#include "Bellows/Scene/SpriteFrames.h"
#include "Bellows/Scripting/ScriptApi.h"
#include "Bellows/Scripting/ScriptApiDescription.h"

#include <algorithm>

using namespace Bellows;

namespace {

	const Json* FindNamed(const Json& list, const std::string& name)
	{
		auto it = std::find_if(list.begin(), list.end(), [&](const Json& item) { return item.value("name", "") == name; });
		return it != list.end() ? &*it : nullptr;
	}

}

TEST_CASE("The script API description names every function, type and parameter")
{
	const Json api = Scripting::DescribeScriptApi();
	CHECK(api["version"] == 1);
	CHECK(api["phrases"].is_array());

	const Json* playSound = FindNamed(api["functions"], "play_sound");
	REQUIRE(playSound);
	CHECK((*playSound)["returns"] == "bool");
	REQUIRE((*playSound)["params"].size() == 3);
	CHECK((*playSound)["params"][0] == Json { { "name", "path" }, { "type", "str" } });
	CHECK((*playSound)["params"][2]["default"] == "Effects");

	const Json* instantiate = FindNamed(api["functions"], "instantiate");
	REQUIRE(instantiate);
	CHECK((*instantiate)["params"][1]["type"] == "Vec3 | None");
	CHECK((*instantiate)["params"][1]["default"].is_null());
	CHECK((*instantiate)["returns"] == "Entity");

	const Json* material = FindNamed(api["types"], "Material");
	REQUIRE(material);
	CHECK((*material)["constructor"]["params"][0]["name"] == "name");
	const Json* load = FindNamed((*material)["members"], "load");
	REQUIRE(load);
	CHECK((*load)["kind"] == "static");
	CHECK((*load)["returns"] == "Material");
	const Json* path = FindNamed((*material)["members"], "path");
	REQUIRE(path);
	CHECK((*path)["readonly"] == true);

	const Json* entity = FindNamed(api["types"], "Entity");
	REQUIRE(entity);
	const Json* lookAt = FindNamed((*entity)["members"], "look_at");
	REQUIRE(lookAt);
	CHECK((*lookAt)["kind"] == "method");

	// Every type is known: an unknown C++ type would show up as "Any".
	CHECK(Scripting::WriteScriptApiDescription().find("\"Any") == std::string::npos);
}

TEST_CASE("The script API description counts positions from 1, as ForgeScript does")
{
	const Json api = Scripting::DescribeScriptApi();
	CHECK(Scripting::WriteScriptApiDescription().find("{first}") == std::string::npos);
	CHECK(Scripting::WriteScriptApiDescription().find("{none}") == std::string::npos);

	const Json* pathType = FindNamed(api["types"], "Path");
	REQUIRE(pathType);
	const Json* point = FindNamed((*pathType)["members"], "point");
	REQUIRE(point);
	CHECK((*point)["params"][0]["type"] == "int");
	CHECK(std::string((*point)["doc"]).find("(1 is the first)") != std::string::npos);
	// add_point's "at the end" is -1 to the engine and Python, 0 in ForgeScript.
	const Json* addPoint = FindNamed((*pathType)["members"], "add_point");
	REQUIRE(addPoint);
	CHECK((*addPoint)["params"][1]["default"] == 0);
	CHECK((*addPoint)["returns"] == "int");

	const Json* tileMap = FindNamed(api["types"], "TileMap");
	REQUIRE(tileMap);
	const Json* getCell = FindNamed((*tileMap)["members"], "get_cell");
	REQUIRE(getCell);
	CHECK((*getCell)["doc"] == "The cell's tile, or 0 when it's empty");
}

TEST_CASE("Resources/forgescript-api.json is up to date")
{
	const std::filesystem::path file = BellowsTests::GetSourceDirectory() / "Resources" / "forgescript-api.json";
	const std::optional<std::string> checkedIn = FileSystem::ReadTextFile(file);
	REQUIRE(checkedIn);
	std::string normalized = *checkedIn;
	std::erase(normalized, '\r');
	INFO("The script API changed: run BellowsEditor --write-forgescript-api Resources/forgescript-api.json and commit the file");
	CHECK(normalized == Scripting::WriteScriptApiDescription());
}

namespace {

	// Follows an "event_files" path ("Clips/*/Events/*/Name") through a JSON file, as ForgeScript's tools do.
	void CollectNames(const Json& node, const std::vector<std::string>& steps, size_t step, std::vector<std::string>& outNames)
	{
		if (step == steps.size())
		{
			if (node.is_string())
				outNames.push_back(node.get<std::string>());
			return;
		}
		if (steps[step] == "*")
		{
			if (node.is_array() || node.is_object())
			{
				for (const Json& child : node)
					CollectNames(child, steps, step + 1, outNames);
			}
			return;
		}
		if (node.is_object() && node.contains(steps[step]))
			CollectNames(node[steps[step]], steps, step + 1, outNames);
	}

	std::vector<std::string> NamesInFile(const Json& api, const std::string& extension, const std::filesystem::path& file)
	{
		const Json* entry = nullptr;
		for (const Json& candidate : api["event_files"])
		{
			if (candidate["extension"] == extension)
				entry = &candidate;
		}
		REQUIRE(entry);
		std::vector<std::string> steps;
		const std::string path = (*entry)["names"].get<std::string>();
		for (size_t start = 0; start <= path.size();)
		{
			const size_t end = std::min(path.find('/', start), path.size());
			steps.push_back(path.substr(start, end - start));
			start = end + 1;
		}
		const std::optional<std::string> text = FileSystem::ReadTextFile(file);
		REQUIRE(text);
		std::vector<std::string> names;
		CollectNames(Json::parse(*text), steps, 0, names);
		return names;
	}

}

TEST_CASE("The script API description lists the engine's events and where projects name animation events")
{
	const Json api = Scripting::DescribeScriptApi();

	// Every event the engine sends, with its values, and nothing IsEngineEventName doesn't know.
	REQUIRE(api["events"].is_array());
	CHECK(api["events"].size() == Scripting::GetEngineEvents().size());
	for (const Json& event : api["events"])
	{
		CHECK(Scripting::IsEngineEventName(event["name"].get<std::string>()));
		CHECK_FALSE(event["doc"].get<std::string>().empty());
	}
	const Json* finished = FindNamed(api["events"], "animation finished");
	REQUIRE(finished);
	CHECK((*finished)["values"] == Json::array({ Json { { "name", "entity" }, { "type", "Entity" } }, Json { { "name", "clip" }, { "type", "str" } } }));
	const Json* changed = FindNamed(api["events"], "changed");
	REQUIRE(changed);
	CHECK((*changed)["values"].size() == 2);
	CHECK((*changed)["values"][1]["name"] == "widget");
	CHECK((*FindNamed(api["events"], "game quitting"))["values"].empty());
	// The events of paths, debris and effects, so ForgeScript completes and checks them.
	const auto valueNames = [&](const char* name)
	{
		std::vector<std::string> names;
		if (const Json* event = FindNamed(api["events"], name))
		{
			for (const Json& value : (*event)["values"])
				names.push_back(value["name"].get<std::string>() + ":" + value["type"].get<std::string>());
		}
		return names;
	};
	CHECK(valueNames("path ended") == std::vector<std::string> { "entity:Entity", "path:Entity" });
	CHECK(valueNames("debris landed") == std::vector<std::string> { "entity:Entity", "position:Vec3", "speed:float" });
	CHECK(valueNames("effect finished") == std::vector<std::string> { "entity:Entity" });

	// The paths find the names the engine itself saves: a model's import settings and a sprite's frames.
	const std::filesystem::path folder = BellowsTests::GetTestOutputDirectory() / "EventFiles";
	std::filesystem::remove_all(folder);
	std::filesystem::create_directories(folder);
	MeshImportSettings settings;
	settings.Clips["Walk"].Events = { { 0.25f, "footstep" }, { 0.75f, "footstep left" } };
	settings.Clips["Jump"].Events = { { 0.1f, "takeoff" } };
	REQUIRE(settings.Save(folder / "hero.glb"));
	std::vector<std::string> modelNames = NamesInFile(api, ".bimport", MeshImportSettings::GetFilePath(folder / "hero.glb"));
	std::sort(modelNames.begin(), modelNames.end());
	CHECK(modelNames == std::vector<std::string> { "footstep", "footstep left", "takeoff" });

	SpriteFrames frames;
	SpriteClip run;
	run.Name = "Run";
	run.Frames = { SpriteFrame { "", 0, 1.0f, "step" }, SpriteFrame { "", 1, 1.0f, "" }, SpriteFrame { "", 2, 1.0f, "step" } };
	REQUIRE(frames.AddClip(run));
	REQUIRE(FileSystem::WriteTextFile(folder / "hero.bspriteframes", frames.ToJson().dump(1, '\t')));
	CHECK(NamesInFile(api, ".bspriteframes", folder / "hero.bspriteframes") == std::vector<std::string> { "step", "step" });
	// A timeline's event keys, and not its clip keys' clip names.
	Timeline timeline;
	timeline.SetLength(2.0f);
	TimelineTrack events;
	events.Type = TimelineTrackType::Event;
	events.Keys = { TimelineKey { 0.5f, glm::vec4(0.0f), "", "lift leaving" }, TimelineKey { 1.5f, glm::vec4(0.0f), "", "lift arrived" } };
	TimelineTrack clips;
	clips.Type = TimelineTrackType::Clip;
	clips.Keys = { TimelineKey { 0.0f, glm::vec4(0.0f), "", "Wave" } };
	REQUIRE(timeline.AddTrack(events));
	REQUIRE(timeline.AddTrack(clips));
	REQUIRE(FileSystem::WriteTextFile(folder / "lift.btimeline", timeline.ToJson().dump(1, '\t')));
	CHECK(NamesInFile(api, ".btimeline", folder / "lift.btimeline") == std::vector<std::string> { "lift leaving", "lift arrived" });

	// Model and sprite events send what 'animation finished' does; a timeline's send what 'timeline finished' does.
	const Json* timelineFinished = FindNamed(api["events"], "timeline finished");
	REQUIRE(timelineFinished);
	for (const Json& file : api["event_files"])
		CHECK(file["values"] == (file["extension"] == ".btimeline" ? (*timelineFinished)["values"] : (*finished)["values"]));
}
