#include <doctest/doctest.h>

#include "TestUtilities.h"

#include "Bellows/Animation/Ragdoll.h"
#include "Bellows/Asset/MeshImporter.h"
#include "Bellows/Physics/PhysicsWorld.h"
#include "Bellows/Renderer/Mesh.h"
#include "Bellows/Scene/Components.h"
#include "Bellows/Scene/Entity.h"
#include "Bellows/Scene/Scene.h"
#include "Bellows/Scene/SceneSerializer.h"
#include "Bellows/Scripting/ScriptApiDefinition.h"

#include <glm/gtc/matrix_transform.hpp>

#include <functional>
#include <string>
#include <vector>

using namespace Bellows;

namespace {

	// A standing humanoid, 1.8 m tall, its bones named by 'name' (a role, and 'L', 'R' or 0 for its side).
	Skeleton MakeHumanoid(const std::function<std::string(const char*, char)>& name)
	{
		std::vector<Joint> joints;
		const auto add = [&](const char* role, char side, int32_t parent, const glm::vec3& offset)
		{
			Joint joint;
			joint.Name = name(role, side);
			joint.Parent = parent;
			joint.Rest.Translation = offset;
			joints.push_back(joint);
			return static_cast<int32_t>(joints.size() - 1);
		};
		const int32_t hips = add("Hips", 0, -1, { 0.0f, 1.0f, 0.0f });
		const int32_t spine = add("Spine", 0, hips, { 0.0f, 0.1f, 0.0f });
		const int32_t chest = add("Chest", 0, spine, { 0.0f, 0.2f, 0.0f });
		const int32_t neck = add("Neck", 0, chest, { 0.0f, 0.25f, 0.0f });
		const int32_t head = add("Head", 0, neck, { 0.0f, 0.1f, 0.0f });
		add("HeadTop", 0, head, { 0.0f, 0.15f, 0.0f });
		for (char side : { 'L', 'R' })
		{
			const float x = side == 'L' ? 1.0f : -1.0f;
			const int32_t shoulder = add("Shoulder", side, chest, { 0.08f * x, 0.2f, 0.0f });
			const int32_t upperArm = add("UpperArm", side, shoulder, { 0.1f * x, 0.0f, 0.0f });
			const int32_t lowerArm = add("LowerArm", side, upperArm, { 0.0f, -0.28f, 0.0f });
			add("Hand", side, lowerArm, { 0.0f, -0.25f, 0.0f });
			const int32_t upperLeg = add("UpperLeg", side, hips, { 0.1f * x, -0.05f, 0.0f });
			const int32_t lowerLeg = add("LowerLeg", side, upperLeg, { 0.0f, -0.45f, 0.0f });
			add("Foot", side, lowerLeg, { 0.0f, -0.45f, 0.0f });
		}
		return Skeleton(joints);
	}

	std::string GodotName(const char* role, char side)
	{
		return std::string(side == 'L' ? "Left" : side == 'R' ? "Right" : "") + role;
	}

	std::string MixamoName(const char* role, char side)
	{
		const std::string r = role;
		const std::string mapped = r == "Chest" ? "Spine1" : r == "HeadTop" ? "HeadTop_End" : r == "UpperArm" ? "Arm" : r == "LowerArm" ? "ForeArm"
			: r == "UpperLeg" ? "UpLeg" : r == "LowerLeg" ? "Leg" : r;
		return "mixamorig:" + std::string(side == 'L' ? "Left" : side == 'R' ? "Right" : "") + mapped;
	}

	std::string UnrealName(const char* role, char side)
	{
		const std::string r = role;
		const std::string mapped = r == "Hips" ? "pelvis" : r == "Spine" ? "spine_01" : r == "Chest" ? "spine_02" : r == "Neck" ? "neck_01" : r == "Head" ? "head"
			: r == "HeadTop" ? "head_end" : r == "Shoulder" ? "clavicle" : r == "UpperArm" ? "upperarm" : r == "LowerArm" ? "lowerarm" : r == "Hand" ? "hand"
			: r == "UpperLeg" ? "thigh" : r == "LowerLeg" ? "calf" : "foot";
		return side ? mapped + (side == 'L' ? "_l" : "_r") : mapped;
	}

