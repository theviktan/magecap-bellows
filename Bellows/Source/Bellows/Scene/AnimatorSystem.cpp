#include "bwpch.h"
#include "Bellows/Scene/AnimatorSystem.h"

namespace Bellows::AnimatorSystem {

	namespace {

		glm::vec2 InputFor(const AnimatorComponent& animator, const BlendSpaceMotion& space)
		{
			const BlendSpace& definition = space.GetDefinition();
			return { GetParameter(animator, definition.ParameterX), definition.TwoD ? GetParameter(animator, definition.ParameterY) : 0.0f };
		}

	}

	AnimationMotion FindMotion(AnimatorComponent& animator, const MeshSkin& skin, std::string_view name)
	{
		if (name.empty())
			return {};
		if (Ref<AnimationClip> clip = skin.FindClip(name))
			return { clip, nullptr };

		// The spaces are found again when the skin changes, or one is edited, added or removed.
		if (animator.RuntimeBlendSpacesSkin != &skin || animator.RuntimeBlendSpaceDefinitions != animator.BlendSpaces)
		{
			animator.RuntimeBlendSpaces.clear();
			for (const BlendSpace& space : animator.BlendSpaces)
				animator.RuntimeBlendSpaces.push_back(BlendSpaceMotion::Create(space, skin.Clips));
			animator.RuntimeBlendSpaceDefinitions = animator.BlendSpaces;
			animator.RuntimeBlendSpacesSkin = &skin;
		}
		for (size_t i = 0; i < animator.BlendSpaces.size(); i++)
		{
			if (animator.BlendSpaces[i].Name == name)
				return { nullptr, animator.RuntimeBlendSpaces[i] };
		}
		return {};
	}

	void ResetParameters(AnimatorComponent& animator, bool keepTriggers)
	{
		const bool sameLayout = animator.RuntimeParameters.size() == animator.Parameters.size();
		animator.RuntimeParameters.resize(animator.Parameters.size());
		for (size_t i = 0; i < animator.Parameters.size(); i++)
		{
			const AnimatorParameter& parameter = animator.Parameters[i];
			if (parameter.Type == AnimatorParameterType::Trigger && keepTriggers && sameLayout)
				continue;
			animator.RuntimeParameters[i] = parameter.Type == AnimatorParameterType::Trigger ? 0.0f
				: parameter.Type == AnimatorParameterType::Flag ? (parameter.Value != 0.0f ? 1.0f : 0.0f) : parameter.Value;
		}
	}

	float GetParameter(const AnimatorComponent& animator, std::string_view name)
	{
		const int index = animator.FindParameter(name);
		if (index < 0)
			return 0.0f;
		const size_t place = static_cast<size_t>(index);
		return place < animator.RuntimeParameters.size() ? animator.RuntimeParameters[place] : animator.Parameters[place].Value;
	}

	void UpdateBlendInputs(AnimatorComponent& animator)
	{
		if (const Ref<const BlendSpaceMotion>& space = animator.RuntimePlayer.GetBlendSpace())
			animator.RuntimePlayer.SetBlendInput(InputFor(animator, *space));
		for (AnimationLayer& layer : animator.Layers)
		{
			if (const Ref<const BlendSpaceMotion>& space = layer.RuntimePlayer.GetBlendSpace())
				layer.RuntimePlayer.SetBlendInput(InputFor(animator, *space));
		}
	}

	bool EnterState(AnimatorComponent& animator, const MeshSkin& skin, int state, float fade)
	{
		if (state < 0 || static_cast<size_t>(state) >= animator.States.size())
			return false;
		const AnimationState& entered = animator.States[static_cast<size_t>(state)];
		animator.RuntimeState = state;
		const AnimationMotion motion = FindMotion(animator, skin, entered.Motion);
		const float speed = std::clamp(entered.Speed * animator.Speed, -AnimationPlayer::MaxSpeed, AnimationPlayer::MaxSpeed);
		if (motion)
		{
			// Entering the state that's playing (a transition back to itself) starts it over.
			if (animator.RuntimePlayer.GetMotion() == motion)
				animator.RuntimePlayer.Stop();
			animator.RuntimePlayer.Play(motion, fade, speed);
		}
		else
			animator.RuntimePlayer.Reset();
		UpdateBlendInputs(animator);
		return true;
	}

	bool ConditionsHold(const AnimatorComponent& animator, const AnimationTransition& transition)
	{
		for (const TransitionCondition& condition : transition.Conditions)
		{
			const int index = animator.FindParameter(condition.Parameter);
			if (index < 0)
				return false;	// A parameter the Animator doesn't have holds nothing
			const float value = GetParameter(animator, condition.Parameter);
			bool holds = false;
			switch (condition.Test)
			{
				case TransitionTest::Greater:	holds = value > condition.Value; break;
				case TransitionTest::Less:		holds = value < condition.Value; break;
				case TransitionTest::Equal:		holds = std::abs(value - condition.Value) <= 0.001f; break;
				case TransitionTest::NotEqual:	holds = std::abs(value - condition.Value) > 0.001f; break;
				case TransitionTest::IsTrue:
				case TransitionTest::Triggered:	holds = value != 0.0f; break;
				case TransitionTest::IsFalse:	holds = value == 0.0f; break;
			}
			if (!holds)
				return false;
		}
		return true;
	}

