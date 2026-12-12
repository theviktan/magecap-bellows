#include <doctest/doctest.h>

#include "TestUtilities.h"

#include "Bellows/Asset/AssetManager.h"
#include "Bellows/Core/Application.h"
#include "Bellows/Math/Math.h"
#include "Bellows/Renderer/Image.h"
#include "Bellows/Renderer/Mesh.h"
#include "Bellows/Renderer/RenderDevice.h"
#include "Bellows/Renderer/Renderer.h"
#include "Bellows/Renderer/SceneRenderer.h"
#include "Bellows/Scene/AnimatorSystem.h"
#include "Bellows/Scene/Components.h"
#include "Bellows/Scene/Entity.h"
#include "Bellows/Scene/Scene.h"
#include "Bellows/Scene/SceneSerializer.h"
#include "Bellows/Scripting/ScriptEngine.h"

#include <glm/gtc/matrix_transform.hpp>

#include <filesystem>
#include <string>

using namespace Bellows;

namespace {

	// A project holding MageCap Forge's Foundry character: the Walker (Body, skinned, 13 bones), a Sword in
	// its right hand and a Crate beside it, with the clips Walk, Wave and Arrive.
	void UseCharacterProject(const char* name)
	{
		const std::filesystem::path assets = BellowsTests::GetTestOutputDirectory() / name;
		std::filesystem::create_directories(assets / "Models");
		std::filesystem::copy_file(BellowsTests::GetSourceDirectory() / "BellowsTests" / "Data" / "FoundryCharacter.glb",
			assets / "Models" / "FoundryCharacter.glb", std::filesystem::copy_options::overwrite_existing);
		AssetManager::SetAssetDirectory(assets);
	}

	Entity MakeCharacter(Scene& scene, const char* clip = nullptr)
	{
		Entity walker = scene.CreateEntity("Walker");
		walker.GetTransform().Translation = { 3.0f, 0.0f, -2.0f };
		walker.GetTransform().SetRotation(glm::vec3(0.0f, glm::radians(40.0f), 0.0f));
		// Loaded here, as the scene loads it when drawn (tests without a GPU draw nothing).
		MeshRendererComponent& meshRenderer = walker.AddComponent<MeshRendererComponent>();
		meshRenderer.MeshPath = "Models/FoundryCharacter.glb";
		meshRenderer.RuntimeMesh = AssetManager::GetMesh(meshRenderer.MeshPath);
		meshRenderer.LoadedMeshPath = meshRenderer.MeshPath;
		REQUIRE(meshRenderer.RuntimeMesh);
		if (clip)
			walker.AddComponent<AnimatorComponent>().Clip = clip;
		return walker;
	}

	bool Near(const glm::mat4& a, const glm::mat4& b, float tolerance = 1e-4f)
	{
		for (int column = 0; column < 4; column++)
		{
			for (int row = 0; row < 4; row++)
			{
				if (std::abs(a[column][row] - b[column][row]) > tolerance)
					return false;
			}
		}
		return true;
	}

}

