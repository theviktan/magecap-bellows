#include <doctest/doctest.h>

#include "TestUtilities.h"

#include "Bellows/Animation/Retargeting.h"
#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Asset/MeshImporter.h"
#include "Bellows/Renderer/Mesh.h"
#include "Bellows/Scene/AnimatorSystem.h"
#include "Bellows/Scene/Components.h"
#include "Bellows/Scene/Entity.h"
#include "Bellows/Scene/Scene.h"
#include "Bellows/Scene/SceneSerializer.h"
#include "Bellows/Scripting/ScriptApiDefinition.h"

#include <cmath>
#include <string>
#include <vector>

using namespace Bellows;

namespace {

	Ref<Mesh> LoadModel(const char* name)
	{
		Ref<Mesh> mesh = MeshImporter::ImportGLTF(BellowsTests::GetSourceDirectory() / "BellowsTests" / "Data" / name);
		REQUIRE(mesh);
		REQUIRE(mesh->GetSkin());
		return mesh;
	}

	bool Near(const glm::vec3& a, const glm::vec3& b, float tolerance = 2e-3f)
	{
		return glm::length(a - b) <= tolerance;
	}

	// The joints' places for a clip at a time, in the skeleton's model space.
	std::vector<glm::vec3> Places(const Skeleton& skeleton, const AnimationClip& clip, float time)
	{
		std::vector<JointPose> pose = skeleton.GetRestPose();
		clip.Sample(time, pose);
		std::vector<glm::mat4> model;
		skeleton.ComputeModelMatrices(pose, model);
		std::vector<glm::vec3> places;
		for (const glm::mat4& matrix : model)
			places.push_back(glm::vec3(matrix[3]));
		return places;
	}

	const glm::vec3 c_Forward45 = glm::normalize(glm::vec3(0.0f, -1.0f, 1.0f));	// Down and forward
	const glm::vec3 c_Back45 = glm::normalize(glm::vec3(0.0f, -1.0f, -1.0f));	// Down and back

	// The data folder as a project's assets, for the Animator to load the short leg by path.
	struct DataAssets
	{
		DataAssets() { AssetManager::SetAssetDirectory(BellowsTests::GetSourceDirectory() / "BellowsTests" / "Data"); }
		~DataAssets() { AssetManager::SetAssetDirectory({}); }
	};

}

TEST_CASE("Bones match by name without a rig's prefix, case or punctuation, and by mapping")
{
	CHECK(Retargeting::NormalizeBoneName("mixamorig:Left_Arm") == "leftarm");
	CHECK(Retargeting::NormalizeBoneName("Armature|Hips") == "hips");
	CHECK(Retargeting::NormalizeBoneName("Spine 1") == "spine1");
	CHECK(Retargeting::NormalizeBoneName("rig:") == "");

	const Ref<Mesh> leg = LoadModel("SkinnedLeg.glb");
	const Ref<Mesh> shortLeg = LoadModel("SkinnedLegShort.glb");
	const Skeleton& target = *leg->GetSkin()->Rig;
	const Skeleton& source = *shortLeg->GetSkin()->Rig;
	// The long leg's Hip, Knee, Ankle against the short leg's rig:Hips, rig:Knee, rig:Ankle.
	CHECK(Retargeting::MatchBones(source, target, {}) == std::vector<int32_t> { -1, 1, 2 });
	CHECK(Retargeting::MatchBones(source, target, { { "rig:Hips", "Hip" } }) == std::vector<int32_t> { 0, 1, 2 });
	// A mapping wins over a name, and its source bone no longer matches by name elsewhere.
	CHECK(Retargeting::MatchBones(source, target, { { "rig:Knee", "Ankle" } }) == std::vector<int32_t> { -1, -1, 1 });
	// A mapping to a bone the source doesn't have leaves that bone to its name.
	CHECK(Retargeting::MatchBones(source, target, { { "rig:Tail", "Knee" } }) == std::vector<int32_t> { -1, 1, 2 });
}

