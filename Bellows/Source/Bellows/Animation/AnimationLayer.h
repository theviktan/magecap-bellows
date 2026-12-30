#pragma once

#include "Bellows/Animation/AnimationPlayer.h"
#include "Bellows/Animation/Skeleton.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Bellows {

	// How a layer's clip joins the pose under it.
	enum class AnimationLayerBlend : uint8_t
	{
		Override = 0,	// Its bones take the clip's pose (by the layer's weight)
		Additive		// The clip's movement from its first frame is added on top (a breath, a flinch, recoil)
	};

	const char* AnimationLayerBlendToString(AnimationLayerBlend blend);
	std::optional<AnimationLayerBlend> AnimationLayerBlendFromString(std::string_view text);

	// A clip playing over the Animator's own one, on part of the skeleton or all of it: an upper body
	// that shoots while the legs run, a head that turns, a hit that flinches whatever plays. Layers apply
	// in order, each over the pose the ones before it made.
	struct AnimationLayer
	{
		static constexpr size_t MaxLayers = 8;			// An Animator's
		static constexpr size_t MaxMaskBones = 64;		// A layer's
		static constexpr size_t MaxNameLength = 64;

		std::string Name = "Layer";
		std::string Clip;					// The clip or blend space played when the game starts; empty = none until a script plays one
		std::vector<std::string> Mask;		// The bones it moves, each with everything under it; empty = all
		AnimationLayerBlend Blend = AnimationLayerBlend::Override;
		float Weight = 1.0f;				// 0 to 1: how much of the clip shows
		bool Loop = true;
		float Speed = 1.0f;					// Times as fast; -10 to 10, negative plays backward

		// Runtime state (not serialized)
		AnimationPlayer RuntimePlayer;
		float RuntimeFade = 1.0f;			// Fading the layer in (play) or out (stop): 0 to 1, times Weight
		float RuntimeFadeTarget = 1.0f;
		float RuntimeFadeRate = 0.0f;		// Per second; 0 = there already
		std::vector<float> RuntimeMask;		// Per joint: 1 in the mask, 0 out
		std::vector<std::string> RuntimeMaskNames;	// The Mask RuntimeMask was built from
		uint64_t RuntimeMaskRig = 0;	// The Skeleton::GetID the mask was built for, 0 for none
		std::vector<JointPose> RuntimeReference;	// Additive: the clip's first frame

		bool operator==(const AnimationLayer& other) const
		{
			return Name == other.Name && Clip == other.Clip && Mask == other.Mask && Blend == other.Blend
				&& Weight == other.Weight && Loop == other.Loop && Speed == other.Speed;
		}

		// Starts a clip (or blend space) on the layer. A layer with nothing showing fades in over 'fade'
		// seconds from the pose under it; one already playing crossfades to the new one. What's already
		// playing (and not fading out) changes nothing.
		void Play(const AnimationMotion& motion, float fade);
		void Play(const Ref<AnimationClip>& clip, float fade) { Play(AnimationMotion { clip, nullptr }, fade); }
		// Fades the layer out over 'fade' seconds, then stops its clip (0 stops at once).
		void Stop(float fade);
		// Back to nothing, as a game starts.
		void Reset();
		// How much of the layer shows now: Weight times the fade.
		float GetShownWeight() const;
		// Moves the fade on; true when a fade out has just ended (the clip is then stopped).
		bool UpdateFade(float seconds);
	};

	namespace AnimationLayers {

		// Per joint: 1 for the named bones and everything under them, 0 for the rest; all 1 for no names.
		// Names the skeleton doesn't have are skipped.
		void BuildMask(const Skeleton& skeleton, const std::vector<std::string>& bones, std::vector<float>& outMask);

		// Puts a layer's clip pose over 'pose' (the pose of every joint the layers under it made).
		// Nothing changes for a layer with no clip or no weight showing.
		void Apply(const Skeleton& skeleton, AnimationLayer& layer, std::vector<JointPose>& pose);

		// The whole pose: the base player's (the rest pose without a clip), then each layer over it.
		// False when nothing moves the skeleton (no clip anywhere): the mesh shows its rest pose.
		bool ComposePose(const Skeleton& skeleton, AnimationPlayer& base, std::vector<AnimationLayer>& layers, std::vector<JointPose>& outPose);

	}

}
