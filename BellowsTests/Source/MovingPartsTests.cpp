#include <doctest/doctest.h>

#include "TestUtilities.h"

#include "Bellows/Animation/AnimationPlayer.h"
#include "Bellows/Asset/MeshImporter.h"
#include "Bellows/Core/FileSystem.h"
#include "Bellows/Renderer/Mesh.h"
#include "Bellows/Scene/Components.h"
#include "Bellows/Scene/Entity.h"
#include "Bellows/Scene/Scene.h"
#include "Bellows/Scripting/ScriptApi.h"
#include "Bellows/Serialization/JsonUtils.h"

#include <glm/gtc/quaternion.hpp>

#include <cmath>
#include <cstring>
#include <filesystem>
#include <functional>
#include <string>
#include <utility>
#include <vector>

using namespace Bellows;

namespace {

	// MageCap Forge's Foundry fixture (Forge 2.79.0, commit 332fdab): a door, a post, two sails, a wheel and
	// a lamp, flat nodes with no skin. "Open" (no loop) turns the door on its hinge, at 1 s standing at
	// (1.5, 0, 0.5) turned -90 degrees about Y; "Spin-loop" (loops) turns the sails a whole turn about
	// their hub, -90 degrees at 0.5 s, and spins the wheel; "Blink" (no loop) holds the lamp, then jumps.
	std::filesystem::path FixturePath()
	{
		return BellowsTests::GetSourceDirectory() / "BellowsTests" / "Data" / "FoundryMovingParts.glb";
	}

	Ref<Mesh> LoadMovingParts(const std::filesystem::path& path = FixturePath())
	{
		Ref<Mesh> mesh = MeshImporter::ImportGLTF(path);
		REQUIRE(mesh);
		REQUIRE(mesh->GetSkin());
		return mesh;
	}

	int32_t JointNamed(const Skeleton& skeleton, const std::string& name)
	{
		for (size_t j = 0; j < skeleton.GetJoints().size(); j++)
		{
			if (skeleton.GetJoints()[j].Name == name)
				return static_cast<int32_t>(j);
		}
		return -1;
	}

	// The part's place (as the file's node would have it) for these skin matrices: skin = model * inverse bind.
	glm::mat4 PartPlace(const Skeleton& skeleton, const std::vector<glm::mat4>& skin, int32_t joint)
	{
		REQUIRE(joint >= 0);
		return skin[static_cast<size_t>(joint)] * glm::inverse(skeleton.GetJoints()[static_cast<size_t>(joint)].InverseBind);
	}

	// How far a part has turned from its rest, in degrees.
	float TurnedDegrees(const Skeleton& skeleton, const std::vector<glm::mat4>& skin, int32_t joint)
	{
		const glm::mat3 now = glm::mat3(PartPlace(skeleton, skin, joint));
		const glm::mat3 rest = glm::mat3(glm::inverse(skeleton.GetJoints()[static_cast<size_t>(joint)].InverseBind));
		const glm::mat3 turn = now * glm::inverse(rest);
		const float cosine = std::clamp((turn[0][0] + turn[1][1] + turn[2][2] - 1.0f) * 0.5f, -1.0f, 1.0f);
		return glm::degrees(std::acos(cosine));
	}

	// The fixture written again with its glTF JSON changed by 'edit', for marks the fixture doesn't have.
	std::filesystem::path EditedFixture(const char* name, const std::function<void(Json&)>& edit, const std::filesystem::path& source = FixturePath())
	{
		const Buffer file = FileSystem::ReadBinaryFile(source);
		std::vector<uint8_t> bytes(file.Data(), file.Data() + file.Size());
		uint32_t jsonLength = 0;
		std::memcpy(&jsonLength, bytes.data() + 12, 4);
		Json json = ParseJson(std::string_view(reinterpret_cast<const char*>(bytes.data() + 20), jsonLength));
		REQUIRE(json.is_object());
		edit(json);
		std::string text = json.dump();
		while (text.size() % 4 != 0)
			text += ' ';
		std::vector<uint8_t> rest(bytes.begin() + 20 + jsonLength, bytes.end());
		std::vector<uint8_t> out(bytes.begin(), bytes.begin() + 12);
		const uint32_t length = static_cast<uint32_t>(text.size());
		out.insert(out.end(), reinterpret_cast<const uint8_t*>(&length), reinterpret_cast<const uint8_t*>(&length) + 4);
		out.insert(out.end(), bytes.begin() + 16, bytes.begin() + 20);
		out.insert(out.end(), text.begin(), text.end());
		out.insert(out.end(), rest.begin(), rest.end());
		const uint32_t total = static_cast<uint32_t>(out.size());
		std::memcpy(out.data() + 8, &total, 4);
		const std::filesystem::path path = BellowsTests::GetTestOutputDirectory() / name;
		REQUIRE(FileSystem::WriteBinaryFile(path, out.data(), out.size()));
		return path;
	}

}

