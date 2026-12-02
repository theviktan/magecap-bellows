#include <doctest/doctest.h>

#include "TestUtilities.h"

#include "Bellows/Animation/InverseKinematics.h"
#include "Bellows/Asset/MeshImporter.h"
#include "Bellows/Physics/PhysicsWorld.h"
#include "Bellows/Renderer/Mesh.h"
#include "Bellows/Scene/AnimatorSystem.h"
#include "Bellows/Scene/Components.h"
#include "Bellows/Scene/Entity.h"
#include "Bellows/Scene/Scene.h"
#include "Bellows/Scene/SceneSerializer.h"
#include "Bellows/Scripting/ScriptApiDefinition.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <cmath>
#include <limits>
#include <string>
#include <vector>

using namespace Bellows;

namespace {

	// The leg of Tools/GenerateTestModels.py: Hip (2 m up, a root) > Knee (1 m down) > Ankle (on the
	// floor). "Step" (1 s) swings the thigh 30 degrees forward and bends the knee 60 degrees at 0.5 s.
	Ref<Mesh> LoadLeg()
	{
		Ref<Mesh> mesh = MeshImporter::ImportGLTF(BellowsTests::GetSourceDirectory() / "BellowsTests" / "Data" / "SkinnedLeg.glb");
		REQUIRE(mesh);
		REQUIRE(mesh->GetSkin());
		REQUIRE(mesh->GetSkin()->Rig->GetJointCount() == 3);
		return mesh;
	}

	constexpr uint32_t c_Hip = 0, c_Knee = 1, c_Ankle = 2;

	// The joints' places in model space for a pose.
	std::vector<glm::vec3> Places(const Skeleton& skeleton, const std::vector<JointPose>& pose)
	{
		std::vector<glm::mat4> model;
		skeleton.ComputeModelMatrices(pose, model);
		std::vector<glm::vec3> places;
		for (const glm::mat4& matrix : model)
			places.push_back(glm::vec3(matrix[3]));
		return places;
	}

	bool Near(const glm::vec3& a, const glm::vec3& b, float tolerance = 1e-3f)
	{
		return glm::length(a - b) <= tolerance;
	}

	// An entity with the leg and an Animator that plays nothing, as the scene would load them.
	Entity MakeLeg(Scene& scene, const Ref<Mesh>& mesh)
	{
		Entity entity = scene.CreateEntity("Leg");
		MeshRendererComponent& meshRenderer = entity.AddComponent<MeshRendererComponent>();
		meshRenderer.MeshPath = "Models/SkinnedLeg.glb";
		meshRenderer.LoadedMeshPath = meshRenderer.MeshPath;
		meshRenderer.RuntimeMesh = mesh;
		// It stands still in the game (the preview plays its first clip, "Step").
		entity.AddComponent<AnimatorComponent>().PlayOnStart = false;
		return entity;
	}

	IKChain& AddChain(Entity leg, const std::string& name, IKType type, const std::string& bone)
	{
		IKChain chain;
		chain.Name = name;
		chain.Type = type;
		chain.Bone = bone;
		std::vector<IKChain>& chains = leg.GetComponent<AnimatorComponent>().IK;
		chains.push_back(chain);
		return chains.back();
	}

	// Where a bone is drawn this frame, in the world.
	glm::vec3 DrawnBone(Scene& scene, Entity leg, uint32_t joint)
	{
		const AnimatorComponent& animator = leg.GetComponent<AnimatorComponent>();
		REQUIRE(animator.RuntimeModelMatrices.size() == 3);
		return glm::vec3(scene.GetWorldTransform(leg) * animator.RuntimeModelMatrices[joint][3]);
	}

	Entity MakeGround(Scene& scene, const glm::vec3& top, float tiltDegrees = 0.0f)
	{
		Entity ground = scene.CreateEntity("Ground");
		ground.AddComponent<RigidBodyComponent>().Type = RigidBodyType::Static;
		ground.AddComponent<BoxColliderComponent>().HalfExtents = { 5.0f, 0.5f, 5.0f };
		TransformComponent& transform = ground.GetTransform();
		transform.SetRotation(glm::angleAxis(glm::radians(tiltDegrees), glm::vec3(1.0f, 0.0f, 0.0f)));
		// The box's top face at 'top': its center half a meter below, along the tilted up.
		const glm::vec3 up = glm::mat3(glm::rotate(glm::mat4(1.0f), glm::radians(tiltDegrees), glm::vec3(1.0f, 0.0f, 0.0f))) * glm::vec3(0.0f, 1.0f, 0.0f);
		transform.Translation = top - up * 0.5f;
		return ground;
	}

}