TEST_CASE("A retargeted clip moves another skeleton the same way, in its own size and its own bones' axes")
{
	const Ref<Mesh> leg = LoadModel("SkinnedLeg.glb");
	const Ref<Mesh> shortLeg = LoadModel("SkinnedLegShort.glb");
	const Skeleton& target = *leg->GetSkin()->Rig;
	const Skeleton& source = *shortLeg->GetSkin()->Rig;
	const Ref<AnimationClip> kick = shortLeg->GetSkin()->FindClip("Kick");
	REQUIRE(kick);

	// The short leg itself: at 0.5 s the thigh points 45 degrees forward and the shin 45 degrees back.
	const std::vector<glm::vec3> own = Places(source, *kick, 0.5f);
	CHECK(Near(glm::normalize(own[1] - own[0]), c_Forward45));
	CHECK(Near(glm::normalize(own[2] - own[1]), c_Back45));

	const std::vector<int32_t> match = Retargeting::MatchBones(source, target, { { "rig:Hips", "Hip" } });
	const Ref<AnimationClip> retargeted = Retargeting::RetargetClip(*kick, source, target, match);
	REQUIRE(retargeted);
	CHECK(retargeted->GetName() == "Kick");
	CHECK(retargeted->GetDuration() == doctest::Approx(1.0f));

	SUBCASE("At rest where the clip rests, and the same shape at its height, twice as tall")
	{
		const std::vector<glm::vec3> start = Places(target, *retargeted, 0.0f);
		CHECK(Near(start[0], { 0.0f, 2.0f, 0.0f }));
		CHECK(Near(start[2], { 0.0f, 0.0f, 0.0f }));
		const std::vector<glm::vec3> kicked = Places(target, *retargeted, 0.5f);
		// The hips rise 0.1 m in the short leg, 0.2 m in one twice its height.
		CHECK(Near(kicked[0], { 0.0f, 2.2f, 0.0f }));
		CHECK(Near(glm::normalize(kicked[1] - kicked[0]), c_Forward45));
		CHECK(Near(glm::normalize(kicked[2] - kicked[1]), c_Back45));
		// The long leg's bones keep their own lengths.
		CHECK(glm::length(kicked[1] - kicked[0]) == doctest::Approx(1.0f));
		CHECK(glm::length(kicked[2] - kicked[1]) == doctest::Approx(1.0f));
		// Between keys too (the knee's own axes differ from the short leg's, yet it bends the same way).
		const std::vector<glm::vec3> partway = Places(target, *retargeted, 0.25f), sourcePartway = Places(source, *kick, 0.25f);
		CHECK(Near(glm::normalize(partway[2] - partway[1]), glm::normalize(sourcePartway[2] - sourcePartway[1]), 0.02f));
	}

	SUBCASE("Unmatched bones keep their rest pose; only a bone the clip moves carries the movement")
	{
		const std::vector<int32_t> unmapped = Retargeting::MatchBones(source, target, {});
		const Ref<AnimationClip> partial = Retargeting::RetargetClip(*kick, source, target, unmapped);
		REQUIRE(partial);
		const std::vector<glm::vec3> kicked = Places(target, *partial, 0.5f);
		// The hip doesn't follow, so the thigh hangs straight down; the knee still bends its 90 degrees
		// (in model space, the shin turns 45 degrees back from where the source thigh pointed).
		CHECK(Near(kicked[0], { 0.0f, 2.0f, 0.0f }));
		CHECK(Near(kicked[1], { 0.0f, 1.0f, 0.0f }));
		CHECK(Near(glm::normalize(kicked[2] - kicked[1]), c_Back45));
	}

	SUBCASE("Nothing matched, nothing to play")
	{
		const Ref<Mesh> column = LoadModel("SkinnedColumn.glb");
		const std::vector<int32_t> none = Retargeting::MatchBones(source, *column->GetSkin()->Rig, {});
		CHECK(Retargeting::RetargetClip(*kick, source, *column->GetSkin()->Rig, none) == nullptr);
	}
}