	const RagdollBone* FindPart(const std::vector<RagdollBone>& bones, const std::string& bone)
	{
		for (const RagdollBone& part : bones)
		{
			if (part.Bone == bone)
				return &part;
		}
		return nullptr;
	}

	Ref<Mesh> LoadLeg()
	{
		Ref<Mesh> mesh = MeshImporter::ImportGLTF(BellowsTests::GetSourceDirectory() / "BellowsTests" / "Data" / "SkinnedLeg.glb");
		REQUIRE(mesh);
		REQUIRE(mesh->GetSkin());
		return mesh;
	}

	constexpr uint32_t c_Hip = 0, c_Knee = 1, c_Ankle = 2;

	// The 3-joint test leg (hip 2 m up, knee 1 m, ankle at its feet) standing 'height' above a floor at 0.
	Entity MakeLeg(Scene& scene, const Ref<Mesh>& mesh, float height)
	{
		Entity entity = scene.CreateEntity("Leg");
		entity.GetTransform().Translation = { 0.0f, height, 0.0f };
		MeshRendererComponent& meshRenderer = entity.AddComponent<MeshRendererComponent>();
		meshRenderer.MeshPath = "Models/SkinnedLeg.glb";
		meshRenderer.LoadedMeshPath = meshRenderer.MeshPath;
		meshRenderer.RuntimeMesh = mesh;
		entity.AddComponent<AnimatorComponent>().PlayOnStart = false;
		RagdollComponent& ragdoll = entity.AddComponent<RagdollComponent>();
		ragdoll.Mass = 20.0f;
		RagdollBone thigh;
		thigh.Bone = "Hip";
		thigh.EndBone = "Knee";
		thigh.Radius = 0.12f;
		RagdollBone shin;
		shin.Bone = "Knee";
		shin.EndBone = "Ankle";
		shin.Radius = 0.1f;
		shin.Joint = RagdollJoint::HingeBack;
		ragdoll.Bones = { thigh, shin };

		Entity floor = scene.CreateEntity("Floor");
		floor.GetTransform().Translation = { 0.0f, -0.5f, 0.0f };
		floor.AddComponent<RigidBodyComponent>().Type = RigidBodyType::Static;
		floor.AddComponent<BoxColliderComponent>().HalfExtents = { 20.0f, 0.5f, 20.0f };
		return entity;
	}

	// Where a bone is drawn: the rest pose when nothing animates the leg.
	glm::vec3 Drawn(Scene& scene, Entity entity, uint32_t joint)
	{
		const AnimatorComponent& animator = entity.GetComponent<AnimatorComponent>();
		std::vector<glm::mat4> model = animator.RuntimeModelMatrices;
		if (model.empty())
		{
			const Skeleton& skeleton = *entity.GetComponent<MeshRendererComponent>().RuntimeMesh->GetSkin()->Rig;
			skeleton.ComputeModelMatrices(skeleton.GetRestPose(), model);
		}
		REQUIRE(model.size() == 3);
		return glm::vec3(scene.GetWorldTransform(entity) * model[joint][3]);
	}

	void Simulate(Scene& scene, float seconds)
	{
		const float timestep = scene.GetSettings().FixedTimestep;
		for (float t = 0.0f; t < seconds; t += timestep)
			scene.OnUpdateRuntime(Timestep(timestep));
	}

}