TEST_CASE("Bone attachments and hidden pieces are saved with the scene, and older scenes load without them")
{
	Scene scene;
	Entity walker = scene.CreateEntity("Walker");
	auto& renderer = walker.AddComponent<MeshRendererComponent>();
	renderer.MeshPath = "Models/FoundryCharacter.glb";
	renderer.HiddenParts = { "Sword", "Crate" };
	Entity torch = scene.CreateEntity("Torch");
	scene.SetParent(torch, walker);
	torch.AddComponent<BoneAttachmentComponent>().Bone = "LeftHand";

	Json saved = SceneSerializer::SerializeEntityTree(walker);
	REQUIRE(saved.is_array());
	CHECK(saved[0]["MeshRenderer"]["HiddenParts"] == Json::array({ "Sword", "Crate" }));
	CHECK(saved[1]["BoneAttachment"]["Bone"] == "LeftHand");

	// A piece named twice is kept once; an empty name and one that isn't text are skipped.
	saved[0]["MeshRenderer"]["HiddenParts"].push_back("Sword");
	saved[0]["MeshRenderer"]["HiddenParts"].push_back("");
	saved[0]["MeshRenderer"]["HiddenParts"].push_back(7);
	Entity loaded = SceneSerializer::DeserializeEntityTree(scene, saved, true);
	REQUIRE(loaded);
	CHECK(loaded.GetComponent<MeshRendererComponent>().HiddenParts == std::vector<std::string> { "Sword", "Crate" });
	const std::vector<Entity> children = loaded.GetChildren();
	REQUIRE(children.size() == 1);
	REQUIRE(children[0].HasComponent<BoneAttachmentComponent>());
	CHECK(children[0].GetComponent<BoneAttachmentComponent>().Bone == "LeftHand");

	Json old = saved;
	old[0]["MeshRenderer"].erase("HiddenParts");
	old[1].erase("BoneAttachment");
	Entity oldEntity = SceneSerializer::DeserializeEntityTree(scene, old, true);
	CHECK(oldEntity.GetComponent<MeshRendererComponent>().HiddenParts.empty());
	CHECK_FALSE(oldEntity.GetChildren()[0].HasComponent<BoneAttachmentComponent>());

	// Duplicates and the play copy keep both.
	Entity duplicate = scene.DuplicateEntity(walker);
	CHECK(duplicate.GetComponent<MeshRendererComponent>().HiddenParts.size() == 2);
	CHECK(duplicate.GetChildren()[0].GetComponent<BoneAttachmentComponent>().Bone == "LeftHand");
}

TEST_CASE("A model's pieces are its nodes, by name, and only the pieces an entity hides are left out")
{
	UseCharacterProject("HiddenPartsNames");
	const Ref<Mesh> mesh = AssetManager::GetMesh("Models/FoundryCharacter.glb");
	REQUIRE(mesh);
	CHECK(mesh->GetPartNames() == std::vector<std::string> { "Body", "Sword", "Crate" });

	Scene scene;
	Entity walker = MakeCharacter(scene);
	Entity other = scene.CreateEntity("Other");
	MeshRendererComponent& otherRenderer = other.AddComponent<MeshRendererComponent>();
	otherRenderer.MeshPath = "Models/FoundryCharacter.glb";
	otherRenderer.RuntimeMesh = mesh;
	otherRenderer.LoadedMeshPath = otherRenderer.MeshPath;
	scene.OnRuntimeStart();
	scene.OnUpdateRuntime(Timestep(0.0f));
	MeshRendererComponent& renderer = walker.GetComponent<MeshRendererComponent>();
	REQUIRE(renderer.RuntimeMesh);
	renderer.HiddenParts = { "Sword", "Helmet" };	// A name the model doesn't have is kept and does nothing
	scene.UpdateHiddenParts();
	const auto& submeshes = renderer.RuntimeMesh->GetSubmeshes();
	REQUIRE(renderer.RuntimeHiddenSubmeshes.size() == submeshes.size());
	for (size_t i = 0; i < submeshes.size(); i++)
	{
		CAPTURE(submeshes[i].Name);
		CHECK((renderer.RuntimeHiddenSubmeshes[i] != 0) == (submeshes[i].Name == "Sword"));
	}
	CHECK(other.GetComponent<MeshRendererComponent>().RuntimeHiddenSubmeshes.empty());

	// Showing it again clears the list.
	renderer.HiddenParts.clear();
	scene.UpdateHiddenParts();
	CHECK(renderer.RuntimeHiddenSubmeshes.empty());
	scene.OnRuntimeStop();
	AssetManager::SetAssetDirectory({});
}