TEST_CASE("A model whose animations move its parts imports a skeleton of those parts, drawn at rest where the file puts them")
{
	const Ref<Mesh> mesh = LoadMovingParts();
	const MeshSkin& skin = *mesh->GetSkin();
	const Skeleton& rig = *skin.Rig;

	// The five parts the animations move become joints; the post, which nothing moves, doesn't.
	CHECK(rig.GetJointCount() == 5);
	for (const char* part : { "Door", "Sail", "Sail 2", "Wheel", "Lamp" })
	{
		CAPTURE(part);
		CHECK(JointNamed(rig, part) >= 0);
	}
	CHECK(JointNamed(rig, "Post") < 0);
	for (const Submesh& submesh : mesh->GetSubmeshes())
	{
		CAPTURE(submesh.Name);
		CHECK(submesh.Skinned == (submesh.Name != "Post"));
	}

	// At rest every part is drawn where the file puts it: its skin matrix changes nothing.
	std::vector<glm::mat4> model, matrices;
	rig.ComputeModelMatrices(rig.GetRestPose(), model);
	rig.ComputeSkinMatrices(model, matrices);
	for (const glm::mat4& matrix : matrices)
	{
		for (int column = 0; column < 4; column++)
			for (int row = 0; row < 4; row++)
				CHECK(matrix[column][row] == doctest::Approx(column == row ? 1.0f : 0.0f).epsilon(1e-5).scale(1.0f));
	}

	// The clips, with their names as Foundry shows them and whether they loop as the file says.
	REQUIRE(skin.Clips.size() == 3);
	const Ref<AnimationClip> open = skin.FindClip("Open");
	const Ref<AnimationClip> spin = skin.FindClip("Spin");
	const Ref<AnimationClip> blink = skin.FindClip("Blink");
	REQUIRE(open);
	REQUIRE(spin);
	REQUIRE(blink);
	CHECK_FALSE(skin.FindClip("Spin-loop"));
	CHECK(open->GetLoop() == std::optional<bool>(false));
	CHECK(spin->GetLoop() == std::optional<bool>(true));
	CHECK(blink->GetLoop() == std::optional<bool>(false));
}

TEST_CASE("Foundry's clips move the parts as Foundry and Godot play them")
{
	const Ref<Mesh> mesh = LoadMovingParts();
	const MeshSkin& skin = *mesh->GetSkin();
	const Skeleton& rig = *skin.Rig;
	std::vector<glm::mat4> matrices;
	AnimationPlayer player;

	SUBCASE("Open: at 1 s the door stands at (1.5, 0, 0.5), turned -90 degrees about Y")
	{
		player.Play(skin.FindClip("Open"));
		player.Update(1.0f, 1.0f, true);
		REQUIRE(player.ComputeSkinMatrices(rig, matrices));
		const glm::mat4 door = PartPlace(rig, matrices, JointNamed(rig, "Door"));
		CHECK(door[3].x == doctest::Approx(1.5f).epsilon(1e-4));
		CHECK(door[3].y == doctest::Approx(0.0f).scale(1.0f).epsilon(1e-4));
		CHECK(door[3].z == doctest::Approx(0.5f).epsilon(1e-4));
		// -90 degrees about Y turns +X to +Z.
		const glm::vec3 x = glm::normalize(glm::vec3(door[0]));
		CHECK(x.x == doctest::Approx(0.0f).scale(1.0f).epsilon(1e-4));
		CHECK(x.z == doctest::Approx(1.0f).epsilon(1e-4));
	}
	SUBCASE("Spin: at 0.5 s the sails have turned 90 degrees about their hub")
	{
		player.Play(skin.FindClip("Spin"));
		player.Update(0.5f, 1.0f, true);
		REQUIRE(player.ComputeSkinMatrices(rig, matrices));
		CHECK(TurnedDegrees(rig, matrices, JointNamed(rig, "Sail")) == doctest::Approx(90.0f).epsilon(1e-3));
		CHECK(TurnedDegrees(rig, matrices, JointNamed(rig, "Sail 2")) == doctest::Approx(90.0f).epsilon(1e-3));
	}
}