TEST_CASE("Create from Skeleton finds a humanoid's parts by Godot's, Mixamo's and Unreal's bone names")
{
	for (const auto& [names, prefix] : { std::pair { std::function<std::string(const char*, char)>(GodotName), "Godot" },
		std::pair { std::function<std::string(const char*, char)>(MixamoName), "Mixamo" }, std::pair { std::function<std::string(const char*, char)>(UnrealName), "Unreal" } })
	{
		CAPTURE(prefix);
		const Skeleton skeleton = MakeHumanoid(names);
		bool humanoid = false;
		const std::vector<RagdollBone> bones = Ragdoll::CreateFromSkeleton(skeleton, nullptr, &humanoid);
		CHECK(humanoid);
		REQUIRE(bones.size() == 11);
		const RagdollBone* pelvis = FindPart(bones, names("Hips", 0));
		REQUIRE(pelvis);
		CHECK(pelvis->EndBone == names("Spine", 0));
		const RagdollBone* body = FindPart(bones, names("Spine", 0));
		REQUIRE(body);
		CHECK(body->EndBone == names("Neck", 0));
		const RagdollBone* head = FindPart(bones, names("Head", 0));
		REQUIRE(head);
		CHECK(head->EndBone == names("HeadTop", 0));
		for (char side : { 'L', 'R' })
		{
			const RagdollBone* thigh = FindPart(bones, names("UpperLeg", side));
			const RagdollBone* shin = FindPart(bones, names("LowerLeg", side));
			const RagdollBone* upperArm = FindPart(bones, names("UpperArm", side));
			const RagdollBone* forearm = FindPart(bones, names("LowerArm", side));
			REQUIRE(thigh);
			REQUIRE(shin);
			REQUIRE(upperArm);
			REQUIRE(forearm);
			CHECK(thigh->EndBone == names("LowerLeg", side));
			CHECK(shin->EndBone == names("Foot", side));
			CHECK(shin->Joint == RagdollJoint::HingeBack);
			CHECK(forearm->EndBone == names("Hand", side));
			CHECK(forearm->Joint == RagdollJoint::HingeFront);
			CHECK(upperArm->Joint == RagdollJoint::Ball);
		}
		// The body weighs most, a forearm least; every radius is a fair share of its bone.
		CHECK(body->MassShare > pelvis->MassShare);
		for (const RagdollBone& bone : bones)
		{
			CHECK(bone.Radius > 0.01f);
			CHECK(bone.Radius < 0.2f);
		}
		// Each part hangs from the one above it: the forearm from the upper arm, the upper arm from the body
		// (through the shoulder, which has no part).
		const std::vector<int> parents = Ragdoll::FindParentParts(skeleton, Ragdoll::FindJoints(skeleton, bones));
		const auto index = [&](const RagdollBone* bone) { return static_cast<int>(bone - bones.data()); };
		CHECK(parents[static_cast<size_t>(index(pelvis))] == -1);
		CHECK(parents[static_cast<size_t>(index(FindPart(bones, names("LowerArm", 'L'))))] == index(FindPart(bones, names("UpperArm", 'L'))));
		CHECK(parents[static_cast<size_t>(index(FindPart(bones, names("UpperArm", 'R'))))] == index(body));
		CHECK(parents[static_cast<size_t>(index(head))] == index(body));
	}
}

TEST_CASE("Create from Skeleton gives other skeletons their longest bones, sized to the skin")
{
	const Ref<Mesh> leg = LoadLeg();
	bool humanoid = true;
	const std::vector<RagdollBone> bones = Ragdoll::CreateFromSkeleton(*leg->GetSkin()->Rig, leg.get(), &humanoid);
	CHECK_FALSE(humanoid);
	REQUIRE(bones.size() == 2);
	CHECK(bones[0].Bone == "Hip");
	CHECK(bones[0].EndBone == "Knee");
	CHECK(bones[1].Bone == "Knee");
	CHECK(bones[1].EndBone == "Ankle");
	// The leg is a square tube 0.15 m wide (GenerateTestModels.py), its corners 0.106 m from the bone:
	// the parts fit it.
	for (const RagdollBone& bone : bones)
		CHECK(bone.Radius == doctest::Approx(0.075f * std::sqrt(2.0f)).epsilon(0.05));

	// A bone with no child gets a part as long as the skin it moves: the column's Top reaches 1 m up from it,
	// a capsule along its Y axis.
	const Ref<Mesh> column = MeshImporter::ImportGLTF(BellowsTests::GetSourceDirectory() / "BellowsTests" / "Data" / "SkinnedColumn.glb");
	REQUIRE(column);
	REQUIRE(column->GetSkin());
	const Skeleton& columnSkeleton = *column->GetSkin()->Rig;
	const std::vector<RagdollBone> parts = Ragdoll::CreateFromSkeleton(columnSkeleton, column.get(), &humanoid);
	REQUIRE(parts.size() == 2);
	CHECK(parts[0].Bone == "Base");
	CHECK(parts[0].EndBone == "Top");
	CHECK(parts[0].Length == 0.0f);
	CHECK(parts[1].Bone == "Top");
	CHECK(parts[1].EndBone.empty());
	CHECK(parts[1].Length == doctest::Approx(1.0f));
	std::vector<glm::mat4> rest;
	columnSkeleton.ComputeModelMatrices(columnSkeleton.GetRestPose(), rest);
	const RagdollShape top = Ragdoll::ComputeShape(columnSkeleton, rest, glm::mat4(1.0f), parts[1]);
	CHECK(glm::distance(top.Start, glm::vec3(0.0f, 1.0f, 0.0f)) < 1e-4f);
	CHECK(glm::distance(top.End, glm::vec3(0.0f, 2.0f, 0.0f)) < 1e-4f);
	CHECK(top.HalfHeight > 0.0f);
	// Twice as big, twice as long.
	const RagdollShape scaled = Ragdoll::ComputeShape(columnSkeleton, rest, glm::scale(glm::mat4(1.0f), glm::vec3(2.0f)), parts[1]);
	CHECK(glm::distance(scaled.End, glm::vec3(0.0f, 4.0f, 0.0f)) < 1e-4f);
}