TEST_CASE("A two-bone IK chain reaches its target and keeps its bones' lengths")
{
	const Ref<Mesh> mesh = LoadLeg();
	const Skeleton& skeleton = *mesh->GetSkin()->Rig;
	std::vector<JointPose> pose = skeleton.GetRestPose();
	const std::vector<glm::vec3> rest = Places(skeleton, pose);
	REQUIRE(Near(rest[c_Hip], { 0.0f, 2.0f, 0.0f }));
	REQUIRE(Near(rest[c_Knee], { 0.0f, 1.0f, 0.0f }));
	REQUIRE(Near(rest[c_Ankle], { 0.0f, 0.0f, 0.0f }));

	SUBCASE("A straight leg bends its knee forward (+Z) to reach")
	{
		const glm::vec3 target(0.0f, 0.5f, 0.6f);
		REQUIRE(InverseKinematics::SolveTwoBone(skeleton, pose, c_Ankle, target, nullptr, 1.0f));
		const std::vector<glm::vec3> places = Places(skeleton, pose);
		CHECK(Near(places[c_Ankle], target));
		CHECK(Near(places[c_Hip], rest[c_Hip]));
		CHECK(glm::length(places[c_Knee] - places[c_Hip]) == doctest::Approx(1.0f));
		CHECK(glm::length(places[c_Ankle] - places[c_Knee]) == doctest::Approx(1.0f));
		CHECK(places[c_Knee].z > 0.5f);
		// The foot keeps the turn it had: here, none.
		std::vector<glm::mat4> model;
		skeleton.ComputeModelMatrices(pose, model);
		CHECK(Near(glm::vec3(model[c_Ankle][1]), { 0.0f, 1.0f, 0.0f }));
		CHECK(Near(glm::vec3(model[c_Ankle][2]), { 0.0f, 0.0f, 1.0f }));
	}

	SUBCASE("A pole picks the way the knee bends")
	{
		const glm::vec3 target(0.0f, 0.5f, 0.0f);
		const glm::vec3 behind(0.0f, 1.0f, -3.0f), aside(3.0f, 1.0f, 0.0f);
		std::vector<JointPose> second = pose;
		REQUIRE(InverseKinematics::SolveTwoBone(skeleton, pose, c_Ankle, target, &behind, 1.0f));
		REQUIRE(InverseKinematics::SolveTwoBone(skeleton, second, c_Ankle, target, &aside, 1.0f));
		const std::vector<glm::vec3> back = Places(skeleton, pose), side = Places(skeleton, second);
		CHECK(Near(back[c_Ankle], target));
		CHECK(Near(side[c_Ankle], target));
		CHECK(back[c_Knee].z < -0.5f);
		CHECK(std::abs(back[c_Knee].x) < 1e-3f);
		CHECK(side[c_Knee].x > 0.5f);
		CHECK(std::abs(side[c_Knee].z) < 1e-3f);
	}

	SUBCASE("Bend Forward brings a nearly straight, bowed knee forward; a clear bend keeps its way")
	{
		// A leg like Gorb's at heel strike: nearly straight, its knee a little out to the side and back.
		const glm::vec3 aside(3.0f, 1.0f, -0.4f);
		REQUIRE(InverseKinematics::SolveTwoBone(skeleton, pose, c_Ankle, { 0.0f, 0.03f, 0.0f }, &aside, 1.0f));
		const glm::vec3 bowed = Places(skeleton, pose)[c_Knee];
		REQUIRE(bowed.x > 0.05f);
		REQUIRE(bowed.x < 0.4f);
		REQUIRE(bowed.z < 0.0f);

		// A step comes up under the foot.
		const glm::vec3 target(0.0f, 0.6f, 0.0f);
		std::vector<JointPose> animated = pose, forward = pose, facingMinusZ = pose;
		REQUIRE(InverseKinematics::SolveTwoBone(skeleton, animated, c_Ankle, target, nullptr, 1.0f));
		REQUIRE(InverseKinematics::SolveTwoBone(skeleton, forward, c_Ankle, target, nullptr, 1.0f, IKBend::Forward));
		// A model whose front is -Z (made facing Bellows' forward, not turned at import).
		REQUIRE(InverseKinematics::SolveTwoBone(skeleton, facingMinusZ, c_Ankle, target, nullptr, 1.0f, IKBend::Forward, { 0.0f, 0.0f, -1.0f }));
		const std::vector<glm::vec3> asClip = Places(skeleton, animated), ahead = Places(skeleton, forward), other = Places(skeleton, facingMinusZ);
		CHECK(Near(asClip[c_Ankle], target));
		CHECK(Near(ahead[c_Ankle], target));
		CHECK(Near(other[c_Ankle], target));
		CHECK(asClip[c_Knee].z < 0.0f);						// As the clip bends it: out and back
		CHECK(ahead[c_Knee].z > 0.5f);						// Forward, keeping some of the outward bow
		CHECK(ahead[c_Knee].x > 0.0f);
		CHECK(other[c_Knee].z < -0.5f);						// That model's front
		CHECK(glm::length(ahead[c_Knee] - ahead[c_Hip]) == doctest::Approx(1.0f));

		std::vector<JointPose> backward = pose;
		REQUIRE(InverseKinematics::SolveTwoBone(skeleton, backward, c_Ankle, target, nullptr, 1.0f, IKBend::Backward));
		CHECK(Places(skeleton, backward)[c_Knee].z < -0.5f);

		// A knee the clip bends clearly to the side stays mostly that way: the push only leans it.
		std::vector<JointPose> bent = skeleton.GetRestPose();
		const glm::vec3 side(3.0f, 1.0f, 0.0f);
		REQUIRE(InverseKinematics::SolveTwoBone(skeleton, bent, c_Ankle, target, &side, 1.0f));
		REQUIRE(InverseKinematics::SolveTwoBone(skeleton, bent, c_Ankle, target, nullptr, 1.0f, IKBend::Forward));
		// The bend is 0.71 m out (sine of the knee angle for a 1.4 m reach); the 0.2 m push leans it 15.6 degrees.
		const glm::vec3 leaned = Places(skeleton, bent)[c_Knee];
		CHECK(leaned.x == doctest::Approx(0.688f).epsilon(0.01));
		CHECK(leaned.z == doctest::Approx(0.192f).epsilon(0.03));

		// A pole still decides.
		std::vector<JointPose> poled = pose;
		const glm::vec3 behind(0.0f, 1.0f, -3.0f);
		REQUIRE(InverseKinematics::SolveTwoBone(skeleton, poled, c_Ankle, target, &behind, 1.0f, IKBend::Forward));
		CHECK(Places(skeleton, poled)[c_Knee].z < -0.5f);
	}

	SUBCASE("Out of reach it straightens toward the target")
	{
		REQUIRE(InverseKinematics::SolveTwoBone(skeleton, pose, c_Ankle, { 3.0f, 2.0f, 0.0f }, nullptr, 1.0f));
		const std::vector<glm::vec3> places = Places(skeleton, pose);
		CHECK(Near(places[c_Ankle], { 2.0f, 2.0f, 0.0f }, 2e-3f));
		CHECK(places[c_Knee].y == doctest::Approx(2.0f).epsilon(0.02));
	}

	SUBCASE("A target too close folds it as far as its parts allow")
	{
		REQUIRE(InverseKinematics::SolveTwoBone(skeleton, pose, c_Ankle, { 0.0f, 2.0f, 0.0f }, nullptr, 1.0f));
		const std::vector<glm::vec3> places = Places(skeleton, pose);
		CHECK(glm::length(places[c_Ankle] - places[c_Hip]) < 0.01f);
		CHECK(glm::length(places[c_Knee] - places[c_Hip]) == doctest::Approx(1.0f));
	}

	SUBCASE("Weight blends between the clip's pose and the target reached")
	{
		const glm::vec3 target(0.0f, 0.5f, 0.6f);
		std::vector<JointPose> none = pose, half = pose;
		REQUIRE(InverseKinematics::SolveTwoBone(skeleton, none, c_Ankle, target, nullptr, 0.0f));
		REQUIRE(InverseKinematics::SolveTwoBone(skeleton, half, c_Ankle, target, nullptr, 0.5f));
		CHECK(Near(Places(skeleton, none)[c_Ankle], rest[c_Ankle]));
		const glm::vec3 between = Places(skeleton, half)[c_Ankle];
		CHECK(glm::length(between - rest[c_Ankle]) > 0.1f);
		CHECK(glm::length(between - target) > 0.1f);
	}

	SUBCASE("It needs a parent and a grandparent, and ignores a target that isn't a number")
	{
		CHECK_FALSE(InverseKinematics::SolveTwoBone(skeleton, pose, c_Knee, { 0.0f, 1.0f, 1.0f }, nullptr, 1.0f));
		CHECK_FALSE(InverseKinematics::SolveTwoBone(skeleton, pose, 7, { 0.0f, 1.0f, 1.0f }, nullptr, 1.0f));
		const float nan = std::numeric_limits<float>::quiet_NaN();
		CHECK(InverseKinematics::SolveTwoBone(skeleton, pose, c_Ankle, { nan, 0.0f, 0.0f }, nullptr, 1.0f));
		CHECK(Near(Places(skeleton, pose)[c_Ankle], rest[c_Ankle]));
	}
}