TEST_CASE("A clip loops or plays once as its file says, whatever the Animator's Loop; clips with no mark follow the Animator")
{
	const Ref<Mesh> mesh = LoadMovingParts();
	Scene scene("Parts");
	Entity mill = scene.CreateEntity("Mill");
	MeshRendererComponent& meshRenderer = mill.AddComponent<MeshRendererComponent>();
	meshRenderer.MeshPath = "Models/FoundryMovingParts.glb";
	meshRenderer.LoadedMeshPath = meshRenderer.MeshPath;
	meshRenderer.RuntimeMesh = mesh;
	AnimatorComponent& edited = mill.AddComponent<AnimatorComponent>();

	std::vector<std::string> finished;
	const Scripting::ScriptEventListenerID listener = Scripting::AddScriptEventListener(
		[&](const std::string& event, const Scripting::ScriptValueList& values, const Scripting::ScriptEventDelivery&)
		{
			if (event == "animation finished" && values.size() == 2)
				finished.push_back(std::get<std::string>(values[1].Data));
		});

	SUBCASE("Open doesn't loop, though the Animator's Loop is on")
	{
		edited.Clip = "Open";
		edited.Loop = true;
		scene.OnRuntimeStart();
		AnimatorComponent& animator = mill.GetComponent<AnimatorComponent>();
		const float length = mesh->GetSkin()->FindClip("Open")->GetDuration();
		scene.OnUpdateRuntime(Timestep(length * 0.5f));
		CHECK(animator.RuntimePlayer.IsPlaying());
		scene.OnUpdateRuntime(Timestep(length));
		CHECK_FALSE(animator.RuntimePlayer.IsPlaying());
		CHECK(finished == std::vector<std::string> { "Open" });
	}
	SUBCASE("Spin loops, though the Animator's Loop is off")
	{
		edited.Clip = "Spin";
		edited.Loop = false;
		scene.OnRuntimeStart();
		AnimatorComponent& animator = mill.GetComponent<AnimatorComponent>();
		const float length = mesh->GetSkin()->FindClip("Spin")->GetDuration();
		for (int i = 0; i < 5; i++)
			scene.OnUpdateRuntime(Timestep(length * 0.7f));
		CHECK(animator.RuntimePlayer.IsPlaying());
		CHECK(finished.empty());
	}
	scene.OnRuntimeStop();
	Scripting::RemoveScriptEventListener(listener);
}

TEST_CASE("A -loop name marks a clip that loops, its extras win over its name, and with neither the Animator decides")
{
	SUBCASE("A name alone")
	{
		const std::filesystem::path path = EditedFixture("MovingPartsNamesOnly.glb", [](Json& json)
		{
			for (Json& animation : json["animations"])
				animation.erase("extras");
		});
		const Ref<Mesh> mesh = LoadMovingParts(path);
		REQUIRE(mesh->GetSkin()->FindClip("Spin"));
		CHECK(mesh->GetSkin()->FindClip("Spin")->GetLoop() == std::optional<bool>(true));
		REQUIRE(mesh->GetSkin()->FindClip("Open"));
		CHECK_FALSE(mesh->GetSkin()->FindClip("Open")->GetLoop().has_value());
		CHECK(mesh->GetSkin()->FindClip("Open")->Loops(true));
		CHECK_FALSE(mesh->GetSkin()->FindClip("Open")->Loops(false));
	}
	SUBCASE("Extras saying no over a -loop name")
	{
		const std::filesystem::path path = EditedFixture("MovingPartsExtrasWin.glb", [](Json& json)
		{
			for (Json& animation : json["animations"])
			{
				if (animation.value("name", "") == "Spin-loop")
					animation["extras"]["magecapFoundry"]["loop"] = false;
			}
		});
		const Ref<Mesh> mesh = LoadMovingParts(path);
		REQUIRE(mesh->GetSkin()->FindClip("Spin"));
		CHECK(mesh->GetSkin()->FindClip("Spin")->GetLoop() == std::optional<bool>(false));
	}
	SUBCASE("Extras that aren't a yes or no are left out")
	{
		const std::filesystem::path path = EditedFixture("MovingPartsOddExtras.glb", [](Json& json)
		{
			for (Json& animation : json["animations"])
				animation["extras"] = Json { { "magecapFoundry", Json { { "loop", "sometimes" } } } };
		});
		const Ref<Mesh> mesh = LoadMovingParts(path);
		CHECK_FALSE(mesh->GetSkin()->FindClip("Open")->GetLoop().has_value());
		CHECK(mesh->GetSkin()->FindClip("Spin")->GetLoop() == std::optional<bool>(true));	// Its name still says so
	}
}