TEST_CASE("A ragdoll part is as thick as its skin alongside the bone, not a hand past its end")
{
	// A forearm 1 m long and 0.1 m thick, from "Arm" to "Hand", and a flat hand 1 m wide just past the wrist.
	// The hand is too short along its bone for a part of its own, so it moves with the forearm.
	std::vector<Joint> joints(2);
	joints[0].Name = "Arm";
	joints[1].Name = "Hand";
	joints[1].Parent = 0;
	joints[1].Rest.Translation = { 0.0f, 1.0f, 0.0f };
	joints[1].InverseBind = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, -1.0f, 0.0f));
	std::vector<Vertex> vertices;
	MeshSkin skin;
	skin.Rig = CreateRef<Skeleton>(joints);
	const auto ring = [&](float y, float radius, uint8_t joint)
	{
		for (int corner = 0; corner < 4; corner++)
		{
			const float angle = glm::half_pi<float>() * static_cast<float>(corner);
			Vertex vertex;
			vertex.Position = { radius * std::cos(angle), y, radius * std::sin(angle) };
			vertices.push_back(vertex);
			SkinVertex weights;
			weights.Joints = { joint, 0, 0, 0 };
			skin.Vertices.push_back(weights);
		}
	};
	for (float y : { 0.0f, 0.5f, 1.0f })
		ring(y, 0.1f, 0);
	for (float y : { 1.01f, 1.03f, 1.05f })
		ring(y, 0.5f, 1);
	Submesh submesh;
	submesh.VertexCount = static_cast<uint32_t>(vertices.size());
	submesh.Skinned = true;
	std::vector<uint32_t> indices(vertices.size());
	for (uint32_t i = 0; i < indices.size(); i++)
		indices[i] = i;
	const Ref<Mesh> arm = CreateRef<Mesh>("Arm", vertices, indices, std::vector<Submesh> { submesh }, std::vector<Ref<Material>> {});
	arm->SetSkin(std::move(skin));

	const std::vector<RagdollBone> bones = Ragdoll::CreateFromSkeleton(*arm->GetSkin()->Rig, arm.get(), nullptr);
	REQUIRE(bones.size() == 1);
	CHECK(bones[0].Bone == "Arm");
	CHECK(bones[0].EndBone == "Hand");
	CHECK(bones[0].Radius == doctest::Approx(0.1f));
}