TEST_CASE("An entity on a bone moves with it through a clip, in its own place on the bone")
{
	UseCharacterProject("BoneAttachmentPose");
	Ref<Scene> scene = CreateRef<Scene>("Attached");
	Entity walker = MakeCharacter(*scene, "Wave");
	Entity torch = scene->CreateEntity("Torch");
	scene->SetParent(torch, walker);
	torch.AddComponent<BoneAttachmentComponent>().Bone = "LeftHand";
	scene->OnRuntimeStart();
	ScriptEngine::SetContextScene(scene.get());
	Entity playing = scene->TryGetEntityByUUID(walker.GetUUID());
	Entity held = scene->TryGetEntityByUUID(torch.GetUUID());
	REQUIRE(held);
	held.GetTransform().Translation = { 0.0f, 0.1f, 0.0f };
	scene->OnUpdateRuntime(Timestep(0.0f));
	const MeshRendererComponent& renderer = playing.GetComponent<MeshRendererComponent>();
	REQUIRE(renderer.RuntimeMesh);
	const Skeleton& skeleton = *renderer.RuntimeMesh->GetSkin()->Rig;
	const int32_t hand = skeleton.FindJoint("LeftHand");
	REQUIRE(hand >= 0);
	const glm::mat4 turn = AnimatorSystem::SkinnedPartTransform(*renderer.RuntimeMesh);
	const glm::mat4 local = held.GetTransform().GetTransform();

	// At rest (the clip's first frame is close to it, so check the bone itself): the parent's world, then the
	// bone, then the entity's own place.
	const glm::mat4 rest = glm::inverse(skeleton.GetJoints()[static_cast<size_t>(hand)].InverseBind);
	CHECK(Near(*scene->GetBoneSpace(playing, "LeftHand"), turn * playing.GetComponent<AnimatorComponent>().RuntimeModelMatrices[static_cast<size_t>(hand)]));

	// Half a second into Wave the hand is above 1.8 m in the model (MFC's checkpoint), and the torch with it.
	scene->OnUpdateRuntime(Timestep(0.5f));
	const AnimatorComponent& animator = playing.GetComponent<AnimatorComponent>();
	REQUIRE(animator.RuntimeModelMatrices.size() == skeleton.GetJointCount());
	const glm::mat4 expected = scene->GetWorldTransform(playing) * turn * animator.RuntimeModelMatrices[static_cast<size_t>(hand)] * local;
	CHECK(Near(scene->GetWorldTransform(held), expected));
	CHECK(scene->GetWorldPosition(held).y > 1.8f);
	CHECK(glm::length(glm::vec3(expected[3]) - glm::vec3((scene->GetWorldTransform(playing) * turn * rest * local)[3])) > 0.5f);

	// Scripts see the same place: the bone's own position (from the Animator's pose, worked out on its own)
	// matches the torch's when the torch sits right on the bone.
	held.GetTransform().Translation = glm::vec3(0.0f);
	std::string output;
	const bool ran = ScriptEngine::ExecuteSource(
		"w = bellows.find_entity('Walker')\n"
		"t = bellows.find_entity('Torch')\n"
		"b = w.get_component(bellows.Animator).bone_position('LeftHand')\n"
		"print('SAME' if (t.position - b).length() < 1e-3 else ('DIFF', t.position, b))\n", output);
	INFO(output);
	REQUIRE(ran);
	CHECK(output.find("SAME") != std::string::npos);

	// Placing it in the world puts it in the bone's space: the world place reads back the same.
	glm::mat4 target = glm::translate(glm::mat4(1.0f), glm::vec3(1.0f, 2.0f, 3.0f));
	scene->SetWorldTransform(held, target);
	CHECK(Near(scene->GetWorldTransform(held), target, 1e-3f));

	ScriptEngine::SetContextScene(nullptr);
	scene->OnRuntimeStop();
	AssetManager::SetAssetDirectory({});
}