TEST_CASE("A skinned character's clips and clips that move nodes around it play in one model")
{
	// The column of Tools/GenerateTestModels.py, put on a "Lift" node that a new clip, "Rise", moves 2 m
	// along +Z (with Walk's keys): the character as a whole moves, as a Foundry clip on a character block does.
	const std::filesystem::path column = BellowsTests::GetSourceDirectory() / "BellowsTests" / "Data" / "SkinnedColumn.glb";
	const std::filesystem::path path = EditedFixture("ColumnOnLift.glb", [](Json& json)
	{
		Json& nodes = json["nodes"];
		const int lift = static_cast<int>(nodes.size());
		nodes.push_back(Json { { "name", "Lift" }, { "children", Json::array({ 1 }) } });
		json["scenes"][0]["nodes"] = Json::array({ 0, lift });
		int walkTranslation = -1;
		for (const Json& animation : json["animations"])
		{
			if (animation["name"] == "Walk")
			{
				for (const Json& channel : animation["channels"])
				{
					if (channel["target"]["path"] == "translation")
						walkTranslation = channel["sampler"].get<int>();
				}
				json["animations"].push_back(Json { { "name", "Rise" },
					{ "samplers", Json::array({ animation["samplers"][walkTranslation] }) },
					{ "channels", Json::array({ Json { { "sampler", 0 }, { "target", Json { { "node", lift }, { "path", "translation" } } } } }) } });
				break;
			}
		}
		REQUIRE(walkTranslation >= 0);
	}, column);

	const Ref<Mesh> mesh = LoadMovingParts(path);
	const MeshSkin& skin = *mesh->GetSkin();
	const Skeleton& rig = *skin.Rig;
	REQUIRE(rig.GetJointCount() == 3);
	const int32_t lift = JointNamed(rig, "Lift");
	const int32_t base = JointNamed(rig, "Base");
	const int32_t top = JointNamed(rig, "Top");
	REQUIRE(lift >= 0);
	REQUIRE(base >= 0);
	REQUIRE(top >= 0);
	// Parents first: the lift carries the skeleton's root.
	CHECK(rig.GetJoints()[static_cast<size_t>(base)].Parent == lift);
	CHECK(rig.GetJoints()[static_cast<size_t>(top)].Parent == base);
	REQUIRE(skin.FindClip("Rise"));
	REQUIRE(skin.FindClip("Bend"));

	// At rest the column is drawn as before.
	std::vector<glm::mat4> model, matrices;
	rig.ComputeModelMatrices(rig.GetRestPose(), model);
	rig.ComputeSkinMatrices(model, matrices);
	const glm::vec3 restTop = glm::vec3(matrices[static_cast<size_t>(top)] * glm::vec4(0.0f, 2.0f, 0.0f, 1.0f));
	CHECK(glm::distance(restTop, glm::vec3(0.0f, 2.0f, 0.0f)) < 1e-4f);

	// Rise carries the whole skinned column 2 m along +Z; Bend, the skeleton's own clip, still bends it.
	AnimationPlayer player;
	player.Play(skin.FindClip("Rise"));
	player.Update(skin.FindClip("Rise")->GetDuration(), 1.0f, false);
	REQUIRE(player.ComputeSkinMatrices(rig, matrices));
	const glm::vec3 risen = glm::vec3(matrices[static_cast<size_t>(top)] * glm::vec4(0.0f, 2.0f, 0.0f, 1.0f));
	CHECK(glm::distance(risen, glm::vec3(0.0f, 2.0f, 2.0f)) < 1e-4f);

	player.Play(skin.FindClip("Bend"));
	player.Update(1.0f, 1.0f, true);
	REQUIRE(player.ComputeSkinMatrices(rig, matrices));
	const glm::vec3 bent = glm::vec3(matrices[static_cast<size_t>(top)] * glm::vec4(0.0f, 2.0f, 0.0f, 1.0f)) - glm::vec3(0.0f, 1.0f, 0.0f);
	CHECK(glm::degrees(std::atan2(-bent.x, bent.y)) == doctest::Approx(90.0f).epsilon(0.001));
}