TEST_CASE("A look-at IK chain points a bone's axis at its target, within its angle")
{
	const Ref<Mesh> mesh = LoadLeg();
	const Skeleton& skeleton = *mesh->GetSkin()->Rig;
	std::vector<JointPose> pose = skeleton.GetRestPose();
	const glm::vec3 down(0.0f, -1.0f, 0.0f);	// The thigh runs along the hip's -Y
	const glm::vec3 target(0.0f, 1.0f, 1.0f);

	SUBCASE("All the way")
	{
		REQUIRE(InverseKinematics::SolveLookAt(skeleton, pose, c_Hip, down, target, glm::pi<float>(), 1.0f));
		const std::vector<glm::vec3> places = Places(skeleton, pose);
		CHECK(Near(glm::normalize(places[c_Knee] - places[c_Hip]), glm::normalize(target - places[c_Hip])));
	}

	SUBCASE("No farther than Max Angle from the clip's aim")
	{
		REQUIRE(InverseKinematics::SolveLookAt(skeleton, pose, c_Hip, down, target, glm::radians(20.0f), 1.0f));
		const std::vector<glm::vec3> places = Places(skeleton, pose);
		const glm::vec3 aim = glm::normalize(places[c_Knee] - places[c_Hip]);
		CHECK(glm::degrees(std::acos(glm::clamp(glm::dot(aim, down), -1.0f, 1.0f))) == doctest::Approx(20.0f).epsilon(0.01));
		CHECK(aim.z > 0.0f);
	}

	SUBCASE("A bone sitting on its target, or an unknown bone, changes nothing")
	{
		CHECK(InverseKinematics::SolveLookAt(skeleton, pose, c_Hip, down, { 0.0f, 2.0f, 0.0f }, glm::pi<float>(), 1.0f));
		CHECK(Near(Places(skeleton, pose)[c_Ankle], { 0.0f, 0.0f, 0.0f }));
		CHECK_FALSE(InverseKinematics::SolveLookAt(skeleton, pose, 9, down, target, glm::pi<float>(), 1.0f));
	}
}

