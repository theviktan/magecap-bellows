#include "bwpch.h"
#include "Bellows/Animation/InverseKinematics.h"

#include <glm/gtx/quaternion.hpp>

namespace Bellows {

	namespace {

		struct NamedType { IKType Type; const char* Name; };
		constexpr NamedType c_Types[] = { { IKType::TwoBone, "TwoBone" }, { IKType::LookAt, "LookAt" } };

		struct NamedBend { IKBend Bend; const char* Name; };
		constexpr NamedBend c_Bends[] = { { IKBend::AsAnimated, "AsAnimated" }, { IKBend::Forward, "Forward" }, { IKBend::Backward, "Backward" } };

		struct NamedAxis { IKAxis Axis; const char* Name; glm::vec3 Vector; };
		const NamedAxis c_Axes[] = {
			{ IKAxis::PositiveX, "+X", { 1.0f, 0.0f, 0.0f } }, { IKAxis::NegativeX, "-X", { -1.0f, 0.0f, 0.0f } },
			{ IKAxis::PositiveY, "+Y", { 0.0f, 1.0f, 0.0f } }, { IKAxis::NegativeY, "-Y", { 0.0f, -1.0f, 0.0f } },
			{ IKAxis::PositiveZ, "+Z", { 0.0f, 0.0f, 1.0f } }, { IKAxis::NegativeZ, "-Z", { 0.0f, 0.0f, -1.0f } },
		};

		// The rotation part of a transform that may carry scale.
		glm::quat RotationOf(const glm::mat4& transform)
		{
			glm::mat3 basis(transform);
			for (int axis = 0; axis < 3; axis++)
			{
				const float length = glm::length(basis[axis]);
				basis[axis] = length > 1e-8f ? basis[axis] / length : glm::vec3(0.0f);
			}
			return glm::normalize(glm::quat_cast(basis));
		}

		// The shortest turn taking direction 'from' to direction 'to' (both unit length).
		glm::quat TurnBetween(const glm::vec3& from, const glm::vec3& to)
		{
			const float cosine = glm::clamp(glm::dot(from, to), -1.0f, 1.0f);
			if (cosine > 1.0f - 1e-6f)
				return glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
			if (cosine < -1.0f + 1e-6f)
			{
				// Opposite directions: half a turn about any axis square to them.
				glm::vec3 axis = glm::cross(from, glm::vec3(1.0f, 0.0f, 0.0f));
				if (glm::dot(axis, axis) < 1e-6f)
					axis = glm::cross(from, glm::vec3(0.0f, 1.0f, 0.0f));
				return glm::angleAxis(glm::pi<float>(), glm::normalize(axis));
			}
			return glm::rotation(from, to);
		}

		// 'turn' by 'weight': none at 0, all of it at 1.
		glm::quat Weighted(const glm::quat& turn, float weight)
		{
			return glm::slerp(glm::quat(1.0f, 0.0f, 0.0f, 0.0f), turn, glm::clamp(weight, 0.0f, 1.0f));
		}

		glm::vec3 PositionOf(const std::vector<glm::mat4>& model, uint32_t joint)
		{
			return glm::vec3(model[joint][3]);
		}

		// A direction square to 'axis' (unit length): 'hint' with its part along the axis taken off. When
		// the hint is none or (nearly) lies along the axis, it's the model's 'front' instead, the way
		// knees bend, or +X if the axis is the front itself.
		glm::vec3 SquareTo(const glm::vec3& axis, const glm::vec3& hint, const glm::vec3& front)
		{
			const glm::vec3 square = hint - glm::dot(hint, axis) * axis;
			const float length = glm::length(square);
			if (length > 1e-3f * glm::length(hint) && length > 1e-12f)
				return square / length;
			for (const glm::vec3& fallback : { front, glm::vec3(1.0f, 0.0f, 0.0f) })
			{
				const glm::vec3 across = fallback - glm::dot(fallback, axis) * axis;
				if (glm::length(across) > 1e-3f)
					return glm::normalize(across);
			}
			return glm::vec3(0.0f, 1.0f, 0.0f);
		}

	}

	const char* IKTypeToString(IKType type)
	{
		for (const NamedType& named : c_Types)
		{
			if (named.Type == type)
				return named.Name;
		}
		return "TwoBone";
	}

	std::optional<IKType> IKTypeFromString(std::string_view text)
	{
		for (const NamedType& named : c_Types)
		{
			if (text == named.Name)
				return named.Type;
		}
		return std::nullopt;
	}

	const char* IKBendToString(IKBend bend)
	{
		for (const NamedBend& named : c_Bends)
		{
			if (named.Bend == bend)
				return named.Name;
		}
		return "AsAnimated";
	}