TEST_CASE("A ragdoll falls with physics, keeps its bones' lengths and bends its knee within the hinge's limits")
{
	const Ref<Mesh> mesh = LoadLeg();
	Ref<Scene> scene = CreateRef<Scene>();
	Entity leg = MakeLeg(*scene, mesh, 1.0f);
	scene->OnRuntimeStart();
	Simulate(*scene, 0.1f);
	PhysicsWorld* physics = scene->GetPhysicsWorld();
	CHECK_FALSE(physics->HasRagdoll(leg));
	// Animated, the leg stands straight 1 m up.
	CHECK(Drawn(*scene, leg, c_Ankle).y == doctest::Approx(1.0f).epsilon(0.001));

	// A straight leg dropped on its foot would stand balanced, as a pencil can: a nudge tips it over.
	leg.GetComponent<RagdollComponent>().Active = true;
	scene->OnUpdateRuntime(Timestep(scene->GetSettings().FixedTimestep));
	physics->AddRagdollImpulse(leg, 0, { 0.0f, 0.0f, 10.0f });
	Simulate(*scene, 4.0f);
	REQUIRE(physics->HasRagdoll(leg));
	CHECK(leg.GetComponent<RagdollComponent>().RuntimeRagdoll);
	const glm::vec3 hip = Drawn(*scene, leg, c_Hip), knee = Drawn(*scene, leg, c_Knee), ankle = Drawn(*scene, leg, c_Ankle);
	// Down on the floor: no joint higher than a part is thick.
	CHECK(hip.y < 0.4f);
	CHECK(knee.y < 0.4f);
	CHECK(ankle.y < 0.4f);
	CHECK(hip.y > 0.0f);
	// The bones keep their 1 m lengths.
	CHECK(glm::distance(hip, knee) == doctest::Approx(1.0f).epsilon(0.02));
	CHECK(glm::distance(knee, ankle) == doctest::Approx(1.0f).epsilon(0.02));
	// The knee is bent no further than the hinge's 140 degrees (5 to spare for the solver).
	const float bend = glm::degrees(std::acos(std::clamp(glm::dot(glm::normalize(knee - hip), glm::normalize(ankle - knee)), -1.0f, 1.0f)));
	CHECK(bend < 145.0f);
	// The entity itself stays where it was.
	CHECK(scene->GetWorldTransform(leg)[3].y == doctest::Approx(1.0f));
	// Scripts see the fallen pose, though they run while the animator's own matrices hold the animation's
	// (each frame's animation update comes before the ragdolls').
	leg.GetComponent<AnimatorComponent>().RuntimeModelMatrices.clear();
	const glm::vec3 seen = Scripting::Detail::BonePosition(Scripting::AnimatorRef { Scripting::ScriptEntity(leg) }, "Ankle");
	CHECK(glm::distance(seen, ankle) < 1e-4f);
	scene->OnRuntimeStop();
}

