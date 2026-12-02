#pragma once

#include "Bellows/Animation/Skeleton.h"
#include "Bellows/Core/UUID.h"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Bellows {

	// What an IK chain does.
	enum class IKType : uint8_t
	{
		TwoBone = 0,	// A limb reaches: the end bone (a hand, a foot) goes to the target, its parent (the elbow, the knee) bends
		LookAt			// One bone (a head, an eye, a turret) turns to point at the target
	};

	const char* IKTypeToString(IKType type);
	std::optional<IKType> IKTypeFromString(std::string_view text);

	// A bone's own axis: the one a look-at points at its target.
	enum class IKAxis : uint8_t
	{
		PositiveX = 0, NegativeX, PositiveY, NegativeY, PositiveZ, NegativeZ
	};

	// Which way a two-bone chain's middle joint (a knee, an elbow) bends when the clip barely bends it.
	enum class IKBend : uint8_t
	{
		AsAnimated = 0,	// The way the clip bends it (a straight limb: the model's front)
		Forward,		// Toward the model's front, like a knee; a clear bend in the clip still shows
		Backward		// Away from the model's front, like an elbow
	};

	const char* IKBendToString(IKBend bend);
	std::optional<IKBend> IKBendFromString(std::string_view text);

	const char* IKAxisToString(IKAxis axis);
	std::optional<IKAxis> IKAxisFromString(std::string_view text);
	glm::vec3 IKAxisVector(IKAxis axis);

	// Inverse kinematics on an Animator's pose, after its clips and layers: a hand that reaches a door
	// handle, a head that follows the player, feet that stand on uneven ground. Chains apply in order,
	// each on the pose the ones before it left.
	struct IKChain
	{
		static constexpr size_t MaxChains = 16;			// An Animator's
		static constexpr size_t MaxNameLength = 64;
		static constexpr float MaxGroundRange = 5.0f;	// Meters
		// Auto Ground Range: this share of the leg's length (its two bones). A foot lifted or lowered
		// further than that bends the leg past what most rigs' skin weights were made for.
		static constexpr float AutoGroundRangeShare = 0.25f;

		std::string Name = "IK";
		IKType Type = IKType::TwoBone;
		bool Active = true;
		std::string Bone;				// TwoBone: the end bone (its parent bends, its grandparent swings). LookAt: the bone that turns
		UUID Target = 0;				// The entity it reaches or looks at; 0 or gone: TargetPosition
		glm::vec3 TargetPosition { 0.0f };	// In the world, when there's no Target (scripts set it)
		float Weight = 1.0f;			// 0 to 1: how much of the solved pose shows

		// TwoBone
		UUID Pole = 0;					// The entity the middle joint (elbow, knee) bends toward; 0: as Bend says
		IKBend Bend = IKBend::AsAnimated;	// Without a pole: the way it bends in the clip, or pushed forward (knees) or backward (elbows)
		bool Ground = false;			// Foot placement: the target is the ground under the end bone, found by a raycast (in the game)
		bool AutoGroundRange = true;	// Ground Range is AutoGroundRangeShare of the leg's length, so it suits a character of any size
		float GroundRange = 0.5f;		// Meters, when not Auto: how far above and below the animated foot the ground is looked for
		bool AlignToGround = true;		// The end bone tilts to the ground's slope

		// LookAt
		IKAxis Forward = IKAxis::PositiveZ;	// The bone's own axis that points at the target
		float MaxAngle = 90.0f;			// Degrees it may turn away from the clip's aim (0 to 180)

		// Runtime
		bool RuntimeGrounded = false;	// Foot placement found ground this frame
	};

	// The solvers. They work on a pose in the skeleton's own (model) space and change the joints' local
	// rotations only, so bone lengths stay as the clip has them.
	namespace InverseKinematics {

		// Turns a joint by 'turn', a rotation in model space about the joint, keeping its children attached.
		// 'model' is the pose's model matrices (Skeleton::ComputeModelMatrices).
		void RotateJoint(const Skeleton& skeleton, std::vector<JointPose>& pose, const std::vector<glm::mat4>& model, uint32_t joint, const glm::quat& turn);

		// The length of the limb that ends at 'end' (its parent's bone plus its grandparent's) in the
		// pose, in model space; 0 when it has no grandparent.
		float LimbLength(const Skeleton& skeleton, const std::vector<JointPose>& pose, uint32_t end);

		// Reaches 'end' (a joint with a parent and a grandparent) toward 'target', its parent bending toward
		// 'pole', or else as 'bend' says: as it bends now, or with a push toward 'front' (Forward) or away
		// from it (Backward) a fifth of the upper part's length strong, so a clear bend in the pose still
		// shows. 'front' is the model's front in model space (+Z for glTF models, which import turns to
		// the entity's forward); a straight limb with nothing else to go by bends toward it. Out of reach,
		// the limb straightens toward the target. The end bone keeps the turn the pose gave it. False when
		// the joint can't make a chain (no grandparent) or the limb has no length.
		bool SolveTwoBone(const Skeleton& skeleton, std::vector<JointPose>& pose, uint32_t end, const glm::vec3& target,
			const glm::vec3* pole, float weight, IKBend bend = IKBend::AsAnimated, const glm::vec3& front = glm::vec3(0.0f, 0.0f, 1.0f));

		// Turns 'joint' so its own 'axis' points at 'target', at most 'maxAngle' radians from where it points now.
		bool SolveLookAt(const Skeleton& skeleton, std::vector<JointPose>& pose, uint32_t joint, const glm::vec3& axis,
			const glm::vec3& target, float maxAngle, float weight);

		// Tilts 'joint' by the turn that takes 'from' to 'to' (two directions in model space), by 'weight'.
		void TiltJoint(const Skeleton& skeleton, std::vector<JointPose>& pose, uint32_t joint, const glm::vec3& from, const glm::vec3& to, float weight);

	}

}