TEST_CASE("An Animator's IK chains reach entities in the world, in the preview and the game")
{
	const Ref<Mesh> mesh = LoadLeg();
	Scene scene;
	Entity leg = MakeLeg(scene, mesh);
	// The leg stands 5 m along X, turned a quarter turn: its front (+Z) faces +X in the world.
	leg.GetTransform().Translation = { 5.0f, 0.0f, 0.0f };
	leg.GetTransform().SetRotation(glm::angleAxis(glm::radians(90.0f), glm::vec3(0.0f, 1.0f, 0.0f)));
	Entity target = scene.CreateEntity("Target");
	target.GetTransform().Translation = { 5.4f, 0.6f, 0.3f };
	AnimatorComponent& animator = leg.GetComponent<AnimatorComponent>();
	IKChain& reach = AddChain(leg, "Foot", IKType::TwoBone, "Ankle");
	reach.Target = target.GetUUID();

	SUBCASE("In the preview, over the clip it plays")
	{
		animator.RuntimePreview = true;
		scene.OnUpdateEditor(Timestep(0.1f));
		CHECK(Near(DrawnBone(scene, leg, c_Ankle), { 5.4f, 0.6f, 0.3f }));
		CHECK(Near(DrawnBone(scene, leg, c_Hip), { 5.0f, 2.0f, 0.0f }));
		// The knee bends toward the leg's front, +X in the world.
		CHECK(DrawnBone(scene, leg, c_Knee).x > 5.4f);
		// Scripts see the bone where it's drawn.
		const Scripting::AnimatorRef ref { Scripting::ScriptEntity(leg) };
		CHECK(Near(Scripting::Detail::BonePosition(ref, "Ankle"), { 5.4f, 0.6f, 0.3f }));

		// Off, or at no weight, the leg plays its clip as it is.
		reach.Active = false;
		scene.OnUpdateEditor(Timestep(0.1f));
		CHECK(glm::length(DrawnBone(scene, leg, c_Ankle) - glm::vec3(5.4f, 0.6f, 0.3f)) > 0.3f);
		reach.Active = true;
		reach.Weight = 0.0f;
		scene.OnUpdateEditor(Timestep(0.1f));
		CHECK(glm::length(DrawnBone(scene, leg, c_Ankle) - glm::vec3(5.4f, 0.6f, 0.3f)) > 0.3f);
	}

	SUBCASE("In the game, over a clip, following its target as it moves")
	{
		animator.Clip = "Step";
		animator.PlayOnStart = true;
		scene.OnRuntimeStart();
		scene.OnUpdateRuntime(Timestep(0.25f));
		Entity running = scene.FindEntityByName("Leg");
		Entity aim = scene.FindEntityByName("Target");
		CHECK(Near(DrawnBone(scene, running, c_Ankle), { 5.4f, 0.6f, 0.3f }));
		aim.GetTransform().Translation = { 5.0f, 0.4f, -0.5f };
		scene.OnUpdateRuntime(Timestep(0.25f));
		CHECK(Near(DrawnBone(scene, running, c_Ankle), { 5.0f, 0.4f, -0.5f }));

		// With the target gone, it reaches for its Target Position.
		running.GetComponent<AnimatorComponent>().IK[0].TargetPosition = { 5.0f, 1.0f, 0.8f };
		scene.DestroyEntity(aim);
		scene.OnUpdateRuntime(Timestep(0.1f));
		scene.OnUpdateRuntime(Timestep(0.1f));
		CHECK(Near(DrawnBone(scene, running, c_Ankle), { 5.0f, 1.0f, 0.8f }));
		scene.OnRuntimeStop();
	}

	SUBCASE("A pole entity picks the way the knee bends; a look-at follows after it")
	{
		Entity pole = scene.CreateEntity("Pole");
		pole.GetTransform().Translation = { 5.0f, 1.0f, 3.0f };	// To the leg's left, in the world's +Z
		reach.Pole = pole.GetUUID();
		target.GetTransform().Translation = { 5.0f, 0.5f, 0.0f };
		IKChain& look = AddChain(leg, "Shin", IKType::LookAt, "Knee");
		look.Forward = IKAxis::NegativeY;
		look.TargetPosition = { 5.0f, 1.0f, 0.0f };		// Straight up from where the knee will be
		look.Weight = 0.0f;
		animator.RuntimePreview = true;
		scene.OnUpdateEditor(Timestep(0.1f));
		CHECK(Near(DrawnBone(scene, leg, c_Ankle), { 5.0f, 0.5f, 0.0f }));
		CHECK(DrawnBone(scene, leg, c_Knee).z > 0.5f);

		// The look-at turns the shin to point its -Y at its target, from the pose the reach left.
		look.TargetPosition = DrawnBone(scene, leg, c_Knee) + glm::vec3(0.0f, -1.0f, 0.0f);
		look.Weight = 1.0f;
		scene.OnUpdateEditor(Timestep(0.1f));
		CHECK(Near(DrawnBone(scene, leg, c_Ankle), look.TargetPosition, 2e-3f));
	}
}