TEST_CASE("Without a skinned parent, or with a bone the model doesn't have, an attached entity sits under its parent as usual")
{
	UseCharacterProject("BoneAttachmentNone");
	Scene scene;
	Entity walker = MakeCharacter(scene);
	Entity torch = scene.CreateEntity("Torch");
	scene.SetParent(torch, walker);
	torch.GetTransform().Translation = { 0.5f, 1.0f, 0.0f };
	auto& attachment = torch.AddComponent<BoneAttachmentComponent>();
	scene.OnUpdateEditor(Timestep(0.0f));
	REQUIRE(walker.GetComponent<MeshRendererComponent>().RuntimeMesh);
	const glm::mat4 plain = scene.GetWorldTransform(walker) * torch.GetTransform().GetTransform();

	// No bone named, a bone it doesn't have, then a parent with no skinned model.
	CHECK(Near(scene.GetWorldTransform(torch), plain));
	attachment.Bone = "Tail";
	CHECK_FALSE(scene.GetBoneSpace(walker, "Tail"));
	CHECK(Near(scene.GetWorldTransform(torch), plain));
	attachment.Bone = "RightHand";
	CHECK_FALSE(Near(scene.GetWorldTransform(torch), plain));
	walker.GetComponent<MeshRendererComponent>().MeshPath = "Builtin/Cube";
	walker.GetComponent<MeshRendererComponent>().RuntimeMesh = nullptr;
	CHECK(Near(scene.GetWorldTransform(torch), plain));

	// In the editor, without an Animator, the bone is in its rest pose; an entity with no parent ignores it.
	Entity loose = scene.CreateEntity("Loose");
	loose.AddComponent<BoneAttachmentComponent>().Bone = "RightHand";
	loose.GetTransform().Translation = { 1.0f, 2.0f, 3.0f };
	CHECK(scene.GetWorldPosition(loose) == glm::vec3(1.0f, 2.0f, 3.0f));
	AssetManager::SetAssetDirectory({});
}

TEST_CASE("Python puts an entity on a bone and hides pieces: BoneAttachment and MeshRenderer.hide_part")
{
	ScriptEngine::ResetErrorCount();
	UseCharacterProject("BoneAttachmentScript");
	Ref<Scene> scene = CreateRef<Scene>();
	Entity walker = MakeCharacter(*scene);
	Entity torch = scene->CreateEntity("Torch");
	scene->SetParent(torch, walker);
	scene->OnRuntimeStart();
	scene->OnUpdateRuntime(Timestep(0.0f));
	ScriptEngine::SetContextScene(scene.get());

	std::string output;
	REQUIRE(ScriptEngine::ExecuteSource(
		"t = bellows.find_entity('Torch')\n"
		"a = t.add_component(bellows.BoneAttachment)\n"
		"print(a.attached, len(a.bone_names), a.bone_names[0])\n"
		"a.bone = 'LeftHand'\n"
		"print(a.bone, a.attached)\n"
		"r = bellows.find_entity('Walker').get_component(bellows.MeshRenderer)\n"
		"print(r.part_names)\n"
		"r.hide_part('Sword')\n"
		"r.hide_part('Sword')\n"
		"print(r.is_part_visible('Sword'), r.is_part_visible('Crate'))\n", output));
	INFO(output);
	CHECK(output.find("False 15 Walker") != std::string::npos);	// Its 13 bones, and the Walker and Crate Arrive moves
	CHECK(output.find("LeftHand True") != std::string::npos);
	CHECK(output.find("['Body', 'Sword', 'Crate']") != std::string::npos);
	CHECK(output.find("False True") != std::string::npos);
	Entity playingWalker = scene->TryGetEntityByUUID(walker.GetUUID());
	CHECK(playingWalker.GetComponent<MeshRendererComponent>().HiddenParts == std::vector<std::string> { "Sword" });

	REQUIRE(ScriptEngine::ExecuteSource("r.show_part('Sword')\nprint(r.is_part_visible('Sword'))", output));
	CHECK(playingWalker.GetComponent<MeshRendererComponent>().HiddenParts.empty());

	// Names the model doesn't have are refused, naming the ones it has.
	CHECK_FALSE(ScriptEngine::ExecuteSource("a.bone = 'Tail'", output));
	CHECK(output.find("has no bone 'Tail'; its bones are: Walker, Crate, Hips") != std::string::npos);
	CHECK_FALSE(ScriptEngine::ExecuteSource("r.hide_part('Helmet')", output));
	CHECK(output.find("has no piece 'Helmet'; it has: Body, Sword, Crate") != std::string::npos);
	REQUIRE(ScriptEngine::ExecuteSource("a.bone = ''\nprint(a.attached)", output));

	ScriptEngine::SetContextScene(nullptr);
	scene->OnRuntimeStop();
	AssetManager::SetAssetDirectory({});
}