TEST_CASE("A ragdoll starts moving as the model was, takes pushes, and blends back to its animation")
{
	const Ref<Mesh> mesh = LoadLeg();
	Ref<Scene> scene = CreateRef<Scene>();
	scene->GetSettings().Gravity = glm::vec3(0.0f);
	Entity leg = MakeLeg(*scene, mesh, 1.0f);
	RagdollComponent& ragdoll = leg.GetComponent<RagdollComponent>();
	ragdoll.LinearDamping = 0.0f;
	ragdoll.BlendTime = 0.5f;
	scene->OnRuntimeStart();
	const float timestep = scene->GetSettings().FixedTimestep;

	SUBCASE("Moving at 3 m/s when it's turned on, it carries on at 3 m/s")
	{
		for (int frame = 0; frame < 10; frame++)
		{
			leg.GetTransform().Translation.x += 3.0f * timestep;
			scene->OnUpdateRuntime(Timestep(timestep));
		}
		// Still moving on the frame it's turned on.
		ragdoll.Active = true;
		leg.GetTransform().Translation.x += 3.0f * timestep;
		scene->OnUpdateRuntime(Timestep(timestep));
		const float start = Drawn(*scene, leg, c_Hip).x;
		Simulate(*scene, 0.5f);
		CHECK((Drawn(*scene, leg, c_Hip).x - start) / 0.5f == doctest::Approx(3.0f).epsilon(0.05));
	}

	SUBCASE("A push given as it's turned on waits for its bodies; a push on one part turns it")
	{
		ragdoll.Active = true;
		Scripting::Detail::RagdollAddImpulse(Scripting::RagdollRef { Scripting::ScriptEntity(leg) }, { 0.0f, 0.0f, 40.0f }, "");
		CHECK(ragdoll.RuntimeImpulses.size() == 1);
		const float start = Drawn(*scene, leg, c_Ankle).z;
		Simulate(*scene, 0.5f);
		CHECK(ragdoll.RuntimeImpulses.empty());
		// 40 N s on 20 kg: 2 m/s, the whole leg together.
		CHECK((Drawn(*scene, leg, c_Ankle).z - start) / 0.5f == doctest::Approx(2.0f).epsilon(0.05));
		CHECK((Drawn(*scene, leg, c_Hip).z - start) / 0.5f == doctest::Approx(2.0f).epsilon(0.05));

		CHECK_THROWS_AS(Scripting::Detail::RagdollAddImpulse(Scripting::RagdollRef { Scripting::ScriptEntity(leg) }, { 1.0f, 0.0f, 0.0f }, "Toe"), Scripting::ScriptValueError);
		ragdoll.Active = false;
		CHECK_THROWS_AS(Scripting::Detail::RagdollAddImpulse(Scripting::RagdollRef { Scripting::ScriptEntity(leg) }, { 1.0f, 0.0f, 0.0f }, ""), Scripting::ScriptValueError);
	}

	SUBCASE("Turned off, it blends back to the animation over Blend Time")
	{
		ragdoll.Active = true;
		scene->OnUpdateRuntime(Timestep(timestep));
		scene->GetPhysicsWorld()->AddRagdollImpulse(leg, -1, { 30.0f, 0.0f, 0.0f });
		Simulate(*scene, 0.5f);
		const glm::vec3 moved = Drawn(*scene, leg, c_Ankle);
		CHECK(moved.x > 0.5f);

		ragdoll.Active = false;
		scene->OnUpdateRuntime(Timestep(timestep));
		CHECK_FALSE(scene->GetPhysicsWorld()->HasRagdoll(leg));
		// Right after, it's still where the ragdoll left it; half way, half way back; then animated.
		CHECK(glm::distance(Drawn(*scene, leg, c_Ankle), moved) < 0.1f);
		Simulate(*scene, 0.25f);
		const float halfway = Drawn(*scene, leg, c_Ankle).x;
		CHECK(halfway < moved.x * 0.7f);
		CHECK(halfway > moved.x * 0.3f);
		Simulate(*scene, 0.35f);
		CHECK(glm::distance(Drawn(*scene, leg, c_Ankle), glm::vec3(0.0f, 1.0f, 0.0f)) < 1e-3f);
		CHECK(ragdoll.RuntimeBlendFrom.empty());
	}

	SUBCASE("Turning the entity off takes its ragdoll out of physics")
	{
		ragdoll.Active = true;
		scene->OnUpdateRuntime(Timestep(timestep));
		REQUIRE(scene->GetPhysicsWorld()->HasRagdoll(leg));
		scene->SetActive(leg, false);
		scene->OnUpdateRuntime(Timestep(timestep));
		CHECK_FALSE(scene->GetPhysicsWorld()->HasRagdoll(leg));
		scene->SetActive(leg, true);
		scene->OnUpdateRuntime(Timestep(timestep));
		CHECK(scene->GetPhysicsWorld()->HasRagdoll(leg));
		// A copy made while it's a ragdoll becomes one of its own.
		Entity copy = scene->DuplicateEntity(leg);
		scene->OnUpdateRuntime(Timestep(timestep));
		CHECK(scene->GetPhysicsWorld()->HasRagdoll(copy));
		CHECK(copy.GetComponent<RagdollComponent>().RuntimeRagdoll);
		CHECK(scene->GetPhysicsWorld()->GetRagdollOwners().size() == 2);
		scene->DestroyEntity(copy);
		scene->DestroyEntity(leg);
		scene->OnUpdateRuntime(Timestep(timestep));
		CHECK(scene->GetPhysicsWorld()->GetRagdollOwners().empty());
	}
	scene->OnRuntimeStop();
}

TEST_CASE("A ragdoll's parts send no collision events, and raycasts find its entity")
{
	const Ref<Mesh> mesh = LoadLeg();
	Ref<Scene> scene = CreateRef<Scene>();
	Entity leg = MakeLeg(*scene, mesh, 0.5f);
	leg.GetComponent<RagdollComponent>().Active = true;
	scene->OnRuntimeStart();
	bool heard = false;
	const float timestep = scene->GetSettings().FixedTimestep;
	for (float t = 0.0f; t < 1.5f; t += timestep)
	{
		scene->OnUpdateRuntime(Timestep(timestep));
		heard = heard || !scene->GetPhysicsWorld()->GetContactEvents().empty();
	}
	CHECK_FALSE(heard);
	RaycastHit hit;
	const glm::vec3 knee = Drawn(*scene, leg, c_Knee);
	REQUIRE(scene->GetPhysicsWorld()->Raycast(knee + glm::vec3(0.0f, 3.0f, 0.0f), { 0.0f, -1.0f, 0.0f }, 5.0f, hit));
	CHECK(hit.Entity == leg.GetUUID());
	scene->OnRuntimeStop();
}