TEST_CASE("Foot placement stands a foot on the ground under it, lowering the hips when asked")
{
	const Ref<Mesh> mesh = LoadLeg();
	Scene scene;
	Entity leg = MakeLeg(scene, mesh);
	AnimatorComponent& animator = leg.GetComponent<AnimatorComponent>();
	IKChain& foot = AddChain(leg, "Foot", IKType::TwoBone, "Ankle");
	foot.Ground = true;
	REQUIRE(foot.AutoGroundRange);		// 0.5 m: a quarter of the 2 m leg

	const auto run = [&](Entity& running)
	{
		scene.OnRuntimeStart();
		scene.OnUpdateRuntime(Timestep(1.0f / 60.0f));
		scene.OnUpdateRuntime(Timestep(1.0f / 60.0f));
		running = scene.FindEntityByName("Leg");
	};

	SUBCASE("A step up")
	{
		MakeGround(scene, { 0.0f, 0.3f, 0.0f });
		Entity running;
		run(running);
		CHECK(Near(DrawnBone(scene, running, c_Ankle), { 0.0f, 0.3f, 0.0f }, 2e-3f));
		// The straight knee bends toward the entity's forward (-Z): the leg is imported as made, facing
		// -Z in its file, the way Bellows faces.
		CHECK(DrawnBone(scene, running, c_Knee).z < -0.1f);
		CHECK(running.GetComponent<AnimatorComponent>().IK[0].RuntimeGrounded);
		scene.OnRuntimeStop();
	}

	SUBCASE("A step up, for a model turned at import (Front Faces +Z)")
	{
		MeshImportSettings settings;
		settings.Front = ModelFront::PositiveZ;
		const Ref<Mesh> turned = MeshImporter::ImportGLTF(BellowsTests::GetSourceDirectory() / "BellowsTests" / "Data" / "SkinnedLeg.glb", settings);
		REQUIRE(turned);
		leg.GetComponent<MeshRendererComponent>().RuntimeMesh = turned;
		MakeGround(scene, { 0.0f, 0.3f, 0.0f });
		Entity running;
		run(running);
		CHECK(Near(DrawnBone(scene, running, c_Ankle), { 0.0f, 0.3f, 0.0f }, 2e-3f));
		// Its front is +Z in the file, which the turn makes the entity's forward: the knee goes there too.
		const AnimatorComponent& drawn = running.GetComponent<AnimatorComponent>();
		REQUIRE(drawn.RuntimeModelMatrices.size() == 3);
		const glm::vec3 knee = glm::vec3(scene.GetWorldTransform(running) * AnimatorSystem::SkinnedPartTransform(*turned) * drawn.RuntimeModelMatrices[c_Knee][3]);
		CHECK(knee.z < -0.1f);
		scene.OnRuntimeStop();
	}

	SUBCASE("No ground within range leaves the foot where the clip has it")
	{
		MakeGround(scene, { 0.0f, -2.0f, 0.0f });
		Entity running;
		run(running);
		CHECK(Near(DrawnBone(scene, running, c_Ankle), { 0.0f, 0.0f, 0.0f }));
		CHECK_FALSE(running.GetComponent<AnimatorComponent>().IK[0].RuntimeGrounded);
		scene.OnRuntimeStop();
	}

	SUBCASE("Auto Ground Range is a quarter of the leg, so a step too tall lifts the foot only that far")
	{
		// 0.7 m is more than a third of the leg: the foot goes up the 0.5 m the range allows, no further.
		MakeGround(scene, { 0.0f, 0.7f, 0.0f });
		Entity running;
		run(running);
		CHECK(DrawnBone(scene, running, c_Ankle).y == doctest::Approx(0.5f).epsilon(0.01));
		CHECK(running.GetComponent<AnimatorComponent>().IK[0].RuntimeGrounded);
		scene.OnRuntimeStop();

		// On a narrow step the ray starts inside, nearer its sides than its top: the foot still stays level.
		scene.FindEntityByName("Ground").GetComponent<BoxColliderComponent>().HalfExtents = { 0.05f, 0.5f, 5.0f };
		run(running);
		CHECK(DrawnBone(scene, running, c_Ankle).y == doctest::Approx(0.5f).epsilon(0.01));
		CHECK(Near(glm::normalize(glm::vec3(running.GetComponent<AnimatorComponent>().RuntimeModelMatrices[c_Ankle][1])), { 0.0f, 1.0f, 0.0f }, 2e-3f));
		scene.OnRuntimeStop();

		// Set by hand, the range reaches further.
		animator.IK[0].AutoGroundRange = false;
		animator.IK[0].GroundRange = 1.0f;
		run(running);
		CHECK(Near(DrawnBone(scene, running, c_Ankle), { 0.0f, 0.7f, 0.0f }, 3e-3f));
		scene.OnRuntimeStop();
	}

	SUBCASE("Auto Ground Range scales with the entity")
	{
		// At half size the leg is 1 m long and the range 0.25 m: a 0.2 m step is reached, a 0.4 m one only 0.25 m up.
		leg.GetTransform().Scale = glm::vec3(0.5f);
		Entity step = MakeGround(scene, { 0.0f, 0.2f, 0.0f });
		Entity running;
		run(running);
		CHECK(DrawnBone(scene, running, c_Ankle).y == doctest::Approx(0.2f).epsilon(0.01));
		scene.OnRuntimeStop();

		step.GetTransform().Translation.y += 0.2f;
		run(running);
		CHECK(DrawnBone(scene, running, c_Ankle).y == doctest::Approx(0.25f).epsilon(0.01));
		scene.OnRuntimeStop();
	}

	SUBCASE("A step down: the straight leg can't reach until the hips come down")
	{
		MakeGround(scene, { 0.0f, -0.3f, 0.0f });
		Entity running;
		run(running);
		CHECK(DrawnBone(scene, running, c_Ankle).y > -0.01f);
		scene.OnRuntimeStop();

		animator.IKLowerHips = true;
		run(running);
		CHECK(Near(DrawnBone(scene, running, c_Ankle), { 0.0f, -0.3f, 0.0f }, 3e-3f));
		CHECK(DrawnBone(scene, running, c_Hip).y == doctest::Approx(1.7f).epsilon(0.002));
		scene.OnRuntimeStop();
	}

	SUBCASE("The foot tilts to a slope")
	{
		MakeGround(scene, { 0.0f, 0.0f, 0.0f }, 20.0f);
		Entity running;
		run(running);
		const AnimatorComponent& posed = running.GetComponent<AnimatorComponent>();
		const glm::vec3 up = glm::normalize(glm::vec3(posed.RuntimeModelMatrices[c_Ankle][1]));
		const glm::vec3 normal = glm::mat3(glm::rotate(glm::mat4(1.0f), glm::radians(20.0f), glm::vec3(1.0f, 0.0f, 0.0f))) * glm::vec3(0.0f, 1.0f, 0.0f);
		CHECK(Near(up, normal, 2e-3f));
		scene.OnRuntimeStop();

		animator.IK[0].AlignToGround = false;
		run(running);
		CHECK(Near(glm::normalize(glm::vec3(running.GetComponent<AnimatorComponent>().RuntimeModelMatrices[c_Ankle][1])), { 0.0f, 1.0f, 0.0f }, 2e-3f));
		scene.OnRuntimeStop();
	}
}