	std::optional<IKBend> IKBendFromString(std::string_view text)
	{
		for (const NamedBend& named : c_Bends)
		{
			if (text == named.Name)
				return named.Bend;
		}
		return std::nullopt;
	}

	const char* IKAxisToString(IKAxis axis)
	{
		for (const NamedAxis& named : c_Axes)
		{
			if (named.Axis == axis)
				return named.Name;
		}
		return "+Z";
	}

	std::optional<IKAxis> IKAxisFromString(std::string_view text)
	{
		for (const NamedAxis& named : c_Axes)
		{
			if (text == named.Name)
				return named.Axis;
		}
		return std::nullopt;
	}

	glm::vec3 IKAxisVector(IKAxis axis)
	{
		for (const NamedAxis& named : c_Axes)
		{
			if (named.Axis == axis)
				return named.Vector;
		}
		return glm::vec3(0.0f, 0.0f, 1.0f);
	}

	namespace InverseKinematics {

		void RotateJoint(const Skeleton& skeleton, std::vector<JointPose>& pose, const std::vector<glm::mat4>& model, uint32_t joint, const glm::quat& turn)
		{
			// The joint's model matrix is parent * ParentTransform * local, so a turn in model space about
			// the joint is, in its local rotation, that turn seen from the parent's frame.
			const Joint& info = skeleton.GetJoints()[joint];
			const glm::mat4 parent = (info.Parent >= 0 ? model[static_cast<size_t>(info.Parent)] : glm::mat4(1.0f)) * info.ParentTransform;
			const glm::quat frame = RotationOf(parent);
			pose[joint].Rotation = glm::normalize(glm::inverse(frame) * turn * frame * pose[joint].Rotation);
		}

		float LimbLength(const Skeleton& skeleton, const std::vector<JointPose>& pose, uint32_t end)
		{
			const std::vector<Joint>& joints = skeleton.GetJoints();
			if (end >= joints.size() || joints[end].Parent < 0 || joints[static_cast<size_t>(joints[end].Parent)].Parent < 0)
				return 0.0f;
			const size_t middle = static_cast<size_t>(joints[end].Parent);
			const size_t root = static_cast<size_t>(joints[middle].Parent);
			std::vector<glm::mat4> model;
			skeleton.ComputeModelMatrices(pose, model);
			const auto place = [&](size_t joint) { return glm::vec3(model[joint][3]); };
			return glm::distance(place(end), place(middle)) + glm::distance(place(middle), place(root));
		}