	int StepStateMachine(AnimatorComponent& animator, const MeshSkin& skin)
	{
		if (animator.States.empty() || animator.RuntimeState < 0 || static_cast<size_t>(animator.RuntimeState) >= animator.States.size())
			return -2;
		const std::string& current = animator.States[static_cast<size_t>(animator.RuntimeState)].Name;
		// The state's own transitions first, then those from any state, each in the list's order.
		for (const bool fromAny : { false, true })
		{
			for (const AnimationTransition& transition : animator.Transitions)
			{
				if (fromAny ? !transition.From.empty() : transition.From != current)
					continue;
				if (fromAny && transition.To == current)
					continue;
				const int target = animator.FindState(transition.To);
				if (target < 0)
					continue;
				if (transition.HasExitTime && animator.RuntimePlayer.HasMotion() && animator.RuntimePlayer.GetProgress() < transition.ExitTime)
					continue;
				if (!ConditionsHold(animator, transition))
					continue;
				// The triggers it tested are used up.
				for (const TransitionCondition& condition : transition.Conditions)
				{
					const int index = animator.FindParameter(condition.Parameter);
					if (index >= 0 && animator.Parameters[static_cast<size_t>(index)].Type == AnimatorParameterType::Trigger
						&& static_cast<size_t>(index) < animator.RuntimeParameters.size())
						animator.RuntimeParameters[static_cast<size_t>(index)] = 0.0f;
				}
				const int left = animator.RuntimeState;
				EnterState(animator, skin, target, std::clamp(std::isfinite(transition.Fade) ? transition.Fade : 0.0f, 0.0f, AnimationPlayer::MaxFadeSeconds));
				return left;
			}
		}
		return -2;
	}

	float GetPlaySpeed(const AnimatorComponent& animator)
	{
		if (animator.RuntimeState >= 0 && static_cast<size_t>(animator.RuntimeState) < animator.States.size())
			return std::clamp(animator.States[static_cast<size_t>(animator.RuntimeState)].Speed * animator.Speed, -AnimationPlayer::MaxSpeed, AnimationPlayer::MaxSpeed);
		return animator.Speed;
	}

	bool GetPlayLoop(const AnimatorComponent& animator)
	{
		if (animator.RuntimeState >= 0 && static_cast<size_t>(animator.RuntimeState) < animator.States.size())
			return animator.States[static_cast<size_t>(animator.RuntimeState)].Loop;
		return animator.Loop;
	}

	RootMotionJoint FindRootMotionJoint(const AnimatorComponent& animator, const Skeleton& skeleton)
	{
		RootMotionJoint root;
		if (!animator.RootMotion)
			return root;
		const std::vector<Joint>& joints = skeleton.GetJoints();
		if (!animator.RootBone.empty())
			root.Joint = skeleton.FindJoint(animator.RootBone);
		else
		{
			for (size_t i = 0; i < joints.size() && root.Joint < 0; i++)
			{
				if (joints[i].Parent < 0)
					root.Joint = static_cast<int32_t>(i);
			}
		}
		if (root.Joint < 0)
			return root;

		// The joint's parent space: the model's, through its parent joints' rest poses and any nodes
		// between (an "Armature" turned to stand a Z-up model up).
		const Joint& joint = joints[static_cast<size_t>(root.Joint)];
		root.Rest = joint.Rest;
		glm::mat4 parent = joint.ParentTransform;
		if (joint.Parent >= 0)
		{
			std::vector<glm::mat4> rest;
			skeleton.ComputeModelMatrices(skeleton.GetRestPose(), rest);
			parent = rest[static_cast<size_t>(joint.Parent)] * parent;
		}
		root.ToModel = glm::mat3(parent);
		const glm::vec3 up = glm::inverse(root.ToModel) * glm::vec3(0.0f, 1.0f, 0.0f);
		const float length = glm::length(up);
		if (std::abs(glm::determinant(root.ToModel)) < 1e-12f || !std::isfinite(length) || length < 1e-6f)
		{
			root.ToModel = glm::mat3(1.0f);
			root.Up = glm::vec3(0.0f, 1.0f, 0.0f);
		}
		else
			root.Up = up / length;
		return root;
	}

	void StripRootMotion(const AnimatorComponent& animator, const Skeleton& skeleton, std::vector<JointPose>& pose)
	{
		const RootMotionJoint root = FindRootMotionJoint(animator, skeleton);
		if (root.Joint < 0 || static_cast<size_t>(root.Joint) >= pose.size())
			return;
		JointPose& joint = pose[static_cast<size_t>(root.Joint)];
		// Along the ground it stays where it rests (and up and down too with RootMotionY).
		const glm::vec3 up = root.Up;
		const auto ground = [&](const glm::vec3& v) { return v - glm::dot(v, up) * up; };
		joint.Translation = animator.RootMotionY ? root.Rest.Translation : joint.Translation - ground(joint.Translation) + ground(root.Rest.Translation);
		// Its turn about up comes off, back to the rest pose's; any lean or roll stays.
		const glm::quat restTwist = glm::angleAxis(TwistAngle(root.Rest.Rotation, up), up);
		const glm::quat twist = glm::angleAxis(TwistAngle(joint.Rotation, up), up);
		joint.Rotation = glm::normalize(restTwist * glm::inverse(twist) * joint.Rotation);
	}

	glm::mat4 SkinnedPartTransform(const Mesh& mesh)
	{
		for (const Submesh& submesh : mesh.GetSubmeshes())
		{
			if (submesh.Skinned)
				return submesh.Transform;
		}
		return glm::mat4(1.0f);
	}

	bool HasActiveIK(const AnimatorComponent& animator)
	{
		for (const IKChain& chain : animator.IK)
		{
			if (chain.Active && chain.Weight > 0.0f)
				return true;
		}
		return false;
	}

}