TEST_CASE("IK chains save, copy with their entities and are reached from scripts")
{
	const Ref<Mesh> mesh = LoadLeg();
	Scene scene;
	Entity leg = MakeLeg(scene, mesh);
	Entity target = scene.CreateEntity("Target");
	scene.SetParent(target, leg, false);
	IKChain& chain = AddChain(leg, "Foot", IKType::TwoBone, "Ankle");
	chain.Target = target.GetUUID();
	chain.Pole = target.GetUUID();
	chain.TargetPosition = { 1.0f, 2.0f, 3.0f };
	chain.Weight = 0.75f;
	chain.Ground = true;
	chain.AutoGroundRange = false;
	chain.GroundRange = 1.25f;
	chain.AlignToGround = false;
	chain.Bend = IKBend::Forward;
	IKChain& look = AddChain(leg, "Look", IKType::LookAt, "Knee");
	look.Forward = IKAxis::NegativeY;
	look.MaxAngle = 45.0f;
	look.Active = false;
	leg.GetComponent<AnimatorComponent>().IKLowerHips = true;

	SUBCASE("Saving keeps every field, and a damaged file keeps what it can")
	{
		const Json json = SceneSerializer::SerializeToJson(scene);
		Scene loaded("Loaded");
		REQUIRE(SceneSerializer::DeserializeFromJson(loaded, json));
		Entity read = loaded.FindEntityByName("Leg");
		REQUIRE(read);
		const AnimatorComponent& animator = read.GetComponent<AnimatorComponent>();
		REQUIRE(animator.IK.size() == 2);
		CHECK(animator.IKLowerHips);
		const IKChain& foot = animator.IK[0];
		CHECK(foot.Name == "Foot");
		CHECK(foot.Type == IKType::TwoBone);
		CHECK(foot.Bone == "Ankle");
		CHECK(foot.Target == target.GetUUID());
		CHECK(foot.Pole == target.GetUUID());
		CHECK(foot.TargetPosition == glm::vec3(1.0f, 2.0f, 3.0f));
		CHECK(foot.Weight == 0.75f);
		CHECK(foot.Ground);
		CHECK_FALSE(foot.AutoGroundRange);
		CHECK(foot.GroundRange == 1.25f);
		CHECK_FALSE(foot.AlignToGround);
		CHECK(foot.Bend == IKBend::Forward);
		const IKChain& second = animator.IK[1];
		CHECK(second.Type == IKType::LookAt);
		CHECK(second.Forward == IKAxis::NegativeY);
		CHECK(second.MaxAngle == 45.0f);
		CHECK_FALSE(second.Active);

		Json damaged = json;
		for (Json& entity : damaged["Entities"])
		{
			if (!entity.contains("Animator"))
				continue;
			Json& chains = entity["Animator"]["IK"];
			chains[0]["Type"] = "Spline";
			chains[0]["Forward"] = "sideways";
			chains[0]["Weight"] = 9.0;
			chains[0]["GroundRange"] = -3.0;
			chains[0]["MaxAngle"] = 720.0;
			chains[0]["Bend"] = "Upward";
			chains[1]["Name"] = "Foot";		// A second chain of that name
			chains.push_back(7);
		}
		Scene broken("Broken");
		REQUIRE(SceneSerializer::DeserializeFromJson(broken, damaged));
		Entity brokenLeg = broken.FindEntityByName("Leg");
		REQUIRE(brokenLeg);
		const AnimatorComponent& kept = brokenLeg.GetComponent<AnimatorComponent>();
		REQUIRE(kept.IK.size() == 1);
		CHECK(kept.IK[0].Type == IKType::TwoBone);
		CHECK(kept.IK[0].Forward == IKAxis::PositiveZ);
		CHECK(kept.IK[0].Weight == 1.0f);
		CHECK(kept.IK[0].GroundRange == 0.0f);
		CHECK(kept.IK[0].MaxAngle == 180.0f);
		CHECK(kept.IK[0].Bend == IKBend::AsAnimated);
	}

	SUBCASE("A copy reaches for the copy of a target in its own tree")
	{
		Entity copy = scene.DuplicateEntity(leg);
		const IKChain& copied = copy.GetComponent<AnimatorComponent>().IK[0];
		const std::vector<UUID>& children = copy.GetComponent<RelationshipComponent>().Children;
		REQUIRE(children.size() == 1);
		CHECK(copied.Target == children[0]);
		CHECK(copied.Pole == children[0]);
		CHECK(copied.Target != target.GetUUID());
	}

	SUBCASE("Scripts")
	{
		const Scripting::AnimatorRef ref { Scripting::ScriptEntity(leg) };
		const IKChain& foot = leg.GetComponent<AnimatorComponent>().IK[0];
		CHECK(Scripting::Detail::AnimatorIKNames(ref) == std::vector<std::string> { "Foot", "Look" });
		CHECK(std::get<Scripting::ScriptEntity>(Scripting::Detail::AnimatorIKTarget(ref, "Foot").Data) == Scripting::ScriptEntity(target));
		Scripting::Detail::AnimatorSetIKTarget(ref, "Foot", glm::vec3(4.0f, 5.0f, 6.0f));
		CHECK(foot.Target == 0);
		CHECK(std::get<glm::vec3>(Scripting::Detail::AnimatorIKTarget(ref, "Foot").Data) == glm::vec3(4.0f, 5.0f, 6.0f));
		Scripting::Detail::AnimatorSetIKTarget(ref, "Foot", Scripting::ScriptEntity(target));
		CHECK(foot.Target == target.GetUUID());
		Scripting::Detail::AnimatorSetIKTarget(ref, "Foot", Scripting::ScriptValue());
		CHECK(foot.Target == 0);
		CHECK(foot.TargetPosition == glm::vec3(4.0f, 5.0f, 6.0f));
		CHECK_THROWS_AS(Scripting::Detail::AnimatorSetIKTarget(ref, "Foot", std::string("there")), Scripting::ScriptValueError);
		CHECK_THROWS_AS(Scripting::Detail::AnimatorSetIKTarget(ref, "Foot", glm::vec3(std::nanf(""), 0.0f, 0.0f)), Scripting::ScriptValueError);
		CHECK_THROWS_AS(Scripting::Detail::RequireIK(ref, "Hand"), Scripting::ScriptValueError);
		Scripting::Detail::AnimatorSetIKBend(ref, "Foot", "Backward");
		CHECK(foot.Bend == IKBend::Backward);
		CHECK_THROWS_AS(Scripting::Detail::AnimatorSetIKBend(ref, "Foot", "forward"), Scripting::ScriptValueError);
		CHECK(foot.Bend == IKBend::Backward);

		Scene other;
		Entity elsewhere = other.CreateEntity("Elsewhere");
		CHECK_THROWS_AS(Scripting::Detail::AnimatorSetIKTarget(ref, "Foot", Scripting::ScriptEntity(elsewhere)), Scripting::ScriptValueError);
	}
}
