#pragma once

#include "Bellows/Animation/Skeleton.h"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Bellows {

	class Mesh;

	// How a ragdoll part turns against the part above it.
	enum class RagdollJoint : uint8_t
	{
		Ball = 0,		// Any way, within a cone (SwingLimit) and a twist (TwistLimit): hips, shoulders, neck
		HingeBack,		// One way, the far end going backward: a knee
		HingeFront		// One way, the far end going forward: an elbow
	};

	const char* RagdollJointToString(RagdollJoint joint);
	std::optional<RagdollJoint> RagdollJointFromString(std::string_view text);

	// One physics body of a ragdoll. It follows Bone: a capsule from Bone to EndBone, or with no EndBone a
	// capsule Length long along Bone's own Y axis (the way Blender and most tools point bones), a sphere
	// when Length is 0. Bones without a part of their own move with the part above them as the animation
	// holds them.
	struct RagdollBone
	{
		static constexpr size_t MaxBones = 32;

		std::string Bone;
		std::string EndBone;			// Empty: along Bone's Y axis, Length long
		float Length = 0.0f;			// With no EndBone, in the model's units; 0 is a sphere
		float Radius = 0.08f;			// In the model's units (times the entity's scale)
		float MassShare = 1.0f;			// Its share of the ragdoll's mass, against the others'
		RagdollJoint Joint = RagdollJoint::Ball;
		float SwingLimit = 45.0f;		// Ball: degrees it may lean from how it sits in the rest pose
		float TwistLimit = 20.0f;		// Ball: degrees it may turn about itself, either way
		float MinAngle = -5.0f;			// Hinge: degrees from straight, -180 to 0
		float MaxAngle = 140.0f;		// Hinge: degrees bent, 0 to 180
	};

	// Where one part's body sits, in the world.
	struct RagdollShape
	{
		glm::vec3 Start { 0.0f };		// Bone's place: where the part joins the one above it
		glm::vec3 End { 0.0f };			// The capsule's far end (a sphere: its center)
		glm::vec3 Center { 0.0f };
		glm::quat Rotation { 1.0f, 0.0f, 0.0f, 0.0f };	// The body's local Y runs from Start to End
		glm::vec3 Direction { 0.0f, 1.0f, 0.0f };		// Start to End
		float Radius = 0.08f;
		float HalfHeight = 0.0f;		// Of the capsule's straight part; 0: a sphere
	};

	namespace Ragdoll {

		// A ragdoll for a skeleton. A humanoid, found by its bones' names (Godot's humanoid names, Mixamo's,
		// Blender's and Unreal's), gets 11 parts: hips, body, head, upper and lower arms and legs, with
		// hinges at the elbows and knees. Any other skeleton gets its longest bones. With a mesh, each part's
		// radius fits the skin it moves. 'outHumanoid' says which it found.
		std::vector<RagdollBone> CreateFromSkeleton(const Skeleton& skeleton, const Mesh* mesh, bool* outHumanoid = nullptr);

		// For each part, the nearest part above it in the skeleton (a bone's parent, or its parent's, and
		// so on), or -1. 'joints' are the parts' joints, -1 where a bone isn't in the skeleton.
		std::vector<int> FindParentParts(const Skeleton& skeleton, const std::vector<int32_t>& joints);

		// Each part's joint in the skeleton (-1 for a name it doesn't have).
		std::vector<int32_t> FindJoints(const Skeleton& skeleton, const std::vector<RagdollBone>& bones);

		// Where a part's body sits for a pose ('model', the joints' model matrices) drawn at 'world'.
		RagdollShape ComputeShape(const Skeleton& skeleton, const std::vector<glm::mat4>& model, const glm::mat4& world, const RagdollBone& bone);

	}

}