TEST_CASE("An Animator plays clips from its clip sources, and they save")
{
	DataAssets assets;
	const Ref<Mesh> leg = LoadModel("SkinnedLeg.glb");
	Scene scene;
	Entity entity = scene.CreateEntity("Leg");
	MeshRendererComponent& meshRenderer = entity.AddComponent<MeshRendererComponent>();
	meshRenderer.MeshPath = "SkinnedLeg.glb";
	meshRenderer.LoadedMeshPath = meshRenderer.MeshPath;
	meshRenderer.RuntimeMesh = leg;
	AnimatorComponent& animator = entity.AddComponent<AnimatorComponent>();
	animator.ClipSources = { "SkinnedLegShort.glb" };
	animator.BoneMap = { { "rig:Hips", "Hip" } };
	const MeshSkin& skin = *leg->GetSkin();

	SUBCASE("The clips: the mesh's own first, then the sources', and a name already taken left out")
	{
		const std::vector<Ref<AnimationClip>>& clips = AnimatorSystem::GetClips(animator, skin);
		REQUIRE(clips.size() == 2);
		CHECK(clips[0] == skin.Clips[0]);
		CHECK(clips[1]->GetName() == "Kick");
		CHECK(AnimatorSystem::CountMatchedBones(animator, skin, *AssetManager::GetMesh("SkinnedLegShort.glb")) == 3);
		const Scripting::AnimatorRef ref { Scripting::ScriptEntity(entity) };
		CHECK(Scripting::Detail::AnimatorClips(ref) == std::vector<std::string> { "Step", "Kick" });

		// Kept until something it was made from changes.
		const Ref<AnimationClip> kick = clips[1];
		CHECK(AnimatorSystem::FindClip(animator, skin, "Kick") == kick);
		animator.BoneMap.clear();
		CHECK(AnimatorSystem::FindClip(animator, skin, "Kick") != kick);
		CHECK(AnimatorSystem::CountMatchedBones(animator, skin, *AssetManager::GetMesh("SkinnedLegShort.glb")) == 2);

		animator.ClipSources = { "SkinnedLeg.glb", "Missing.glb" };
		CHECK(AnimatorSystem::GetClips(animator, skin).size() == 1);
	}

	SUBCASE("In the game")
	{
		animator.Clip = "Kick";
		scene.OnRuntimeStart();
		scene.OnUpdateRuntime(Timestep(0.5f));
		Entity running = scene.FindEntityByName("Leg");
		const AnimatorComponent& playing = running.GetComponent<AnimatorComponent>();
		CHECK(playing.RuntimePlayer.GetMotionName() == "Kick");
		REQUIRE(playing.RuntimeModelMatrices.size() == 3);
		CHECK(Near(glm::vec3(playing.RuntimeModelMatrices[0][3]), { 0.0f, 2.2f, 0.0f }));
		CHECK(Near(glm::normalize(glm::vec3(playing.RuntimeModelMatrices[1][3] - playing.RuntimeModelMatrices[0][3])), c_Forward45));
		scene.OnRuntimeStop();
	}

	SUBCASE("Saving, and a damaged file")
	{
		const Json json = SceneSerializer::SerializeToJson(scene);
		Scene loaded("Loaded");
		REQUIRE(SceneSerializer::DeserializeFromJson(loaded, json));
		Entity read = loaded.FindEntityByName("Leg");
		REQUIRE(read);
		CHECK(read.GetComponent<AnimatorComponent>().ClipSources == std::vector<std::string> { "SkinnedLegShort.glb" });
		CHECK(read.GetComponent<AnimatorComponent>().BoneMap == std::vector<BoneMapping> { { "rig:Hips", "Hip" } });

		Json damaged = json;
		for (Json& item : damaged["Entities"])
		{
			if (!item.contains("Animator"))
				continue;
			item["Animator"]["ClipSources"].push_back(5);
			item["Animator"]["ClipSources"].push_back("");
			item["Animator"]["BoneMap"].push_back({ { "Source", "rig:Knee" } });
			item["Animator"]["BoneMap"].push_back("Knee");
		}
		Scene broken("Broken");
		REQUIRE(SceneSerializer::DeserializeFromJson(broken, damaged));
		Entity kept = broken.FindEntityByName("Leg");
		REQUIRE(kept);
		CHECK(kept.GetComponent<AnimatorComponent>().ClipSources.size() == 1);
		CHECK(kept.GetComponent<AnimatorComponent>().BoneMap.size() == 1);
	}
}
