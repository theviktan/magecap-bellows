#include <doctest/doctest.h>

#include "TestUtilities.h"

#include "Bellows/Animation/AnimationClip.h"
#include "Bellows/Asset/MeshImporter.h"
#include "Bellows/Core/Log.h"
#include "Bellows/Renderer/Mesh.h"
#include "Bellows/Scene/AnimatorSystem.h"
#include "Bellows/Scene/Components.h"

#include <algorithm>
#include <string>
#include <vector>

using namespace Bellows;

namespace {

	Ref<Mesh> Import(const char* name, std::vector<LogMessage>& messages)
	{
		const uint64_t before = Log::GetLatestSequence();
		Ref<Mesh> mesh = MeshImporter::ImportGLTF(BellowsTests::GetSourceDirectory() / "BellowsTests" / "Data" / name);
		messages = Log::GetMessagesSince(before);
		REQUIRE(mesh);
		return mesh;
	}

	// The one message at this level that holds every one of 'parts'.
	bool Logged(const std::vector<LogMessage>& messages, LogLevel level, std::initializer_list<const char*> parts)
	{
		return std::any_of(messages.begin(), messages.end(), [&](const LogMessage& message)
			{
				return message.Level == level && std::all_of(parts.begin(), parts.end(),
					[&](const char* part) { return message.Text.find(part) != std::string::npos; });
			});
	}

	size_t CountWarnings(const std::vector<LogMessage>& messages)
	{
		return static_cast<size_t>(std::count_if(messages.begin(), messages.end(), [](const LogMessage& message) { return message.Level == LogLevel::Warn; }));
	}

	const Submesh& FindSubmesh(const Mesh& mesh, const char* name)
	{
		const std::vector<Submesh>& submeshes = mesh.GetSubmeshes();
		const auto found = std::find_if(submeshes.begin(), submeshes.end(), [&](const Submesh& submesh) { return submesh.Name == name; });
		REQUIRE(found != submeshes.end());
		return *found;
	}

	// Where a skinned submesh's vertices are drawn for these skin matrices: the lowest and highest.
	std::pair<glm::vec3, glm::vec3> DrawnBounds(const Mesh& mesh, const Submesh& submesh, const std::vector<glm::mat4>& skinMatrices)
	{
		glm::vec3 low(1e9f), high(-1e9f);
		for (uint32_t v = submesh.BaseVertex; v < submesh.BaseVertex + submesh.VertexCount; v++)
		{
			const SkinVertex& skin = mesh.GetSkin()->Vertices[v];
			glm::mat4 matrix(0.0f);
			for (int k = 0; k < 4; k++)
				matrix += skinMatrices[skin.Joints[k]] * skin.Weights[k];
			const glm::vec3 drawn = glm::vec3(matrix * glm::vec4(mesh.GetVertices()[v].Position, 1.0f));
			low = glm::min(low, drawn);
			high = glm::max(high, drawn);
		}
		return { low, high };
	}

}

