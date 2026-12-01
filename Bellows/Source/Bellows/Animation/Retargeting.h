#pragma once

#include "Bellows/Animation/AnimationClip.h"
#include "Bellows/Animation/Skeleton.h"
#include "Bellows/Core/Base.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace Bellows {

	// A bone of another model's skeleton and the bone of this one that follows it, where their names
	// don't match on their own ("mixamorig:Hips" plays on "Pelvis").
	struct BoneMapping
	{
		static constexpr size_t MaxMappings = 256;

		std::string Source;
		std::string Target;

		bool operator==(const BoneMapping&) const = default;
	};

	// Playing clips made for one skeleton on another: bones are matched by name (or a BoneMapping), and
	// each matched bone takes the source bone's turn away from its rest pose, in the model's space, so
	// skeletons whose bones point their own axes different ways still move alike. Both should be made in
	// the same rest pose (both in a T-pose, say). The topmost matched bone (the hips) also takes the
	// source's movement, scaled by how much taller or shorter the skeleton is; every other bone keeps
	// its own length.
	namespace Retargeting {

		// A bone's name as matching compares it: what follows the last ':' or '|' (a rig's prefix, such
		// as "mixamorig:"), in lowercase, letters and digits only ("Left_Arm" and "leftarm" match).
		std::string NormalizeBoneName(std::string_view name);

		// For each of the target's joints, the source joint it follows, or -1. A mapping comes first, then
		// matching names.
		std::vector<int32_t> MatchBones(const Skeleton& source, const Skeleton& target, const std::vector<BoneMapping>& mappings);

		// The clip for the target skeleton, sampled 'frameRate' times a second (and at its end), with the
		// source clip's name and events. Null when no bone matches.
		Ref<AnimationClip> RetargetClip(const AnimationClip& clip, const Skeleton& source, const Skeleton& target,
			const std::vector<int32_t>& match, float frameRate = 30.0f);

	}

}