TEST_CASE("[gpu] A hidden piece isn't drawn, on its entity only")
{
	Application& application = BellowsTests::GetTestApplication();
	REQUIRE(application.IsValid());
	RenderDevice::ResetValidationErrorCount();
	UseCharacterProject("HiddenPartsRender");

	// The character looking at the camera: the Body at x 1 m, the Crate at x 2.5 m (the file's places).
	Ref<Scene> scene = CreateRef<Scene>("Hidden pieces");
	SceneRendererSettings& settings = scene->GetSettings().Rendering;
	settings.BloomEnabled = false;
	settings.FXAAEnabled = false;
	settings.Vignette = 0.0f;
	scene->CreateEntity("Sun").AddComponent<DirectionalLightComponent>().Intensity = 3.0f;
	Entity walker = scene->CreateEntity("Walker");
	auto& meshRenderer = walker.AddComponent<MeshRendererComponent>();
	meshRenderer.MeshPath = "Models/FoundryCharacter.glb";

	constexpr uint32_t width = 320, height = 180;
	SceneRenderer renderer;
	renderer.SetViewportSize(width, height);
	RenderCamera camera;
	camera.Position = glm::vec3(1.75f, 1.0f, 6.0f);
	camera.View = glm::lookAt(camera.Position, glm::vec3(1.75f, 0.8f, 0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
	camera.Projection = Math::PerspectiveProjection(glm::radians(45.0f), static_cast<float>(width) / height, 0.1f, 50.0f);
	auto pixelAt = [&](const glm::vec3& world)
	{
		const glm::vec4 clip = camera.Projection * camera.View * glm::vec4(world, 1.0f);
		const glm::vec2 ndc = glm::vec2(clip) / clip.w;
		return glm::ivec2(static_cast<int>((ndc.x * 0.5f + 0.5f) * width), static_cast<int>((0.5f - ndc.y * 0.5f) * height));
	};
	auto render = [&](const char* name)
	{
		for (int frame = 0; frame < 2; frame++)
		{
			scene->OnUpdateEditor(Timestep(0.0f));
			scene->OnRender(renderer, camera);
		}
		Image image = Renderer::ReadbackTexture(renderer.GetFinalImage());
		REQUIRE(image.SavePNG(BellowsTests::GetTestOutputDirectory() / (std::string("HiddenParts_") + name + ".png")));
		return image;
	};
	const AABB crateBounds = [&]
	{
		scene->OnUpdateEditor(Timestep(0.0f));
		const Mesh& mesh = *meshRenderer.RuntimeMesh;
		for (const Submesh& submesh : mesh.GetSubmeshes())
		{
			if (submesh.Name == "Crate")
				return submesh.BoundingBox.Transformed(submesh.Transform);
		}
		return AABB();
	}();
	REQUIRE(crateBounds.IsValid());
	const glm::ivec2 crate = pixelAt(crateBounds.GetCenter());
	const glm::ivec2 body = pixelAt(glm::vec3(1.0f, 1.0f, 0.0f));
	REQUIRE(crate.x > 0);
	REQUIRE(crate.x < static_cast<int>(width));

	const Image shown = render("Shown");
	meshRenderer.HiddenParts = { "Crate" };
	const Image hidden = render("CrateHidden");
	// The crate's pixel changes (the sky shows through); the body's stays the same.
	const glm::vec4 crateBefore = shown.GetAverageColor(crate.x - 2, crate.y - 2, 5, 5);
	const glm::vec4 crateAfter = hidden.GetAverageColor(crate.x - 2, crate.y - 2, 5, 5);
	const glm::vec4 bodyBefore = shown.GetAverageColor(body.x - 2, body.y - 2, 5, 5);
	const glm::vec4 bodyAfter = hidden.GetAverageColor(body.x - 2, body.y - 2, 5, 5);
	CAPTURE(crateBefore);
	CAPTURE(crateAfter);
	CHECK(glm::length(glm::vec3(crateBefore - crateAfter)) > 0.1f);
	CHECK(glm::length(glm::vec3(bodyBefore - bodyAfter)) < 0.01f);
	CHECK(RenderDevice::GetValidationErrorCount() == 0);
	AssetManager::SetAssetDirectory({});
}
