#pragma once

#include "Bellows/Animation/AnimationPlayer.h"
#include "Bellows/Renderer/Mesh.h"
#include "Bellows/Scene/Components.h"

#include <string_view>

namespace Bellows::AnimatorSystem {

	// The clip with that name, else the Animator's blend space with that name (its clips found in the
	// skin, and kept until the space or the skin changes); empty for neither.
	AnimationMotion FindMotion(AnimatorComponent& animator, const MeshSkin& skin, std::string_view name);

	// The parameters' values back to their start values (as the game starts, and in the editor).
	void ResetParameters(AnimatorComponent& animator);
	// A parameter's value now (0 for one the Animator doesn't have).
	float GetParameter(const AnimatorComponent& animator, std::string_view name);

	// Gives each of the Animator's players that plays a blend space its parameters' values.
	void UpdateBlendInputs(AnimatorComponent& animator);

}