TEST_CASE("Ragdolls save, and a damaged file keeps what it can")
{
	Scene scene;
	Entity entity = scene.CreateEntity("Doll");
	RagdollComponent& ragdoll = entity.AddComponent<RagdollComponent>();
	ragdoll.Active = true;
	ragdoll.Mass = 55.0f;
	ragdoll.BlendTime = 0.75f;
	ragdoll.Friction = 0.9f;
	ragdoll.LinearDamping = 0.2f;
	ragdoll.AngularDamping = 0.6f;
	ragdoll.BodiesCollide = true;
	RagdollBone bone;
	bone.Bone = "Knee";
	bone.EndBone = "Ankle";
	bone.Length = 0.4f;
	bone.Radius = 0.07f;
	bone.MassShare = 4.0f;
	bone.Joint = RagdollJoint::HingeFront;
	bone.SwingLimit = 33.0f;
	bone.TwistLimit = 11.0f;
	bone.MinAngle = -10.0f;
	bone.MaxAngle = 120.0f;
	ragdoll.Bones = { bone };

	const Json json = SceneSerializer::SerializeToJson(scene);
	Scene loaded("Loaded");
	REQUIRE(SceneSerializer::DeserializeFromJson(loaded, json));
	Entity read = loaded.FindEntityByName("Doll");
	const RagdollComponent& copy = read.GetComponent<RagdollComponent>();
	CHECK(copy.Active);
	CHECK(copy.Mass == 55.0f);
	CHECK(copy.BlendTime == 0.75f);
	CHECK(copy.Friction == 0.9f);
	CHECK(copy.LinearDamping == 0.2f);
	CHECK(copy.AngularDamping == 0.6f);
	CHECK(copy.BodiesCollide);
	REQUIRE(copy.Bones.size() == 1);
	CHECK(copy.Bones[0].Bone == "Knee");
	CHECK(copy.Bones[0].EndBone == "Ankle");
	CHECK(copy.Bones[0].Length == 0.4f);
	CHECK(copy.Bones[0].Radius == 0.07f);
	CHECK(copy.Bones[0].MassShare == 4.0f);
	CHECK(copy.Bones[0].Joint == RagdollJoint::HingeFront);
	CHECK(copy.Bones[0].SwingLimit == 33.0f);
	CHECK(copy.Bones[0].TwistLimit == 11.0f);
	CHECK(copy.Bones[0].MinAngle == -10.0f);
	CHECK(copy.Bones[0].MaxAngle == 120.0f);

	Json damaged = json;
	for (Json& each : damaged["Entities"])
	{
		if (!each.contains("Ragdoll"))
			continue;
		each["Ragdoll"]["Mass"] = -4.0;
		each["Ragdoll"]["Bones"][0]["Joint"] = "Elbowish";
		each["Ragdoll"]["Bones"][0]["MaxAngle"] = 900.0;
		each["Ragdoll"]["Bones"].push_back(7);
		for (int extra = 0; extra < 40; extra++)
			each["Ragdoll"]["Bones"].push_back({ { "Bone", "Spare" } });
	}
	Scene kept("Kept");
	REQUIRE(SceneSerializer::DeserializeFromJson(kept, damaged));
	Entity keptEntity = kept.FindEntityByName("Doll");
	const RagdollComponent& safe = keptEntity.GetComponent<RagdollComponent>();
	CHECK(safe.Mass == 0.1f);
	CHECK(safe.Bones.size() == RagdollBone::MaxBones);
	CHECK(safe.Bones[0].Joint == RagdollJoint::Ball);
	CHECK(safe.Bones[0].MaxAngle == 180.0f);
}
