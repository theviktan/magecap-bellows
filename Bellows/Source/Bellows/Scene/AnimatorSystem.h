#pragma once

#include "Bellows/Animation/AnimationPlayer.h"
#include "Bellows/Renderer/Mesh.h"
#include "Bellows/Scene/Components.h"

#include <string_view>

namespace Bellows::AnimatorSystem {

	// The clips the Animator can play: its mesh's, then the ones retargeted from its ClipSources (a name
	// already taken is left out). Made again when the skin, the sources, their models or the bone map
	// change.
	const std::vector<Ref<AnimationClip>>& GetClips(AnimatorComponent& animator, const MeshSkin& skin);
	// One of those clips by name, or null.
	Ref<AnimationClip> FindClip(AnimatorComponent& animator, const MeshSkin& skin, std::string_view name);
	// How many of the skin's bones follow a bone of the source model (0 for a model with no skeleton).
	size_t CountMatchedBones(const AnimatorComponent& animator, const MeshSkin& skin, const Mesh& source);

	// The clip with that name, else the Animator's blend space with that name (its clips found in the
	// skin, and kept until the space or the skin changes); empty for neither.
	AnimationMotion FindMotion(AnimatorComponent& animator, const MeshSkin& skin, std::string_view name);

	// Plays a state (by its name: nothing changes when it's the state the Animator is in), else a clip or
	// blend space by name on the Animator's own player, leaving the state machine, crossfading over 'fade'
	// seconds. False, changing nothing, for a name the Animator and its model don't have.
	bool PlayNamed(AnimatorComponent& animator, const MeshSkin& skin, std::string_view name, float fade);

	// The parameters' values back to their start values (as the game starts, and in the editor, where
	// 'keepTriggers' leaves a trigger set from the Inspector for the preview's transitions to use).
	void ResetParameters(AnimatorComponent& animator, bool keepTriggers = false);
	// A parameter's value now (0 for one the Animator doesn't have).
	float GetParameter(const AnimatorComponent& animator, std::string_view name);

	// Gives each of the Animator's players that plays a blend space its parameters' values.
	void UpdateBlendInputs(AnimatorComponent& animator);

	// The state machine. EnterState plays a state's clip or blend space, crossfading over 'fade'
	// seconds; false (nothing changes) for a state the Animator doesn't have.
	bool EnterState(AnimatorComponent& animator, const MeshSkin& skin, int state, float fade);
	// Whether a transition's conditions hold now (its exit time aside).
	bool ConditionsHold(const AnimatorComponent& animator, const AnimationTransition& transition);
	// Takes the first transition out of the current state (its own, then the ones from any state) whose
	// conditions and exit time hold, using up the triggers it tests. Gives back the state it left, or -2
	// when none was taken.
	int StepStateMachine(AnimatorComponent& animator, const MeshSkin& skin);
	// Root motion. The bone it takes the movement of (Joint -1 for none: off, or no such bone).
	RootMotionJoint FindRootMotionJoint(const AnimatorComponent& animator, const Skeleton& skeleton);
	// Takes the root bone's movement out of a pose (along the ground and its turn, and up and down too
	// with RootMotionY), so the model plays in place while the entity moves.
	void StripRootMotion(const AnimatorComponent& animator, const Skeleton& skeleton, std::vector<JointPose>& pose);

	// A looping clip's seam as this Animator plays it: with root motion on, the root bone's travel and
	// turn are the entity's, so they don't count.
	std::optional<LoopSeam> FindLoopSeam(const AnimatorComponent& animator, const AnimationClip& clip, const Skeleton& skeleton);

	// Where the skeleton's model space sits in the entity's: the skinned parts' transform (a model turned
	// to face forward), or none.
	glm::mat4 SkinnedPartTransform(const Mesh& mesh);
	// Whether any of the Animator's IK chains is on with some weight.
	bool HasActiveIK(const AnimatorComponent& animator);

	// The speed and looping the Animator's own player plays at: its state's, or its own.
	float GetPlaySpeed(const AnimatorComponent& animator);
	bool GetPlayLoop(const AnimatorComponent& animator);

}