		bool SolveTwoBone(const Skeleton& skeleton, std::vector<JointPose>& pose, uint32_t end, const glm::vec3& target,
			const glm::vec3* pole, float weight, IKBend bend, const glm::vec3& front)
		{
			const std::vector<Joint>& joints = skeleton.GetJoints();
			if (end >= joints.size() || pose.size() != joints.size() || joints[end].Parent < 0)
				return false;
			const uint32_t middle = static_cast<uint32_t>(joints[end].Parent);
			if (joints[middle].Parent < 0)
				return false;
			const uint32_t root = static_cast<uint32_t>(joints[middle].Parent);
			if (weight <= 0.0f || !std::isfinite(target.x) || !std::isfinite(target.y) || !std::isfinite(target.z))
				return true;

			std::vector<glm::mat4> model;
			skeleton.ComputeModelMatrices(pose, model);
			const glm::vec3 a = PositionOf(model, root), b = PositionOf(model, middle), c = PositionOf(model, end);
			const glm::quat endTurn = RotationOf(model[end]);
			const float upper = glm::length(b - a), lower = glm::length(c - b);
			if (upper < 1e-6f || lower < 1e-6f)
				return false;

			// Where the limb points, and how far it reaches: never quite straight (the bend would have no
			// direction), never closer than its parts allow.
			glm::vec3 toTarget = target - a;
			const float wanted = glm::length(toTarget);
			const glm::vec3 axis = wanted > 1e-6f ? toTarget / wanted : glm::normalize(c - a);
			const float reach = glm::clamp(wanted, std::abs(upper - lower) + 1e-4f, (upper + lower) * 0.9999f);

			// The way the middle joint bends: toward the pole, or the way it's off the limb's line now (a
			// straight limb has none, and SquareTo takes the model's front). Forward and Backward add a
			// steady push, so a limb the clip holds nearly straight, or bent a little to the side (bowed
			// legs), still bends the right way when the target comes closer, while a clear bend, bigger
			// than the push, keeps its own direction; the two add up, so the bend never jumps.
			const glm::vec3 modelFront = glm::length(front) > 1e-6f ? glm::normalize(front) : glm::vec3(0.0f, 0.0f, 1.0f);
			glm::vec3 bendHint = pole ? *pole - a : glm::vec3(0.0f);
			if (!pole && glm::length(c - a) > 1e-6f)
			{
				const glm::vec3 line = glm::normalize(c - a);
				bendHint = (b - a) - glm::dot(b - a, line) * line;
				if (glm::length(bendHint) < 1e-3f * upper)
					bendHint = glm::vec3(0.0f);
			}
			if (!pole && bend != IKBend::AsAnimated)
			{
				const glm::vec3 way = bend == IKBend::Forward ? modelFront : -modelFront;
				const glm::vec3 square = way - glm::dot(way, axis) * axis;
				// A limb pointing (nearly) along the front has no front to bend toward: the clip's way stands.
				if (glm::length(square) > 0.1f)
					bendHint += glm::normalize(square) * (0.2f * upper);
			}
			const glm::vec3 bendDirection = SquareTo(axis, bendHint, modelFront);

			// The middle joint's place, by the law of cosines at the root.
			const float cosine = glm::clamp((upper * upper + reach * reach - lower * lower) / (2.0f * upper * reach), -1.0f, 1.0f);
			const float sine = std::sqrt(std::max(0.0f, 1.0f - cosine * cosine));
			const glm::vec3 newMiddle = a + axis * (upper * cosine) + bendDirection * (upper * sine);
			const glm::vec3 newEnd = a + axis * reach;

			// The root swings the upper part onto its new line, then the middle joint turns the lower part.
			const glm::quat swing = Weighted(TurnBetween(glm::normalize(b - a), glm::normalize(newMiddle - a)), weight);
			RotateJoint(skeleton, pose, model, root, swing);
			skeleton.ComputeModelMatrices(pose, model);
			const glm::vec3 b2 = PositionOf(model, middle), c2 = PositionOf(model, end);
			const glm::vec3 lowerGoal = glm::normalize(glm::mix(c2, newEnd, glm::clamp(weight, 0.0f, 1.0f)) - b2);
			const glm::quat fold = TurnBetween(glm::normalize(c2 - b2), lowerGoal);
			RotateJoint(skeleton, pose, model, middle, fold);

			// The hand or foot keeps the way the clip turns it, rather than turning with the limb.
			skeleton.ComputeModelMatrices(pose, model);
			RotateJoint(skeleton, pose, model, end, endTurn * glm::inverse(RotationOf(model[end])));
			return true;
		}

		bool SolveLookAt(const Skeleton& skeleton, std::vector<JointPose>& pose, uint32_t joint, const glm::vec3& axis,
			const glm::vec3& target, float maxAngle, float weight)
		{
			const std::vector<Joint>& joints = skeleton.GetJoints();
			if (joint >= joints.size() || pose.size() != joints.size())
				return false;
			if (weight <= 0.0f || !std::isfinite(target.x) || !std::isfinite(target.y) || !std::isfinite(target.z))
				return true;

			std::vector<glm::mat4> model;
			skeleton.ComputeModelMatrices(pose, model);
			const glm::vec3 position = PositionOf(model, joint);
			const glm::vec3 toTarget = target - position;
			if (glm::dot(toTarget, toTarget) < 1e-10f)
				return true;
			const glm::vec3 aim = glm::normalize(RotationOf(model[joint]) * axis);
			const glm::vec3 wanted = glm::normalize(toTarget);

			// Turn the whole way, or only as far as the limit allows.
			const float angle = std::acos(glm::clamp(glm::dot(aim, wanted), -1.0f, 1.0f));
			const float limit = glm::clamp(maxAngle, 0.0f, glm::pi<float>());
			glm::quat turn = TurnBetween(aim, wanted);
			if (angle > limit)
				turn = angle > 1e-6f ? glm::slerp(glm::quat(1.0f, 0.0f, 0.0f, 0.0f), turn, limit / angle) : turn;
			RotateJoint(skeleton, pose, model, joint, Weighted(turn, weight));
			return true;
		}

		void TiltJoint(const Skeleton& skeleton, std::vector<JointPose>& pose, uint32_t joint, const glm::vec3& from, const glm::vec3& to, float weight)
		{
			if (joint >= skeleton.GetJointCount() || pose.size() != skeleton.GetJointCount() || weight <= 0.0f)
				return;
			const float fromLength = glm::length(from), toLength = glm::length(to);
			if (fromLength < 1e-6f || toLength < 1e-6f)
				return;
			std::vector<glm::mat4> model;
			skeleton.ComputeModelMatrices(pose, model);
			RotateJoint(skeleton, pose, model, joint, Weighted(TurnBetween(from / fromLength, to / toLength), weight));
		}

	}

}