TEST_CASE("A primitive with no whole triangle adds nothing, so the skin keeps one entry per vertex")
{
	// The lamp's mesh (the last part read) gets a second primitive whose indices make no whole triangle
	// (2 of them). It used to leave its vertices in the model without skin entries (the fuzz test found it).
	const std::filesystem::path path = EditedFixture("MovingPartsEmptyPrimitive.glb", [](Json& json)
	{
		Json& lamp = json["meshes"][json["nodes"][5]["mesh"].get<int>()];
		Json primitive = lamp["primitives"][0];
		Json accessor = json["accessors"][primitive["indices"].get<int>()];
		accessor["count"] = 2;
		accessor.erase("min");
		accessor.erase("max");
		primitive["indices"] = static_cast<int>(json["accessors"].size());
		json["accessors"].push_back(accessor);
		lamp["primitives"].push_back(primitive);
	});
	const Ref<Mesh> mesh = LoadMovingParts(path);
	CHECK(mesh->GetSkin()->Vertices.size() == mesh->GetVertices().size());
	CHECK(mesh->GetSubmeshes().size() == 6);
}

TEST_CASE("MageCap Forge's Foundry character plays its own clips and Foundry's clip that moves it and a crate")
{
	// Forge 2.80.0's fixture (commit 4112d03): the Walker, a 13-bone skinned body with a Sword under its
	// RightHand, at x 1 m turned 30 degrees about Y, with its own clips Walk and Wave; a Crate block at x 2.5 m;
	// and Foundry's clip Arrive, which moves the Walker's root node 1 m along x and the crate 0.5 m up.
	const Ref<Mesh> mesh = MeshImporter::ImportGLTF(BellowsTests::GetSourceDirectory() / "BellowsTests" / "Data" / "FoundryCharacter.glb");
	REQUIRE(mesh);
	REQUIRE(mesh->GetSkin());
	const MeshSkin& skin = *mesh->GetSkin();
	const Skeleton& rig = *skin.Rig;
	REQUIRE(skin.Clips.size() == 3);
	for (const char* clip : { "Arrive", "Walk", "Wave" })
	{
		CAPTURE(clip);
		CHECK(skin.FindClip(clip));
	}
	CHECK(skin.FindClip("Walk")->GetDuration() == doctest::Approx(1.03f).epsilon(0.01));
	CHECK(skin.FindClip("Wave")->GetDuration() == doctest::Approx(1.37f).epsilon(0.01));
	CHECK(skin.FindClip("Arrive")->GetDuration() == doctest::Approx(1.0f).epsilon(0.01));
	const int32_t hand = JointNamed(rig, "LeftHand");
	const int32_t walker = JointNamed(rig, "Walker");
	const int32_t crate = JointNamed(rig, "Crate");
	REQUIRE(hand >= 0);
	REQUIRE(walker >= 0);
	REQUIRE(crate >= 0);

	std::vector<glm::mat4> matrices;
	AnimationPlayer player;
	SUBCASE("Wave: at 0.5 s the left hand is above 1.8 m; at rest it's below 1 m")
	{
		std::vector<glm::mat4> model, rest;
		rig.ComputeModelMatrices(rig.GetRestPose(), model);
		rig.ComputeSkinMatrices(model, rest);
		CHECK(PartPlace(rig, rest, hand)[3].y < 1.0f);
		player.Play(skin.FindClip("Wave"));
		player.Update(0.5f, 1.0f, true);
		REQUIRE(player.ComputeSkinMatrices(rig, matrices));
		CHECK(PartPlace(rig, matrices, hand)[3].y > 1.8f);
	}
	SUBCASE("Arrive: at 1 s the Walker has moved 1 m along x and the crate 0.5 m up")
	{
		std::vector<glm::mat4> model, rest;
		rig.ComputeModelMatrices(rig.GetRestPose(), model);
		rig.ComputeSkinMatrices(model, rest);
		const glm::vec3 walkerRest = PartPlace(rig, rest, walker)[3];
		const glm::vec3 crateRest = PartPlace(rig, rest, crate)[3];
		CHECK(walkerRest.x == doctest::Approx(1.0f).epsilon(1e-4));
		CHECK(crateRest.x == doctest::Approx(2.5f).epsilon(1e-4));
		player.Play(skin.FindClip("Arrive"));
		player.Update(1.0f, 1.0f, true);
		REQUIRE(player.ComputeSkinMatrices(rig, matrices));
		const glm::vec3 walkerNow = PartPlace(rig, matrices, walker)[3];
		const glm::vec3 crateNow = PartPlace(rig, matrices, crate)[3];
		CHECK(walkerNow.x - walkerRest.x == doctest::Approx(1.0f).epsilon(1e-3));
		CHECK(crateNow.y - crateRest.y == doctest::Approx(0.5f).epsilon(1e-3));
		// The hand goes with the Walker.
		CHECK(PartPlace(rig, matrices, hand)[3].x - PartPlace(rig, rest, hand)[3].x == doctest::Approx(1.0f).epsilon(1e-3));
	}
}