TEST_CASE("Importing a rigged model tells what it left out, and parts under a bone follow it")
{
	std::vector<LogMessage> messages;

	SUBCASE("A clean rig imports without warnings")
	{
		Import("SkinnedColumn.glb", messages);
		CHECK(CountWarnings(messages) == 0);
		CHECK(Logged(messages, LogLevel::Info, { "'SkinnedColumn.glb' is skinned: 2 joints, 3 animations" }));
	}

	SUBCASE("Each mistake gets one line, naming what it's about")
	{
		const Ref<Mesh> mesh = Import("SkinnedImportCases.glb", messages);
		CHECK(Logged(messages, LogLevel::Warn, { "shape keys (morph targets)", "'Hat'" }));
		CHECK(Logged(messages, LogLevel::Warn, { "more than 4 bone influences", "'Column'" }));
		CHECK(Logged(messages, LogLevel::Warn, { "another armature", "'Blob'" }));
		CHECK(Logged(messages, LogLevel::Warn, { "animations move 'Column'", "aren't bones" }));
		CHECK(CountWarnings(messages) == 4);
		CHECK(Logged(messages, LogLevel::Info, { "'Hat' follow the bone" }));

		// What still imports: the skeleton, both clips (their bone keys), the frozen Blob.
		REQUIRE(mesh->GetSkin());
		CHECK(mesh->GetSkin()->Rig->GetJointCount() == 2);
		CHECK(mesh->GetSkin()->Clips.size() == 2);
		CHECK(FindSubmesh(*mesh, "Blob").Skinned == false);
	}

	SUBCASE("The hat on the Top bone turns with it")
	{
		const Ref<Mesh> mesh = Import("SkinnedImportCases.glb", messages);
		const MeshSkin& skin = *mesh->GetSkin();
		const Submesh& hat = FindSubmesh(*mesh, "Hat");
		CHECK(hat.Skinned);

		// At rest, where the file puts it: on the column's top, 2 to 2.2 m up.
		const auto [restLow, restHigh] = DrawnBounds(*mesh, hat, skin.RestSkinMatrices);
		CHECK(restLow.y == doctest::Approx(2.0f));
		CHECK(restHigh.y == doctest::Approx(2.2f));

		// Bend at 1 s turns Top 90 degrees about Z: the hat now sticks out sideways from the knee, 1 to 1.2 m along -X.
		std::vector<JointPose> pose = skin.Rig->GetRestPose();
		skin.FindClip("Bend")->Sample(1.0f, pose);
		std::vector<glm::mat4> model, skinMatrices;
		skin.Rig->ComputeModelMatrices(pose, model);
		skin.Rig->ComputeSkinMatrices(model, skinMatrices);
		const auto [bentLow, bentHigh] = DrawnBounds(*mesh, hat, skinMatrices);
		CHECK(bentLow.x == doctest::Approx(-1.2f));
		CHECK(bentHigh.x == doctest::Approx(-1.0f));
		CHECK((bentLow.y + bentHigh.y) * 0.5f == doctest::Approx(1.0f));
	}
}

TEST_CASE("A loop seam is the bone whose last pose doesn't meet its first")
{
	std::vector<LogMessage> messages;
	const Ref<Mesh> cases = Import("SkinnedImportCases.glb", messages);
	const MeshSkin& skin = *cases->GetSkin();
	CHECK_FALSE(FindLoopSeam(*skin.FindClip("Bend"), *skin.Rig));
	const std::optional<LoopSeam> lean = FindLoopSeam(*skin.FindClip("Lean"), *skin.Rig);
	REQUIRE(lean);
	CHECK(lean->Bone == "Top");
	CHECK(lean->Degrees == doctest::Approx(30.0f).epsilon(0.01));
	CHECK(lean->Meters == doctest::Approx(0.0f).scale(1.0f));
	// Within the tolerance, no seam.
	CHECK_FALSE(FindLoopSeam(*skin.FindClip("Lean"), *skin.Rig, 31.0f, 0.005f));

	const Ref<Mesh> column = Import("SkinnedColumn.glb", messages);
	const MeshSkin& columnSkin = *column->GetSkin();
	// Wave comes back to where it starts (turn, lift and scale); Walk walks 2 m and turns a quarter turn.
	CHECK_FALSE(FindLoopSeam(*columnSkin.FindClip("Wave"), *columnSkin.Rig));
	const std::optional<LoopSeam> walk = FindLoopSeam(*columnSkin.FindClip("Walk"), *columnSkin.Rig);
	REQUIRE(walk);
	CHECK(walk->Bone == "Base");
	CHECK(walk->Meters == doctest::Approx(2.0f));
	CHECK(walk->Degrees == doctest::Approx(90.0f).epsilon(0.01));

	// With root motion on, Walk's travel and turn are the entity's: as the Animator plays it, it loops cleanly.
	AnimatorComponent animator;
	CHECK(AnimatorSystem::FindLoopSeam(animator, *columnSkin.FindClip("Walk"), *columnSkin.Rig));
	animator.RootMotion = true;
	CHECK_FALSE(AnimatorSystem::FindLoopSeam(animator, *columnSkin.FindClip("Walk"), *columnSkin.Rig));
	CHECK(AnimatorSystem::FindLoopSeam(animator, *skin.FindClip("Lean"), *skin.Rig));
}
