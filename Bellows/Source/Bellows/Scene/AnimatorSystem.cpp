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

	void ResetParameters(AnimatorComponent& animator)
	{
		animator.RuntimeParameters.resize(animator.Parameters.size());
		for (size_t i = 0; i < animator.Parameters.size(); i++)
			animator.RuntimeParameters[i] = animator.Parameters[i].Value;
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

}
